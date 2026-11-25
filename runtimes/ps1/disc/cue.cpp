#include "disc/cue.h"

#include <cctype>

namespace anqa::ps1 {
namespace {

constexpr size_t kMaxCueBytes = 64 * 1024;

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        if (std::toupper(static_cast<unsigned char>(a[i])) != std::toupper(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// The next word of `rest`, or a "quoted string" without its quotes. Empty at the end.
std::optional<std::string_view> next_word(std::string_view& rest) {
    rest = trim(rest);
    if (rest.empty()) return std::string_view{};
    if (rest.front() == '"') {
        const size_t end = rest.find('"', 1);
        if (end == std::string_view::npos) return std::nullopt;  // unclosed quote
        const std::string_view word = rest.substr(1, end - 1);
        rest.remove_prefix(end + 1);
        return word;
    }
    size_t end = 0;
    while (end < rest.size() && rest[end] != ' ' && rest[end] != '\t') end++;
    const std::string_view word = rest.substr(0, end);
    rest.remove_prefix(end);
    return word;
}

std::optional<int> parse_number(std::string_view s, int max) {
    if (s.empty() || s.size() > 2) return std::nullopt;
    int v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return std::nullopt;
        v = v * 10 + (c - '0');
    }
    if (v > max) return std::nullopt;
    return v;
}

}  // namespace

std::optional<uint32_t> parse_msf(std::string_view text) {
    if (text.size() < 8) return std::nullopt;
    const size_t c1 = text.find(':');
    const size_t c2 = text.find(':', c1 == std::string_view::npos ? 0 : c1 + 1);
    if (c1 == std::string_view::npos || c2 == std::string_view::npos) return std::nullopt;
    const auto m = parse_number(text.substr(0, c1), 99);
    const auto s = parse_number(text.substr(c1 + 1, c2 - c1 - 1), 59);
    const auto f = parse_number(text.substr(c2 + 1), 74);
    if (!m || !s || !f) return std::nullopt;
    return static_cast<uint32_t>((*m * 60 + *s) * 75 + *f);
}

bool is_plain_name(std::string_view name) {
    if (name.empty() || name == "." || name == "..") return false;
    for (char c : name) {
        if (c == '/' || c == '\\' || static_cast<unsigned char>(c) < 0x20 || c == 0x7f) return false;
    }
    return true;
}

const char* track_type_name(TrackType type) {
    switch (type) {
        case TrackType::Mode1: return "MODE1/2352";
        case TrackType::Mode2: return "MODE2/2352";
        case TrackType::Audio: return "AUDIO";
    }
    return "?";
}

std::optional<Cue> parse_cue(std::string_view text, std::string* err) {
    auto fail = [&](size_t line, const std::string& why) -> std::optional<Cue> {
        *err = line ? "line " + std::to_string(line) + ": " + why : why;
        return std::nullopt;
    };
    if (text.size() > kMaxCueBytes) return fail(0, "cue sheet larger than 64 KiB");
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);  // UTF-8 BOM

    Cue cue;
    size_t line_no = 0;
    while (!text.empty()) {
        line_no++;
        const size_t nl = text.find('\n');
        std::string_view rest = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);

        const auto keyword = next_word(rest);
        if (!keyword) return fail(line_no, "unclosed quote");
        if (keyword->empty()) continue;
        const std::string_view key = *keyword;
        CueTrack* track = cue.tracks.empty() ? nullptr : &cue.tracks.back();

        if (iequals(key, "FILE")) {
            const auto name = next_word(rest);
            const auto type = next_word(rest);
            if (!name || !type) return fail(line_no, "unclosed quote");
            if (name->empty() || type->empty()) return fail(line_no, "FILE needs a name and a type");
            if (!iequals(*type, "BINARY")) return fail(line_no, "FILE type " + std::string(*type) + " not supported (only BINARY)");
            if (!is_plain_name(*name)) return fail(line_no, "FILE \"" + std::string(*name) + "\" must be a plain file name next to the cue sheet");
            cue.files.emplace_back(*name);
        } else if (iequals(key, "TRACK")) {
            const auto num = next_word(rest);
            const auto type = next_word(rest);
            if (cue.files.empty()) return fail(line_no, "TRACK before any FILE");
            const auto n = num ? parse_number(*num, 99) : std::nullopt;
            if (!n || *n == 0) return fail(line_no, "bad track number");
            const int expected = track ? track->number + 1 : *n;
            if (*n != expected) return fail(line_no, "track " + std::to_string(*n) + " out of order");
            if (track && track->indexes.empty()) return fail(line_no, "track " + std::to_string(track->number) + " has no INDEX");
            TrackType t;
            if (type && iequals(*type, "MODE2/2352")) t = TrackType::Mode2;
            else if (type && iequals(*type, "MODE1/2352")) t = TrackType::Mode1;
            else if (type && iequals(*type, "AUDIO")) t = TrackType::Audio;
            else return fail(line_no, "track type " + std::string(type ? *type : "") + " not supported yet (MODE1/2352, MODE2/2352 and AUDIO are)");
            cue.tracks.push_back({*n, t, cue.files.size() - 1, {}});
        } else if (iequals(key, "INDEX")) {
            const auto num = next_word(rest);
            const auto at = next_word(rest);
            if (!track || track->file != cue.files.size() - 1) return fail(line_no, "INDEX outside a track");
            const auto n = num ? parse_number(*num, 99) : std::nullopt;
            const auto frame = at ? parse_msf(*at) : std::nullopt;
            if (!n || !frame) return fail(line_no, "INDEX needs a number and mm:ss:ff");
            if (!track->indexes.empty() && *n != track->indexes.back().number + 1) return fail(line_no, "INDEX " + std::to_string(*n) + " out of order");
            if (track->indexes.empty() && *n > 1) return fail(line_no, "a track's first INDEX must be 00 or 01");
            if (!track->indexes.empty() && *frame < track->indexes.back().frame) return fail(line_no, "INDEX goes backwards");
            // Within one FILE, a track starts at or after the previous track's last index.
            if (track->indexes.empty() && cue.tracks.size() > 1) {
                const CueTrack& prev = cue.tracks[cue.tracks.size() - 2];
                if (prev.file == track->file && *frame < prev.indexes.back().frame) return fail(line_no, "INDEX before the previous track's");
            }
            track->indexes.push_back({*n, *frame});
        } else if (iequals(key, "PREGAP") || iequals(key, "POSTGAP")) {
            const bool pre = iequals(key, "PREGAP");
            const auto at = next_word(rest);
            const auto frames = at ? parse_msf(*at) : std::nullopt;
            if (!track) return fail(line_no, std::string(key) + " outside a track");
            if (!frames) return fail(line_no, std::string(key) + " needs mm:ss:ff");
            if (pre && !track->indexes.empty()) return fail(line_no, "PREGAP after INDEX");
            if (!pre && track->indexes.empty()) return fail(line_no, "POSTGAP before INDEX");
            (pre ? track->pregap : track->postgap) = *frames;
        } else if (iequals(key, "REM") || iequals(key, "CATALOG") || iequals(key, "CDTEXTFILE") ||
                   iequals(key, "TITLE") || iequals(key, "PERFORMER") || iequals(key, "SONGWRITER") ||
                   iequals(key, "FLAGS") || iequals(key, "ISRC")) {
            continue;  // information only
        } else {
            return fail(line_no, "unknown command " + std::string(key));
        }
        const auto extra = next_word(rest);
        if (!extra || !extra->empty()) return fail(line_no, "unexpected text after " + std::string(key));
    }
    if (cue.tracks.empty()) return fail(0, "no tracks");
    for (const CueTrack& t : cue.tracks) {
        bool has01 = false;
        for (const CueIndex& i : t.indexes) has01 |= i.number == 1;
        if (!has01) return fail(0, "track " + std::to_string(t.number) + " has no INDEX 01");
    }
    for (size_t f = 0; f < cue.files.size(); f++) {
        bool used = false;
        for (const CueTrack& t : cue.tracks) used |= t.file == f;
        if (!used) return fail(0, "FILE \"" + cue.files[f] + "\" has no tracks");
    }
    return cue;
}

}  // namespace anqa::ps1
