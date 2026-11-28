#include "hw/cdrom.h"

#include <algorithm>
#include <string>

namespace anqa::ps1 {
namespace {

uint8_t bcd(uint32_t v) { return static_cast<uint8_t>(v / 10 << 4 | v % 10); }
bool from_bcd(uint8_t b, uint32_t* v) {
    if ((b & 0xF) > 9 || b >> 4 > 9) return false;
    *v = (b >> 4) * 10u + (b & 0xF);
    return true;
}

// The commands we know and whether `n` parameters suit them (psx-spx's command summary).
// shortcut: Forward, Backward, SetSession, GetQ, Reset, the secret unlock commands and
// ReadTOC (from drive vC1 on; ours is vC0) answer as unknown commands.
enum class Params { Unknown, Ok, Wrong };
Params check_params(uint8_t cmd, size_t n) {
    switch (cmd) {
        case 0x01: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C:
        case 0x0F: case 0x10: case 0x11: case 0x13: case 0x15: case 0x16: case 0x1A: case 0x1B:
            return n == 0 ? Params::Ok : Params::Wrong;
        case 0x02: return n == 3 ? Params::Ok : Params::Wrong;
        case 0x03: return n <= 1 ? Params::Ok : Params::Wrong;
        case 0x0D: return n == 2 ? Params::Ok : Params::Wrong;
        case 0x0E: case 0x14: return n == 1 ? Params::Ok : Params::Wrong;
        case 0x19: return n >= 1 ? Params::Ok : Params::Wrong;
        default: return Params::Unknown;
    }
}

// psx-spx: these answer INT5 with error 80h when there's no disc.
bool needs_disc(uint8_t cmd) {
    return (cmd >= 0x02 && cmd <= 0x09) || (cmd >= 0x0B && cmd <= 0x0D) || (cmd >= 0x10 && cmd <= 0x16);
}

}  // namespace

void Cdrom::insert(std::unique_ptr<Disc> disc) {
    disc_ = std::move(disc);
    motor_ = disc_ != nullptr;  // a disc spins up at power-on
}

uint8_t Cdrom::stat() const {
    const uint8_t activity = seeking_ ? 0x40 : state_ == State::Read ? 0x20 : state_ == State::Play ? 0x80 : 0;
    return static_cast<uint8_t>(activity | (motor_ ? 0x02 : 0));
}

uint32_t Cdrom::read(uint32_t bytes) {
    if (bytes == 0xFFFF0000u) {  // psx-spx: a 16-bit read of the data port, its first byte low
        const uint32_t lo = data_byte();
        return (lo | uint32_t{data_byte()} << 8) << 16;
    }
    uint32_t v = 0;
    for (uint32_t port = 0; port < 4; ++port) {
        if (bytes >> port * 8 & 0xFF) v |= uint32_t{read_port(port)} << port * 8;
    }
    return v;
}

uint8_t Cdrom::read_port(uint32_t port) {
    switch (port) {
        case 0:  // HSTS
            return static_cast<uint8_t>(bank_ | (params_.empty() ? 0x08 : 0) | (params_.size() < 16 ? 0x10 : 0) |
                                        (resp_pos_ < resp_size_ ? 0x20 : 0) | (data_pos_ < data_size_ ? 0x40 : 0));
        case 1: return resp_pos_ < resp_size_ ? resp_[resp_pos_++] : 0;  // psx-spx: padded with 00h
        case 2: return data_byte();
        default: return static_cast<uint8_t>((bank_ & 1 ? flags_ : mask_) | 0xE0);  // HINTSTS, HINTMSK
    }
}

uint8_t Cdrom::data_byte() {
    if (data_size_ == 0) return 0;
    if (data_pos_ < data_size_) return data_[data_off_ + data_pos_++];
    // psx-spx: past the end, the byte at 800h-8 or 924h-4 again and again.
    return data_[data_off_ + data_size_ - (data_size_ == 0x800 ? 8 : 4)];
}

uint32_t Cdrom::dma_read() {
    uint32_t v = 0;
    for (uint32_t i = 0; i < 4; ++i) v |= uint32_t{data_byte()} << 8 * i;
    return v;
}

void Cdrom::write(uint32_t value, uint32_t bytes, uint64_t now) {
    for (uint32_t port = 0; port < 4; ++port) {
        if (bytes >> port * 8 & 0xFF) write_port(port, static_cast<uint8_t>(value >> port * 8), now);
    }
}

void Cdrom::write_port(uint32_t port, uint8_t v, uint64_t now) {
    const bool was = irq_line();
    if (port == 0) {
        bank_ = v & 3;
    } else if (port == 1 && bank_ == 0) {  // COMMAND
        // shortcut: psx-spx calls a command sent before the last one answered unpredictable;
        // here it replaces that one.
        cmd_ = v;
        cmd_params_ = params_;
        params_.clear();
        cmd_due_ = now + (v == 0x0A ? kAckInit : motor_ ? kAckMotorOn : kAckMotorOff);
    } else if (port == 2 && bank_ == 0) {  // PARAMETER
        if (params_.size() < 16) params_.push_back(v);
    } else if (port == 2 && bank_ == 1) {  // HINTMSK
        mask_ = v & 0x1F;
    } else if (port == 3 && bank_ == 0) {  // HCHPCTL: BFRD loads the sector, 0 empties the FIFO
        data_pos_ = 0;
        data_size_ = 0;
        if ((v & 0x80) && have_sector_) {
            data_ = sector_;
            const bool whole = mode_ & 0x20;  // 924h: all but the 12 sync bytes
            data_off_ = whole ? 12 : 24;
            data_size_ = whole ? 0x924 : 0x800;
        }
    } else if (port == 3 && bank_ == 1) {  // HCLRCTL
        if (v & 0x40) params_.clear();
        const bool pending = flags_ & 7;
        flags_ &= static_cast<uint8_t>(~(v & 0x1F));
        if (pending && !(flags_ & 7)) ready_ = now + kAfterAck;
    } else if (bank_ == 2 && port >= 2) {  // ATV0 (L to L), ATV1 (L to R)
        atv_next_[port - 2] = v;
    } else if (bank_ == 3 && port <= 2) {  // ATV2 (R to R), ATV3 (R to L)
        atv_next_[port + 1] = v;
    } else if (bank_ == 3) {  // ADPCTL: bit 0 mutes XA-ADPCM, bit 5 applies ATV0-ATV3
        xa_muted_ = v & 1;
        if (v & 0x20) atv_ = atv_next_;
    }
    if (!was && irq_line()) irq_.raise(IrqLine::Cdrom);
}

void Cdrom::respond(uint8_t type, std::initializer_list<uint8_t> bytes) {
    const bool was = irq_line();
    std::copy(bytes.begin(), bytes.end(), resp_.begin());
    resp_size_ = static_cast<uint32_t>(bytes.size());
    resp_pos_ = 0;
    flags_ = type;
    if (!was && irq_line()) irq_.raise(IrqLine::Cdrom);
}

// A Play sector that raises no INT (not the end) is the disc turning on, so the CD audio
// keeps its pace: it waits for no acknowledge.
bool Cdrom::quiet_sector() const {
    if (state_ != State::Play || sector_due_ == kNever || !disc_) return false;
    const uint32_t next = pos_ + 1;
    return next < disc_->sectors() && !((mode_ & 0x02) && next >= play_end_);
}

// The next event that waits for the last INT's acknowledge, then kAfterAck.
uint64_t Cdrom::gated_event() const {
    if (flags_ & 7) return kNever;  // waits for the acknowledge, a register write
    const uint64_t due = std::min({cmd_due_, second_due_, quiet_sector() ? kNever : sector_due_});
    return due == kNever ? kNever : std::max(due, ready_);
}

uint64_t Cdrom::next_event() const { return std::min(gated_event(), quiet_sector() ? sector_due_ : kNever); }

void Cdrom::run(uint64_t now) {
    for (uint64_t at; (at = next_event()) <= now;) {
        const bool quiet = quiet_sector();
        // Ties go to the command, then its second response, then the sector.
        if (gated_event() == at && cmd_due_ <= second_due_ && (quiet || cmd_due_ <= sector_due_)) {
            cmd_due_ = kNever;
            execute(at);
        } else if (gated_event() == at && (quiet || second_due_ <= sector_due_)) {
            second_due_ = kNever;
            finish();
        } else {
            sector_due_ = kNever;
            sector(at);
        }
    }
}

void Cdrom::stop_reading(State to) {
    state_ = to;
    seeking_ = false;
    sector_due_ = kNever;
}

void Cdrom::execute(uint64_t t) {
    const uint8_t c = cmd_;
    const std::vector<uint8_t>& p = cmd_params_;
    const Params params = check_params(c, p.size());
    if (params == Params::Unknown) return error(0x40);
    if (params == Params::Wrong) return error(0x20);
    if (needs_disc(c) && !disc_) return error(0x80);
    const uint8_t s = stat();  // most first responses show the state before the command
    const auto second = [&](uint64_t delay) {
        second_cmd_ = c;
        second_due_ = t + delay;
    };
    // When a read or Play's head is in place: after a seek to a new place or a spin-up, or
    // when a seek still going finishes. Drops any second response still due.
    // shortcut: so a late Stop or Pause doesn't stop the read; psx-spx calls it unpredictable.
    const auto head_ready = [&](bool moved) {
        const bool seek_due = second_due_ != kNever && (second_cmd_ == 0x15 || second_cmd_ == 0x16);
        const uint64_t at = moved || !motor_ ? t + kSeek : seek_due ? second_due_ : t;
        seeking_ = moved || seek_due;
        second_due_ = kNever;
        motor_ = true;
        return at;
    };
    switch (c) {
        case 0x01: return respond(3, {s});  // Getstat
        case 0x02: {                         // Setloc mm ss ff, BCD
            uint32_t m, sec, f;
            if (!from_bcd(p[0], &m) || !from_bcd(p[1], &sec) || !from_bcd(p[2], &f) || sec > 59 || f > 74) {
                return error(0x10);
            }
            setloc_ = std::max(m * 4500 + sec * 75 + f, kLeadIn) - kLeadIn;
            seek_pending_ = true;
            return respond(3, {s});
        }
        case 0x03: {  // Play [track]
            uint32_t track = 0;
            if (!p.empty() && !from_bcd(p[0], &track)) return error(0x10);
            const auto& tracks = disc_->tracks();
            bool moved = seek_pending_;
            if (track > 0 && track <= tracks.size()) {
                pos_ = tracks[track - 1].start;
                moved = true;
            } else if (seek_pending_) {
                pos_ = setloc_;
            }
            seek_pending_ = false;
            loc_ = pos_;
            const Track* tr = disc_->track_at(pos_);
            play_end_ = tr ? tr->end : disc_->sectors();
            state_ = State::Play;
            // shortcut: no report packets.
            sector_due_ = head_ready(moved) + sector_period();
            seeking_ = false;  // stat shows the play bit
            return respond(3, {s});
        }
        case 0x06:  // ReadN
        case 0x1B: {  // ReadS. shortcut: both read alike; we have no read errors to skip.
            const bool moved = seek_pending_;
            if (moved) loc_ = pos_ = setloc_;
            seek_pending_ = false;
            state_ = State::Read;
            sector_due_ = head_ready(moved) + sector_period();
            return respond(3, {s});
        }
        case 0x07:  // MotorOn
            if (motor_) return error(0x20);  // psx-spx: already on
            second(kSeek);
            return respond(3, {s});
        case 0x08:  // Stop: the first response already shows reading stopped
            stop_reading(State::Idle);
            second(kSeek);
            return respond(3, {stat()});
        case 0x09: {  // Pause
            const bool paused = state_ == State::Idle;
            stop_reading(State::Idle);
            second(paused ? kPausePaused : mode_ & 0x80 ? kPauseDouble : kPauseSingle);
            return respond(3, {s});
        }
        case 0x0A:  // Init: mode 20h, the motor on, its first response after that
            mode_ = 0x20;
            stop_reading(State::Idle);
            motor_ = disc_ != nullptr;
            second(kSeek);
            return respond(3, {stat()});
        case 0x0B: case 0x0C:  // Mute, Demute: CD-DA and XA-ADPCM
            muted_ = c == 0x0B;
            return respond(3, {s});
        case 0x0D:  // Setfilter file channel
            file_ = p[0];
            channel_ = p[1];
            return respond(3, {s});
        case 0x0E:  // Setmode
            mode_ = p[0];
            return respond(3, {s});
        case 0x0F: return respond(3, {s, mode_, 0, file_, channel_});  // Getparam
        case 0x10:  // GetlocL: the last sector's header and subheader
            if (!motor_) return error(0x80);
            return respond(3, {sector_[12], sector_[13], sector_[14], sector_[15], sector_[16], sector_[17], sector_[18],
                               sector_[19]});
        case 0x11: {  // GetlocP: track, index, the time in the track and on the disc
            if (!motor_) return error(0x80);
            const Track* tr = disc_->track_at(loc_);
            if (!tr) tr = &disc_->tracks().back();
            const bool in_pregap = loc_ < tr->start;
            const uint32_t rel = in_pregap ? tr->start - loc_ : loc_ - tr->start;
            const Msf a = lba_to_msf(loc_);
            return respond(3, {bcd(static_cast<uint32_t>(tr->number)), bcd(in_pregap ? 0 : 1), bcd(rel / 4500),
                               bcd(rel / 75 % 60), bcd(rel % 75), bcd(a.m), bcd(a.s), bcd(a.f)});
        }
        case 0x13:  // GetTN
            return respond(3, {s, 0x01, bcd(static_cast<uint32_t>(disc_->tracks().size()))});
        case 0x14: {  // GetTD track: its start, or the disc's end for track 0
            uint32_t track;
            if (!from_bcd(p[0], &track) || track > disc_->tracks().size()) return error(0x10);
            const Msf m = lba_to_msf(track == 0 ? disc_->sectors() : disc_->tracks()[track - 1].start);
            return respond(3, {s, bcd(m.m), bcd(m.s)});
        }
        case 0x15: case 0x16:  // SeekL, SeekP
            loc_ = pos_ = setloc_;
            seek_pending_ = false;
            stop_reading(State::Idle);
            seeking_ = true;
            motor_ = true;  // spun up by the seek
            second(kSeek);
            return respond(3, {s});
        case 0x19:  // Test: only 20h, the drive's version, vC0 (b), 18 Nov 1994
            if (p[0] != 0x20 || p.size() != 1) return error(0x10);
            return respond(3, {0x94, 0x11, 0x18, 0xC0});
        case 0x1A:  // GetID
            second(kGetIdSecond);
            return respond(3, {s});
        default: return error(0x40);
    }
}

void Cdrom::finish() {
    switch (second_cmd_) {
        case 0x07: motor_ = true; break;  // MotorOn
        case 0x08: motor_ = false; break;  // Stop
        case 0x15: case 0x16: seeking_ = false; break;
        case 0x1A:  // GetID
            if (!disc_) return respond(5, {0x08, 0x40, 0, 0, 0, 0, 0, 0});
            if (disc_->tracks().front().type == TrackType::Audio) return respond(5, {0x0A, 0x90, 0, 0, 0, 0, 0, 0});
            // A licensed data disc and its region string, 'S' 'C' 'E' 'A' (psx-spx).
            // shortcut: every data disc is licensed and the region is America (NTSC-U), the
            // owner's console; derive it from the BIOS once other regions are supported.
            return respond(2, {stat(), 0x00, 0x20, 0x00, 0x53, 0x43, 0x45, 0x41});
        default: break;  // Pause, Init
    }
    respond(2, {stat()});
}

// The drive's volume matrix and Mute, then the SPU (psx-spx ATV0-ATV3: 80h is unity, and
// the sum saturates).
void Cdrom::audio(int16_t left, int16_t right, bool xa) {
    if (!spu_) return;
    if (muted_ || (xa && xa_muted_)) left = right = 0;  // psx-spx: still sent, at volume 0
    const auto mix = [](int32_t a, uint8_t va, int32_t b, uint8_t vb) {
        return static_cast<int16_t>(std::clamp((a * va + b * vb) >> 7, -0x8000, 0x7FFF));
    };
    spu_->cd_input(mix(left, atv_[0], right, atv_[3]), mix(left, atv_[1], right, atv_[2]));
}

// A sector's 588 stereo frames; a data track plays as silence (psx-spx).
void Cdrom::play(uint32_t lba) {
    std::array<uint8_t, kRawSectorBytes> raw{};
    const Track* tr = disc_->track_at(lba);
    std::string err;
    if (tr && tr->type == TrackType::Audio && !disc_->read_raw(lba, raw.data(), &err)) {
        if (log_ && !read_failed_) log_(user_, ("cdrom: sector " + std::to_string(lba) + ": " + err).c_str());
        read_failed_ = true;
        raw.fill(0);
    }
    for (uint32_t i = 0; i < kRawSectorBytes; i += 4) {
        audio(static_cast<int16_t>(raw[i] | raw[i + 1] << 8), static_cast<int16_t>(raw[i + 2] | raw[i + 3] << 8), false);
    }
}

void Cdrom::sector(uint64_t t) {
    if (state_ == State::Play) {
        play(pos_);
        loc_ = ++pos_;
        if (pos_ >= disc_->sectors() || ((mode_ & 0x02) && pos_ >= play_end_)) {  // the end, or AutoPause
            stop_reading(State::Idle);
            return respond(4, {stat()});
        }
        sector_due_ = t + sector_period();
        return;
    }
    seeking_ = false;
    std::string err;
    if (pos_ >= disc_->sectors()) {
        stop_reading(State::Idle);
        return respond(4, {stat()});
    }
    // Read aside: a skipped or failed sector leaves the last one delivered for BFRD and GetlocL.
    std::array<uint8_t, kRawSectorBytes> raw;
    loc_ = pos_;
    if (!disc_->read_raw(pos_, raw.data(), &err)) {  // the dump's file failed: a seek error
        if (log_ && !read_failed_) log_(user_, ("cdrom: sector " + std::to_string(pos_) + ": " + err).c_str());
        read_failed_ = true;
        stop_reading(State::Idle);
        return respond(5, {static_cast<uint8_t>(stat() | 0x05), 0x04});
    }
    ++pos_;
    sector_due_ = t + sector_period();
    // psx-spx "Data/ADPCM Sector Filtering/Delivery": with XA-ADPCM on, a Mode 2 audio
    // real-time sector (of Setfilter's file and channel, with the filter on) goes to the SPU.
    // With the filter on, such a sector never goes to the CPU.
    // shortcut: no second delivery attempt; INTs wait for their acknowledge instead.
    const bool xa = raw[15] == 2 && (raw[18] & 0x44) == 0x44, filter = mode_ & 0x08;
    if (xa && (mode_ & 0x40) && (!filter || (raw[16] == file_ && raw[17] == channel_))) {
        xa_frames_.clear();
        xa_.decode(raw.data(), &xa_frames_);
        for (size_t i = 0; i < xa_frames_.size(); i += 2) audio(xa_frames_[i], xa_frames_[i + 1], true);
        return;
    }
    if (xa && filter) return;
    sector_ = raw;
    have_sector_ = true;
    respond(1, {stat()});
}

}  // namespace anqa::ps1
