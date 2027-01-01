#include "castlemist/format/saved_look.h"

#include <algorithm>
#include <iterator>

namespace castlemist::look {
namespace {

constexpr const char* kRaces[] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};

constexpr std::string_view kPrefix = "CFP1-";
constexpr size_t kLegacyBytes = 32, kCodeBytes = kLegacyBytes + kSavedLookBytes + 4;
/// What the add-on writes before the look. It reads any value there, and so does this.
constexpr uint8_t kLegacy[kLegacyBytes] = {0x22, 0x5b, 0xc9, 0xba, 0x13, 0xfa, 0x2f, 0x11, 0x7a, 0x40, 0xb1,
                                           0x27, 0x5f, 0x78, 0x16, 0xc7, 0x11, 0x5e, 0x88, 0x2b, 0xd0, 0xba,
                                           0x55, 0xf9, 0x4c, 0x9f, 0xfc, 0xbe, 0xa5, 0x82, 0xe4, 0xf5};

uint32_t crc32(std::span<const uint8_t> data) {
    uint32_t c = 0xFFFFFFFFu;
    for (const uint8_t b : data) {
        c ^= b;
        for (int k = 0; k < 8; ++k) c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}

int letter(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

}  // namespace

const char* SavedLook::race() const {
    const uint8_t r = bytes[look_byte::kRace];
    return r < std::size(kRaces) ? kRaces[r] : "";
}

std::string SavedLook::race_key() const { return std::string(race()) + gender(); }

float SavedLook::height() const {
    const uint8_t h = bytes[look_byte::kHeight];
    return h <= 15 ? 0.9f + static_cast<float>(h) / 75.0f : 1.0f;
}

int saved_look_race(std::string_view race) {
    for (size_t i = 0; i < std::size(kRaces); ++i)
        if (race == kRaces[i]) return static_cast<int>(i);
    return -1;
}

int look_byte_of_option(uint32_t option) {
    static constexpr uint8_t kAt[] = {0,  2,  3,  4,  44, 12, 14, 15, 16, 18, 7,  8,  9,  6,  10, 11, 19, 20, 21, 25,
                                      26, 22, 23, 24, 28, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 29};
    return option < std::size(kAt) ? kAt[option] : -1;
}

bool decode_base64(std::string_view text, std::vector<uint8_t>& out) {
    out.clear();
    size_t pad = 0;
    while (!text.empty() && text.back() == '=') {
        text.remove_suffix(1);
        ++pad;
    }
    if (pad > 2 || text.size() % 4 == 1 || (pad && (text.size() + pad) % 4)) return false;
    out.reserve(text.size() * 3 / 4);
    uint32_t bits = 0;
    int have = 0;
    for (const char c : text) {
        const int v = letter(c);
        if (v < 0) {
            out.clear();
            return false;
        }
        bits = bits << 6 | static_cast<uint32_t>(v);
        have += 6;
        if (have >= 8) {
            have -= 8;
            out.push_back(static_cast<uint8_t>(bits >> have));
        }
    }
    return true;
}

std::string face_code(const SavedLook& look) {
    std::vector<uint8_t> raw(std::begin(kLegacy), std::end(kLegacy));
    raw.insert(raw.end(), look.bytes.begin(), look.bytes.end());
    const uint32_t sum = crc32(raw);
    for (int k = 0; k < 4; ++k) raw.push_back(static_cast<uint8_t>(sum >> (8 * k)));
    static constexpr char kLetters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string code(kPrefix);
    static_assert(kCodeBytes % 3 == 0);
    for (size_t i = 0; i < raw.size(); i += 3) {
        const uint32_t v = static_cast<uint32_t>(raw[i]) << 16 | static_cast<uint32_t>(raw[i + 1]) << 8 | raw[i + 2];
        for (int k = 18; k >= 0; k -= 6) code += kLetters[v >> k & 63];
    }
    return code;
}

bool read_face_code(std::string_view text, SavedLook& look, std::string& why) {
    const size_t at = text.find(kPrefix);
    if (at == std::string_view::npos) {
        why = "There is no face code here. A face code starts with CFP1-.";
        return false;
    }
    std::string letters;
    for (size_t i = at + kPrefix.size(); i < text.size() && letters.size() < kFaceCodeLetters - kPrefix.size(); ++i) {
        if (blank(text[i])) continue;
        if (letter(text[i]) < 0) break;
        letters += text[i];
    }
    if (letters.size() < kFaceCodeLetters - kPrefix.size()) {
        why = "The face code is cut off. Copy all of it: it has " + std::to_string(kFaceCodeLetters) + " letters.";
        return false;
    }
    std::vector<uint8_t> raw;
    if (!decode_base64(letters, raw) || raw.size() != kCodeBytes) {
        why = "The face code is damaged.";
        return false;
    }
    uint32_t sum = 0;
    for (size_t k = 0; k < 4; ++k) sum |= static_cast<uint32_t>(raw[kCodeBytes - 4 + k]) << (8 * k);
    if (sum != crc32(std::span(raw).first(kCodeBytes - 4))) {
        why = "The face code is damaged: a letter in it is wrong. Copy it again.";
        return false;
    }
    SavedLook read;
    std::copy_n(raw.begin() + static_cast<std::ptrdiff_t>(kLegacyBytes), kSavedLookBytes, read.bytes.begin());
    if (!read.usable()) {
        why = "The face code is for a race or sex the game does not have.";
        return false;
    }
    look = read;
    return true;
}

}  // namespace castlemist::look
