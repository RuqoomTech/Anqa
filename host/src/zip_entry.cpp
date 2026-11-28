// Deflated zip entries, read at any offset (ADR 0020). Reads continue from where the last one
// ended, so streaming costs one pass. Every kSpacing bytes of output, at a deflate block
// boundary, a seek point keeps what inflate needs to start there again: the compressed
// position, the bit offset and the last 32 KiB of output. A read further back restarts from
// the nearest seek point at or before it instead of the entry's start.
#include "host_internal.h"

#include <cerrno>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include <unistd.h>

#ifdef ANQA_HAVE_ZLIB
#include <zlib.h>
#endif

namespace anqa {

#ifndef ANQA_HAVE_ZLIB

struct Inflater {};

int inflater_new(int, uint64_t, uint64_t, uint64_t, Inflater** out) {
    *out = nullptr;
    return PHAL_ERR_UNSUPPORTED;
}
int64_t inflater_read(Inflater*, uint64_t, void*, uint64_t) { return PHAL_ERR_UNSUPPORTED; }
void inflater_free(Inflater*) {}

#else

namespace {

constexpr uint32_t kWindow = 32768;   // deflate's longest back-reference
constexpr uint64_t kSpacing = 1u << 20;
constexpr uint32_t kInput = 1u << 16;

struct Point {
    uint64_t out;  // uncompressed position
    uint64_t in;   // compressed position of the first whole byte inflate still needs
    int bits;      // bits of the byte before `in` it still needs (0-7)
    uint8_t byte;  // that byte
    uint32_t window_size;
    uint8_t window[kWindow];  // the output just before `out`
};

}  // namespace

struct Inflater {
    int fd;
    uint64_t base, packed, size;
    std::mutex lock;
    z_stream z{};
    bool started = false;  // inflateInit2 done
    bool ready = false;    // z is inflating at out_pos
    uint64_t out_pos = 0;
    uint64_t in_pos = 0;   // compressed bytes read into `input` so far
    uint64_t next_point = kSpacing;  // past every seek point kept, so they stay in order
    uint32_t ring_at = 0, ring_valid = 0;
    uint8_t ring[kWindow];  // inflate writes here; its tail is the next seek point's window
    uint8_t input[kInput];
    std::vector<std::unique_ptr<Point>> points;

    Inflater(int f, uint64_t o, uint64_t p, uint64_t s) : fd(f), base(o), packed(p), size(s) {}
    ~Inflater() {
        if (started) inflateEnd(&z);
    }

    int64_t fail() {
        ready = false;
        return PHAL_ERR_IO;
    }

    // The last seek point at or before `offset`, or NULL for the entry's start.
    const Point* point_before(uint64_t offset) const {
        const Point* p = nullptr;
        for (const auto& q : points) {
            if (q->out > offset) break;
            p = q.get();
        }
        return p;
    }

    // Back to point p, or the entry's start.
    bool restart(const Point* p) {
        if (inflateReset(&z) != Z_OK) return false;
        z.next_in = input;
        z.avail_in = 0;
        out_pos = in_pos = 0;
        ring_at = ring_valid = 0;
        if (p) {
            out_pos = p->out;
            in_pos = p->in;
            if (p->bits && inflatePrime(&z, p->bits, p->byte >> (8 - p->bits)) != Z_OK) return false;
            if (inflateSetDictionary(&z, p->window, p->window_size) != Z_OK) return false;
            std::memcpy(ring, p->window, p->window_size);
            ring_at = ring_valid = p->window_size;
        }
        ready = true;
        return true;
    }

    // At a block boundary. Without memory for it, seeking back here just costs more.
    void keep_point() {
        const int bits = z.data_type & 7;
        if (bits && z.next_in == input) return;  // the partial byte isn't in `input` any more
        std::unique_ptr<Point> p(new (std::nothrow) Point);
        if (!p) return;
        p->out = out_pos;
        p->in = in_pos - z.avail_in;
        p->bits = bits;
        p->byte = bits ? z.next_in[-1] : 0;
        p->window_size = ring_valid;
        if (ring_valid < kWindow) {  // not wrapped yet: ring_at >= ring_valid
            std::memcpy(p->window, ring + ring_at - ring_valid, ring_valid);
        } else {
            std::memcpy(p->window, ring + ring_at, kWindow - ring_at);
            std::memcpy(p->window + (kWindow - ring_at), ring, ring_at);
        }
        try {
            points.push_back(std::move(p));
        } catch (const std::bad_alloc&) {
            return;
        }
    }

    int64_t read(uint64_t offset, uint8_t* buf, uint64_t len) {
        std::lock_guard<std::mutex> hold(lock);
        if (offset >= size) return 0;
        len = std::min(len, size - offset);
        // Restart when behind the target, or when a seek point lies between here and it.
        const Point* p = point_before(offset);
        if ((!ready || out_pos > offset || (p && p->out > out_pos)) && !restart(p)) return fail();
        const uint64_t end = offset + len;
        while (out_pos < end) {
            if (z.avail_in == 0) {
                if (in_pos >= packed) return fail();  // the data ends before the entry's size
                const uint64_t want = std::min<uint64_t>(kInput, packed - in_pos);
                ssize_t n;
                do {
                    n = pread(fd, input, want, static_cast<off_t>(base + in_pos));
                } while (n < 0 && errno == EINTR);
                if (n <= 0) return fail();
                z.next_in = input;
                z.avail_in = static_cast<uInt>(n);
                in_pos += static_cast<uint64_t>(n);
            }
            if (ring_at == kWindow) ring_at = 0;
            uint8_t* at = ring + ring_at;
            z.next_out = at;
            z.avail_out = kWindow - ring_at;
            const int r = inflate(&z, Z_BLOCK);
            if (r != Z_OK && r != Z_STREAM_END && r != Z_BUF_ERROR) return fail();
            const uint32_t made = static_cast<uint32_t>(z.next_out - at);
            const uint64_t from = std::max(out_pos, offset), to = std::min(out_pos + made, end);
            if (from < to) std::memcpy(buf + (from - offset), at + (from - out_pos), to - from);
            out_pos += made;
            ring_at += made;
            ring_valid = std::min(kWindow, ring_valid + made);
            if (r == Z_STREAM_END) {
                if (out_pos < end) return fail();  // shorter than its size
                break;
            }
            if (r == Z_BUF_ERROR && z.avail_in != 0) return fail();  // no progress with input left
            if ((z.data_type & 128) && !(z.data_type & 64) && out_pos >= next_point) {
                keep_point();
                next_point = out_pos + kSpacing;
            }
        }
        return static_cast<int64_t>(len);
    }
};

int inflater_new(int fd, uint64_t offset, uint64_t packed, uint64_t size, Inflater** out) {
    *out = nullptr;
    Inflater* z = new (std::nothrow) Inflater(fd, offset, packed, size);
    if (!z) return PHAL_ERR_NO_MEMORY;
    const int r = inflateInit2(&z->z, -15);  // raw deflate, as zip stores it
    if (r != Z_OK) {
        delete z;
        return r == Z_MEM_ERROR ? PHAL_ERR_NO_MEMORY : PHAL_ERR_IO;
    }
    z->started = true;
    *out = z;
    return PHAL_OK;
}

int64_t inflater_read(Inflater* z, uint64_t offset, void* buf, uint64_t size) {
    return z->read(offset, static_cast<uint8_t*>(buf), size);
}

void inflater_free(Inflater* z) { delete z; }

#endif

}  // namespace anqa
