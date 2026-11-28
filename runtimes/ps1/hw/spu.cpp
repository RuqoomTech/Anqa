#include "hw/spu.h"

#include "hw/spu_tables.h"

#include <algorithm>

namespace anqa::ps1 {
namespace {

// Ports, as offsets from 1F801000h (psx-spx "SPU I/O Port Summary").
constexpr uint32_t kMainVol = 0xD80, kReverbVol = 0xD84, kKeyOn = 0xD88, kKeyOff = 0xD8C, kPmon = 0xD90,
                   kNoise = 0xD94, kEcho = 0xD98, kEndx = 0xD9C, kEsa = 0xDA2, kIrqAddr = 0xDA4,
                   kTransferAddr = 0xDA6, kFifo = 0xDA8, kCtrl = 0xDAA, kRamCtrl = 0xDAC, kStat = 0xDAE,
                   kCdVol = 0xDB0, kMainCur = 0xDB8, kReverb = 0xDC0, kVoiceCur = 0xE00;
// SPUCNT.
constexpr uint16_t kEnable = 0x8000, kUnmute = 0x4000, kReverbOn = 0x0080, kIrqOn = 0x0040, kCdReverb = 0x0004,
                   kCdOn = 0x0001;
// The ADPCM filters: SPU-ADPCM has five (psx-spx "CDROM XA Audio ADPCM Compression").
constexpr int32_t kPos[5] = {0, 60, 115, 98, 122}, kNeg[5] = {0, 0, -52, -55, -60};
constexpr uint32_t kBlockEnd = 28 << 12;  // the pitch counter past a block's last sample

int32_t clamp16(int32_t v) { return std::clamp(v, -0x8000, 0x7FFF); }
uint32_t voice_port(uint32_t voice, uint32_t field) { return 0xC00 + voice * 0x10 + field; }

// psx-spx "Envelope Operation depending on Shift/Step/Mode/Direction": one 44100 Hz step. A
// rate of all ones never steps.
void envelope(int32_t& level, uint32_t& counter, bool exponential, bool decrease, bool negative, uint32_t shift,
              uint32_t step, bool all_ones) {
    int32_t s = 7 - static_cast<int32_t>(step);
    if (decrease != negative) s = ~s;  // +7..+4 becomes -8..-5
    s *= 1 << (shift < 11 ? 11 - shift : 0);
    uint32_t inc = 0x8000u >> (shift > 11 ? shift - 11 : 0);
    if (exponential && !decrease && level > 0x6000) {
        if (shift < 10) {
            s /= 4;
        } else if (shift >= 11) {
            inc >>= 2;
        } else {
            s /= 2;
            inc >>= 1;
        }
    } else if (exponential && decrease) {
        s = s * level / 0x8000;
    }
    if (!all_ones) inc = std::max(inc, 1u);
    counter += inc;
    if (!(counter & 0x8000)) return;
    counter -= 0x8000;
    level += s;
    if (!decrease) {
        level = clamp16(level);
    } else if (negative) {
        level = std::clamp(level, -0x8000, 0);
    } else {
        level = std::max(level, 0);
    }
}

// The reverb's resampling filter over a 44100 Hz history ending at `pos`.
int32_t fir(const std::array<int16_t, 64>& ring, uint32_t pos) {
    int32_t sum = 0;
    for (uint32_t k = 0; k < kReverbFir.size(); ++k) sum += kReverbFir[k] * ring[(pos - k) & 63];
    return sum;
}

}  // namespace

void Spu::set_ram16(uint32_t addr, uint16_t v) {
    const uint32_t a = addr & (kRamBytes - 2);
    ram_[a] = static_cast<uint8_t>(v);
    ram_[a + 1] = static_cast<uint8_t>(v >> 8);
}

void Spu::raise() {
    if ((reg(kCtrl) & (kEnable | kIrqOn)) != (kEnable | kIrqOn) || irq_flag_) return;
    irq_flag_ = true;
    irq_.raise(IrqLine::Spu);
}

void Spu::touch(uint32_t addr) {
    if ((addr & (kRamBytes - 2)) == reg(kIrqAddr) * 8u) raise();
}

uint32_t Spu::read(uint32_t port, uint32_t bytes) const {
    uint32_t v = 0;
    if (bytes & 0xFFFF) v |= read16(port);
    if (bytes >> 16) v |= uint32_t{read16(port + 2)} << 16;
    return v;
}

void Spu::write(uint32_t port, uint32_t value, uint32_t bytes) {
    for (uint32_t half = 0; half < 2; ++half) {
        const uint32_t lanes = bytes >> 16 * half & 0xFFFF;
        // psx-spx: an 8-bit write to an odd address is ignored, and one to an even address is a
        // 16-bit write. shortcut: of the byte, its high byte 0; psx-spx says the CPU register's
        // low 16 bits, which the bus doesn't pass on.
        if (lanes == 0 || lanes == 0xFF00) continue;
        write16(port + 2 * half, static_cast<uint16_t>(value >> 16 * half & lanes));
    }
}

uint16_t Spu::read16(uint32_t port) const {
    if (port < kMainVol) {
        const Voice& v = voices_[(port - 0xC00) >> 4];
        if ((port & 0xF) == 0xC) return static_cast<uint16_t>(v.adsr.level);  // ENVX
        if ((port & 0xF) == 0xE) return static_cast<uint16_t>(v.repeat >> 3);  // LSAX: moved by loop starts
        return reg(port);
    }
    if (port >= kVoiceCur && port < kVoiceCur + kVoices * 4) {
        return static_cast<uint16_t>(voices_[(port - kVoiceCur) >> 2].vol[port >> 1 & 1].level);
    }
    switch (port) {
        case kEndx: return static_cast<uint16_t>(endx_);
        case kEndx + 2: return static_cast<uint16_t>(endx_ >> 16);
        case kMainCur:
        case kMainCur + 2: return static_cast<uint16_t>(main_[port >> 1 & 1].level);
        case kStat: {
            // shortcut: SPUCNT's mode bits show at once, and transfers are never busy (bit 10).
            const uint16_t c = reg(kCtrl);
            const uint32_t mode = c >> 4 & 3;
            return static_cast<uint16_t>((c & 0x3F) | (irq_flag_ ? 0x40 : 0) | (c & 0x20 ? 0x80 : 0) |
                                         (mode == 2 ? 0x100 : 0) | (mode == 3 ? 0x200 : 0) |
                                         ((reg(kRamCtrl) & 0xC) && capture_ >= 0x100 ? 0x800 : 0));
        }
        default: return reg(port);
    }
}

void Spu::write16(uint32_t port, uint16_t v) {
    reg(port) = v;
    if (port < kMainVol) {
        Voice& voice = voices_[(port - 0xC00) >> 4];
        if ((port & 0xF) == 0xC) voice.adsr.level = static_cast<int16_t>(v);
        if ((port & 0xF) == 0xE) voice.repeat = v * 8u;
        return;
    }
    switch (port) {
        case kKeyOn:
        case kKeyOn + 2:
            for (uint32_t b = 0, first = port == kKeyOn ? 0 : 16; b < 16 && first + b < kVoices; ++b) {
                if (v >> b & 1) key_on(first + b);
            }
            break;
        case kKeyOff:
        case kKeyOff + 2:
            for (uint32_t b = 0, first = port == kKeyOff ? 0 : 16; b < 16 && first + b < kVoices; ++b) {
                Voice& voice = voices_[first + b];
                if ((v >> b & 1) && voice.phase != Phase::Off) {
                    voice.phase = Phase::Release;
                    voice.adsr.counter = 0;
                }
            }
            break;
        case kEsa: reverb_ = v * 8u; break;
        case kTransferAddr: transfer_ = v * 8u; break;
        case kFifo:
            if (fifo_size_ < fifo_.size()) fifo_[fifo_size_++] = v;
            break;
        case kCtrl:
            if (!(v & kIrqOn)) irq_flag_ = false;  // acknowledged
            if ((v >> 4 & 3) == 1) {  // manual write. shortcut: the FIFO goes to RAM at once
                for (uint32_t i = 0; i < fifo_size_; ++i) {
                    touch(transfer_);
                    set_ram16(transfer_, fifo_[i]);
                    transfer_ = (transfer_ + 2) & (kRamBytes - 1);
                }
                fifo_size_ = 0;
            }
            break;
        default: break;
    }
}

void Spu::dma_write(uint32_t word) {
    for (uint32_t half = 0; half < 2; ++half) {
        touch(transfer_);
        set_ram16(transfer_, static_cast<uint16_t>(word >> 16 * half));
        transfer_ = (transfer_ + 2) & (kRamBytes - 1);
    }
}

uint32_t Spu::dma_read() {
    uint32_t v = 0;
    for (uint32_t half = 0; half < 2; ++half) {
        touch(transfer_);
        v |= uint32_t{ram16(transfer_)} << 16 * half;
        transfer_ = (transfer_ + 2) & (kRamBytes - 1);
    }
    return v;
}

void Spu::cd_input(int16_t left, int16_t right) {
    if (cd_size_ == kCdQueue) return;
    cd_[(cd_head_ + cd_size_++) % kCdQueue] = static_cast<uint16_t>(left) | uint32_t{static_cast<uint16_t>(right)} << 16;
}

void Spu::sync(uint64_t now) {
    for (; next_ <= now; next_ += kCyclesPerSample) tick();
}

void Spu::key_on(uint32_t i) {
    Voice& v = voices_[i];
    v.addr = reg(voice_port(i, 6)) * 8u;
    v.counter = 0;
    v.old = v.older = 0;
    v.s.fill(0);
    v.phase = Phase::Attack;
    v.adsr = {};
    endx_ &= ~(1u << i);
    decode(i);
}

// psx-spx "SPU ADPCM Samples": a 16-byte block, its shift and filter, its flags and 28
// nibbles.
void Spu::decode(uint32_t i) {
    Voice& v = voices_[i];
    const uint32_t irq = reg(kIrqAddr) * 8u;
    if (irq >= v.addr && irq < v.addr + 16) raise();  // psx-spx: a voice reading the IRQ address
    const auto at = [&](uint32_t k) { return ram_[(v.addr + k) & (kRamBytes - 1)]; };
    const uint8_t header = at(0);
    v.flags = at(1);
    if (v.flags & 4) v.repeat = v.addr;  // loop start
    uint32_t shift = header & 0xF;
    if (shift > 12) shift = 9;  // psx-spx: 13-15 act as 9
    const uint32_t f = std::min<uint32_t>(header >> 4 & 7, 4);
    std::copy(v.s.begin() + 28, v.s.end(), v.s.begin());
    for (uint32_t j = 0; j < 28; ++j) {
        const int32_t t = static_cast<int16_t>((at(2 + j / 2) >> (j & 1) * 4 & 0xF) << 12) >> shift;
        const int32_t s = clamp16(t + ((v.old * kPos[f] + v.older * kNeg[f] + 32) >> 6));
        v.s[3 + j] = static_cast<int16_t>(s);
        v.older = v.old;
        v.old = s;
    }
}

// psx-spx "SPU Volume and ADSR Generator".
void Spu::step_adsr(Voice& v, uint32_t i) {
    const uint16_t a1 = reg(voice_port(i, 8)), a2 = reg(voice_port(i, 0xA));
    Envelope& e = v.adsr;
    switch (v.phase) {
        case Phase::Attack:
            envelope(e.level, e.counter, a1 >> 15, false, false, a1 >> 10 & 0x1F, a1 >> 8 & 3, (a1 >> 8 & 0x7F) == 0x7F);
            if (e.level >= 0x7FFF) {
                v.phase = Phase::Decay;
                e.counter = 0;
            }
            break;
        case Phase::Decay:
            envelope(e.level, e.counter, true, true, false, a1 >> 4 & 0xF, 0, false);
            if (e.level <= ((a1 & 0xF) + 1) * 0x800) {
                v.phase = Phase::Sustain;
                e.counter = 0;
            }
            break;
        case Phase::Sustain:
            envelope(e.level, e.counter, a2 >> 15, a2 >> 14 & 1, false, a2 >> 8 & 0x1F, a2 >> 6 & 3, (a2 >> 6 & 0x7F) == 0x7F);
            break;
        case Phase::Release:
            envelope(e.level, e.counter, a2 >> 5 & 1, true, false, a2 & 0x1F, 0, (a2 & 0x1F) == 0x1F);
            if (e.level == 0) v.phase = Phase::Off;
            break;
        case Phase::Off: break;
    }
}

// A volume register: direct (bit 15 off, the value times two) or a sweep.
void Spu::sweep(Envelope& e, uint16_t r) {
    if (!(r & 0x8000)) {
        e.level = static_cast<int16_t>(r << 1);
        return;
    }
    envelope(e.level, e.counter, r >> 14 & 1, r >> 13 & 1, r >> 12 & 1, r >> 2 & 0x1F, r & 3, (r & 0x7F) == 0x7F);
}

uint32_t Spu::reverb_addr(int32_t bytes) const {
    const int32_t base = reg(kEsa) * 8, size = static_cast<int32_t>(kRamBytes) - base;
    int32_t off = (static_cast<int32_t>(reverb_) - base + bytes) % size;
    if (off < 0) off += size;
    return static_cast<uint32_t>(base + off) & (kRamBytes - 2);
}

int32_t Spu::reverb_read(int32_t bytes) const { return static_cast<int16_t>(ram16(reverb_addr(bytes))); }
void Spu::reverb_write(int32_t bytes, int32_t v) { set_ram16(reverb_addr(bytes), static_cast<uint16_t>(clamp16(v))); }

// psx-spx "SPU Reverb Formula", at 22050 Hz. shortcut: left and right in the same step (the
// hardware takes one 44100 Hz cycle for each), and no reverb access raises IRQ 9 (psx-spx
// doesn't know which do).
void Spu::reverb(int32_t in_l, int32_t in_r, int32_t* out_l, int32_t* out_r) {
    const auto vol = [&](uint32_t k) { return int32_t{static_cast<int16_t>(reg(kReverb + 2 * k))}; };
    const auto addr = [&](uint32_t k) { return int32_t{reg(kReverb + 2 * k)} * 8; };
    const bool write = reg(kCtrl) & kReverbOn;  // off: no writes, but the reads still happen
    const int32_t in[2] = {in_l, in_r};
    int32_t* out[2] = {out_l, out_r};
    for (uint32_t c = 0; c < 2; ++c) {
        const int32_t x = in[c] * vol(30 + c) >> 15;  // vLIN, vRIN
        if (write) {
            // Same side (mLSAME from dLSAME), then different side (mLDIFF from dRDIFF).
            const int32_t same = addr(10 + c), diff = addr(18 + c);
            const int32_t s1 = reverb_read(same - 2), d1 = reverb_read(diff - 2);
            reverb_write(same, ((x + (reverb_read(addr(16 + c)) * vol(7) >> 15) - s1) * vol(2) >> 15) + s1);
            reverb_write(diff, ((x + (reverb_read(addr(25 - c)) * vol(7) >> 15) - d1) * vol(2) >> 15) + d1);
        }
        int32_t o = (vol(3) * reverb_read(addr(12 + c)) >> 15) + (vol(4) * reverb_read(addr(14 + c)) >> 15) +
                    (vol(5) * reverb_read(addr(20 + c)) >> 15) + (vol(6) * reverb_read(addr(22 + c)) >> 15);
        for (uint32_t apf = 0; apf < 2; ++apf) {  // APF1, APF2
            const int32_t m = addr(26 + 2 * apf + c), v = vol(8 + apf);
            const int32_t back = reverb_read(m - addr(apf));
            o = clamp16(o - (v * back >> 15));
            if (write) reverb_write(m, o);
            o = (o * v >> 15) + back;
        }
        *out[c] = clamp16(o);
    }
    reverb_ = std::max<uint32_t>(reg(kEsa) * 8u, (reverb_ + 2) & (kRamBytes - 2));
}

void Spu::tick() {
    const uint16_t ctrl = reg(kCtrl);
    // psx-spx "SPU Noise Generator".
    const uint32_t noise_shift = ctrl >> 10 & 0xF;
    noise_timer_ -= 4 + (ctrl >> 8 & 3);
    const uint32_t parity = ((noise_ >> 15) ^ (noise_ >> 12) ^ (noise_ >> 11) ^ (noise_ >> 10) ^ 1) & 1;
    if (noise_timer_ < 0) noise_ = static_cast<uint16_t>(noise_ * 2 + parity);
    if (noise_timer_ < 0) noise_timer_ += 0x20000 >> noise_shift;
    if (noise_timer_ < 0) noise_timer_ += 0x20000 >> noise_shift;

    const uint32_t pmon = bits(kPmon), noise = bits(kNoise), echo = bits(kEcho);
    int32_t dry[2] = {}, wet[2] = {};
    for (uint32_t i = 0; i < kVoices; ++i) {
        Voice& v = voices_[i];
        uint32_t step = reg(voice_port(i, 4));
        if (i > 0 && (pmon >> i & 1)) {  // psx-spx "Pitch Counter": scaled by the voice before
            const int32_t factor = voices_[i - 1].out + 0x8000;
            step = static_cast<uint32_t>(static_cast<int16_t>(step) * factor >> 15) & 0xFFFF;
        }
        step = std::min(step, 0x4000u);
        int32_t sample = static_cast<int16_t>(noise_);
        if (!(noise >> i & 1)) {  // 4-point Gaussian interpolation, s[n + 3] the newest
            const uint32_t n = v.counter >> 12, g = v.counter >> 4 & 0xFF;
            sample = (kGauss[0xFF - g] * v.s[n] >> 15) + (kGauss[0x1FF - g] * v.s[n + 1] >> 15) +
                     (kGauss[0x100 + g] * v.s[n + 2] >> 15) + (kGauss[g] * v.s[n + 3] >> 15);
        }
        v.out = static_cast<int16_t>(clamp16(sample * v.adsr.level >> 15));
        sweep(v.vol[0], reg(voice_port(i, 0)));
        sweep(v.vol[1], reg(voice_port(i, 2)));
        for (uint32_t c = 0; c < 2; ++c) {
            const int32_t o = v.out * v.vol[c].level >> 15;
            dry[c] += o;
            if (echo >> i & 1) wet[c] += o;
        }
        step_adsr(v, i);
        // Voices always read on, even off or in noise mode (psx-spx "Voice Interrupt").
        v.counter += step;
        if (v.counter >= kBlockEnd) {
            v.counter -= kBlockEnd;
            if (v.flags & 1) {  // loop end: ENDX, back to the loop's start; without repeat, silent
                endx_ |= 1u << i;
                v.addr = v.repeat;
                if (!(v.flags & 2)) {
                    v.phase = Phase::Release;
                    v.adsr.level = 0;
                }
            } else {
                v.addr = (v.addr + 16) & (kRamBytes - 1);
            }
            decode(i);
        }
    }
    if ((ctrl & (kEnable | kUnmute)) != (kEnable | kUnmute)) dry[0] = dry[1] = wet[0] = wet[1] = 0;

    // The CD input, and the capture buffers: CD left, CD right, voice 1, voice 3.
    uint32_t cd = 0;
    if (cd_size_) {
        cd = cd_[cd_head_];
        cd_head_ = (cd_head_ + 1) % kCdQueue;
        --cd_size_;
    }
    const int32_t cd_in[2] = {static_cast<int16_t>(cd), static_cast<int16_t>(cd >> 16)};
    const int16_t capture[4] = {static_cast<int16_t>(cd_in[0]), static_cast<int16_t>(cd_in[1]), voices_[1].out, voices_[3].out};
    for (uint32_t b = 0; b < 4; ++b) {
        const uint32_t addr = b * 0x400 + capture_ * 2;
        if (reg(kRamCtrl) & 0xC) touch(addr);  // psx-spx: no capture IRQ with bits 2-3 both 0
        set_ram16(addr, static_cast<uint16_t>(capture[b]));
    }
    capture_ = (capture_ + 1) & 0x1FF;
    if (ctrl & kCdOn) {
        for (uint32_t c = 0; c < 2; ++c) {
            const int32_t o = cd_in[c] * static_cast<int16_t>(reg(kCdVol + 2 * c)) >> 15;
            dry[c] += o;
            if (ctrl & kCdReverb) wet[c] += o;
        }
    }

    // Reverb at 22050 Hz, its input and output resampled with psx-spx's filter.
    const uint32_t pos = rev_pos_++ & 63;
    for (uint32_t c = 0; c < 2; ++c) rev_in_[c][pos] = static_cast<int16_t>(clamp16(wet[c]));
    int32_t rev[2] = {0, 0};
    if (pos & 1) reverb(clamp16(fir(rev_in_[0], pos) >> 15), clamp16(fir(rev_in_[1], pos) >> 15), &rev[0], &rev[1]);
    for (uint32_t c = 0; c < 2; ++c) {
        rev_out_[c][pos] = static_cast<int16_t>(rev[c]);  // 0 between the 22050 Hz samples
        rev[c] = clamp16(fir(rev_out_[c], pos) >> 14);    // so twice the gain
    }

    // The mix (ADR 0017): voices and CD by the main volume, plus reverb by its own.
    sweep(main_[0], reg(kMainVol));
    sweep(main_[1], reg(kMainVol + 2));
    if (out_.size() + 2 > kMaxOutput) return;
    for (uint32_t c = 0; c < 2; ++c) {
        const int32_t o = (clamp16(dry[c]) * main_[c].level >> 15) +
                          (rev[c] * static_cast<int16_t>(reg(kReverbVol + 2 * c)) >> 15);
        out_.push_back(static_cast<int16_t>(clamp16(o)));
    }
}

}  // namespace anqa::ps1
