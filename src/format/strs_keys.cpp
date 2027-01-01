#include "castlemist/format/strs_keys.h"

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace castlemist::skeys {

// The two tables, published as immutable snapshots (review R46 M6). A load builds a new
// snapshot from the current one plus the file and swaps it in; every reader takes one
// snapshot for the whole call (or is handed one: review R46b M6), so a reload on the UI
// thread never mutates (or rehashes) a map a preview worker is iterating. The mutex only
// guards the pointer swap.
struct Tables {
    std::unordered_map<uint32_t, uint64_t>  keys;      // textId -> 8-byte password
    std::unordered_map<uint32_t, long long> textbase;  // fileId -> baseTextId
};

namespace {

std::mutex g_tables_mutex;
std::shared_ptr<const Tables> g_tables = std::make_shared<const Tables>();
std::mutex g_load_mutex;   // loads one at a time, so two loads cannot drop each other's rows

void publish(std::shared_ptr<const Tables> t) {
    std::lock_guard<std::mutex> lock(g_tables_mutex);
    g_tables = std::move(t);
}

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

inline uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

// Port of CptRc4 key-expansion (Gw2 sub_140D9F630): 8-byte key -> 20-byte key.
void expand_key(uint64_t key8, uint8_t out20[20]) {
    uint8_t kb[8];
    for (int i = 0; i < 8; ++i) kb[i] = static_cast<uint8_t>(key8 >> (8 * i));
    uint8_t buf[20];
    for (int i = 0; i < 20; ++i) buf[i] = kb[i % 8];
    uint32_t A, B, C, D, E;
    std::memcpy(&A, buf + 0, 4);  std::memcpy(&B, buf + 4, 4);
    std::memcpy(&C, buf + 8, 4);  std::memcpy(&D, buf + 12, 4);
    std::memcpy(&E, buf + 16, 4);
    uint32_t t   = A - 1615554381u;
    uint32_t v15 = rol(t, 5) + B + 1722862861u;
    uint32_t v16 = rol(t, 30);
    uint32_t v17 = ((~(t & 0x22222222u)) & 0x7BF36AE2u) - 214083945u + C + rol(v15, 5);
    uint32_t v18 = (v15 & (v16 ^ 0x59D148C0u)) ^ 0x59D148C0u;
    uint32_t v19 = rol(v15, 30);
    uint32_t v20 = v18 - 696916869u + D + rol(v17, 5);
    uint32_t A2 = A + rol(v20, 5) + E + (v16 ^ (v17 & (v19 ^ v16))) - 1269579175u;
    uint32_t B2 = B + v20;
    uint32_t C2 = C + rol(v17, 30);
    uint32_t D2 = D + v19;
    uint32_t E2 = E + v16;
    std::memcpy(out20 + 0, &A2, 4);  std::memcpy(out20 + 4, &B2, 4);
    std::memcpy(out20 + 8, &C2, 4);  std::memcpy(out20 + 12, &D2, 4);
    std::memcpy(out20 + 16, &E2, 4);
}

// Standard RC4 (CptRc4 KSA + PRGA) over `payload` with the 20-byte key, in place.
void rc4(const uint8_t key[20], std::vector<uint8_t>& buf) {
    uint8_t S[256];
    for (int i = 0; i < 256; ++i) S[i] = static_cast<uint8_t>(i);
    int j = 0;
    for (int i = 0; i < 256; ++i) {
        j = (j + S[i] + key[i % 20]) & 0xFF;
        std::swap(S[i], S[j]);
    }
    int a = 0, b = 0;
    for (auto& c : buf) {
        a = (a + 1) & 0xFF;
        b = (b + S[a]) & 0xFF;
        std::swap(S[a], S[b]);
        c ^= S[(S[a] + S[b]) & 0xFF];
    }
}

// Range/bit-packing unpack (Gw2 sub_1410CFC50 core loop).
const wchar_t* kSymTable = L"0123456strnum()[]<>%#/:-'\" ,.!\n"; // symbols 1..31

std::wstring bitunpack(const uint8_t* pl, size_t n, uint16_t baseChar, uint8_t rangeBits) {
    std::wstring out;
    if (rangeBits == 0 || rangeBits > 16) return out;
    uint32_t acc = 0; int nbits = 0; size_t p = 0;
    size_t maxout = 8 * n / rangeBits + 1;
    const size_t tableLen = wcslen(kSymTable);
    for (size_t k = 0; k < maxout; ++k) {
        while (nbits <= 24) {
            if (p < n) acc |= static_cast<uint32_t>(pl[p++]) << nbits;
            nbits += 8;
        }
        uint32_t sym = acc & ((1u << rangeBits) - 1);
        acc >>= rangeBits; nbits -= rangeBits;
        if (sym == 0) break;
        if (sym < 0x20) {
            if (sym - 1 < tableLen) out.push_back(kSymTable[sym - 1]);
        } else {
            out.push_back(static_cast<wchar_t>(sym + baseChar - 32));
        }
    }
    return out;
}

// The record @p index of a strs blob.
struct RecordAt {
    uint16_t base = 0;
    uint8_t bits = 0;
    const uint8_t* payload = nullptr;
    size_t size = 0;
    bool plain() const { return base == 0 && bits == 16 && size % 2 == 0; }
};
bool find_record(const uint8_t* data, size_t size, uint32_t index, RecordAt& out) {
    if (size < 4 || std::memcmp(data, "strs", 4) != 0) return false;
    size_t off = 4;
    for (uint32_t i = 0; off + 6 <= size; ++i) {
        const uint16_t len = rd16(data + off);
        if (len < 6 || off + len > size) return false;
        if (i == index) {
            out = {rd16(data + off + 2), data[off + 4], data + off + 6, size_t{len} - 6u};
            return true;
        }
        off += len;
    }
    return false;
}

// Whether a key opens a record. Any key gives some text, so what comes out must look the way
// the game packs one (measured 2026-12-30 on 2,500 texts with their key and 10,000 with a wrong
// one: 2,493 and 39 pass). Its lowest letter is the record's base, its highest needs all the
// bits, nothing but zeros is left at the end, and it has no sign a text does not have.
bool key_opens(const RecordAt& r, uint64_t key) {
    if (r.bits < 5 || r.bits > 16 || !r.size) return false;
    std::vector<uint8_t> buf(r.payload, r.payload + r.size);
    uint8_t key20[20];
    expand_key(key, key20);
    rc4(key20, buf);

    std::vector<uint32_t> symbols;
    uint32_t acc = 0;
    int have = 0;
    for (uint8_t b : buf) {
        acc |= static_cast<uint32_t>(b) << have;
        have += 8;
        while (have >= r.bits) {
            symbols.push_back(acc & ((1u << r.bits) - 1));
            acc >>= r.bits;
            have -= r.bits;
        }
    }
    if (acc) return false;
    if (!symbols.empty() && symbols.back() == 0) symbols.pop_back();
    if (symbols.empty()) return false;
    uint32_t low = 0xffffffff, high = 0;
    size_t odd = 0;
    wchar_t before = 0;
    const auto upper = [](wchar_t c) { return c >= L'A' && c <= L'Z'; };
    const auto lower = [](wchar_t c) { return c >= L'a' && c <= L'z'; };
    const auto digit = [](wchar_t c) { return c >= L'0' && c <= L'9'; };
    for (uint32_t s : symbols) {
        if (s == 0) return false;
        high = s > high ? s : high;
        if (s >= 0x20) low = s < low ? s : low;
        const uint32_t c = s < 0x20 ? static_cast<uint32_t>(kSymTable[s - 1]) : s + r.base - 0x20;
        if ((c < 0x20 && c != L'\n') || (c >= 0x7f && c < 0xa0) || (c >= 0xd800 && c < 0xf900) || c >= 0xfff0) return false;
        const auto w = static_cast<wchar_t>(c);
        // "aB", "a1", "1a": now and then in a name, all over in junk.
        odd += (lower(before) && upper(w)) || (digit(before) && (lower(w) || upper(w))) || (digit(w) && (lower(before) || upper(before)));
        before = w;
    }
    if (low != 0xffffffff && low != 0x20) return false;
    if (high >> (r.bits - 1) == 0) return false;
    return odd * 8 <= symbols.size();
}

// Parse "a,b" integer rows; skip blank / '#' / header. cb(col0,col1_str).
template <class F>
long parse_csv(const std::wstring& path, F&& cb) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return -1;
    long n = 0; char line[256];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        char* comma = std::strchr(line, ',');
        if (!comma) continue;
        *comma = 0;
        // skip header row ("textId,..")
        if (line[0] < '0' || line[0] > '9') continue;
        cb(line, comma + 1);
        ++n;
    }
    fclose(f);
    return n;
}

// Merge the rows of a "textId,key8_hex" file into t.keys: the key count after, or -1.
long read_keys(const std::wstring& path, Tables& t) {
    const long r = parse_csv(path, [&](const char* a, const char* b) {
        uint32_t id = static_cast<uint32_t>(strtoul(a, nullptr, 10));
        uint64_t key = strtoull(b, nullptr, 16);
        if (id != 0xFFFFFFFFu && key) t.keys[id] = key;
    });
    return r < 0 ? -1 : static_cast<long>(t.keys.size());
}

// Merge the rows of a "fileId,baseTextId" file into t.textbase: rows read, or -1.
long read_textbase(const std::wstring& path, Tables& t) {
    return parse_csv(path, [&](const char* a, const char* b) {
        t.textbase[static_cast<uint32_t>(strtoul(a, nullptr, 10))] = static_cast<long long>(strtoll(b, nullptr, 10));
    });
}

} // namespace

Snapshot snapshot() {
    std::lock_guard<std::mutex> lock(g_tables_mutex);
    return g_tables;
}

long load_keys(const std::wstring& path) {
    std::lock_guard<std::mutex> loading(g_load_mutex);
    auto next = std::make_shared<Tables>(*snapshot());
    const long n = read_keys(path, *next);
    if (n >= 0) publish(std::move(next));
    return n;
}

PastedKey try_pasted_key(const uint8_t* data, size_t size, long long baseTextId, uint32_t index, uint64_t key) {
    RecordAt r;
    if (baseTextId < 0 || !find_record(data, size, index, r)) return PastedKey::NoText;
    if (!r.size) return PastedKey::Blank;
    if (r.plain()) return PastedKey::WasOpen;
    const auto text = static_cast<uint32_t>(baseTextId + index);
    std::lock_guard<std::mutex> loading(g_load_mutex);
    const Snapshot now = snapshot();
    if (const auto have = now->keys.find(text); have != now->keys.end() && key_opens(r, have->second)) return PastedKey::WasOpen;
    if (!key || !key_opens(r, key)) return PastedKey::DoesNotOpen;
    auto next = std::make_shared<Tables>(*now);
    next->keys[text] = key;
    publish(std::move(next));
    return PastedKey::Opened;
}

long load_textbase(const std::wstring& path) {
    std::lock_guard<std::mutex> loading(g_load_mutex);
    auto next = std::make_shared<Tables>(*snapshot());
    const long r = read_textbase(path, *next);
    if (r >= 0) publish(std::move(next));
    return r;
}

PairLoad load_keys_and_textbase(const std::wstring& keys_path, const std::wstring& textbase_path) {
    std::lock_guard<std::mutex> loading(g_load_mutex);
    auto next = std::make_shared<Tables>(*snapshot());
    PairLoad r;   // a file that does not open (-1) adds no rows: parse_csv stops before reading
    r.keys = read_keys(keys_path, *next);
    r.textbase = read_textbase(textbase_path, *next);
    if (r.keys >= 0 || r.textbase >= 0) publish(std::move(next));
    return r;
}

bool   keys_ready()     { return !snapshot()->keys.empty(); }
size_t key_count()      { return snapshot()->keys.size(); }
bool   textbase_ready() { return !snapshot()->textbase.empty(); }
bool   textbase_ready(const Snapshot& t) { return !t->textbase.empty(); }

long long base_for_fileids(const std::vector<uint32_t>& file_ids) {
    const auto t = snapshot();
    for (uint32_t fid : file_ids) {
        auto it = t->textbase.find(fid);
        if (it != t->textbase.end()) return it->second;
    }
    return -1;
}

std::vector<castlemist::strs::Record> records(const uint8_t* data, size_t size, long long baseTextId) {
    std::vector<castlemist::strs::Record> recs = castlemist::strs::records(data, size);
    if (size < 4 || std::memcmp(data, "strs", 4) != 0) return recs;
    const auto t = snapshot();
    const auto& keys = t->keys;
    // Walk the payloads again in lockstep so packed records can be decrypted.
    size_t off = 4;
    for (auto& r : recs) {
        if (off + 6 > size) break;
        const uint8_t* payload = data + off + 6;
        size_t payload_len = (r.recLen >= 6) ? (size_t)r.recLen - 6 : 0;
        r.textId = (baseTextId >= 0) ? baseTextId + r.index : -1;
        if (r.packed) {
            auto it = (r.textId >= 0) ? keys.find((uint32_t)r.textId) : keys.end();
            if (it != keys.end()) {
                std::vector<uint8_t> buf(payload, payload + payload_len);
                uint8_t key20[20];
                expand_key(it->second, key20);
                rc4(key20, buf);
                r.text = bitunpack(buf.data(), buf.size(), r.baseChar, r.rangeBits);
                r.locked = false;
            }
        }
        off += r.recLen;
    }
    return recs;
}

TextLocation locate_textid(const Snapshot& t, long long textId) {
    TextLocation loc;
    if (textId < 0 || t->textbase.empty()) return loc;
    uint32_t best = 0; long long bestBase = -1;
    for (const auto& kv : t->textbase) {
        if (kv.second <= textId && kv.second > bestBase) { bestBase = kv.second; best = kv.first; }
    }
    // Guard against picking a file the textId doesn't actually fall inside (files
    // hold ~1024 strings; reject if the gap is implausibly large).
    if (bestBase < 0 || textId - bestBase >= 4096) return loc;
    loc.file_id = best;
    loc.base = bestBase;
    return loc;
}

uint32_t fileid_for_textid(long long textId) { return locate_textid(snapshot(), textId).file_id; }

std::wstring decode_record_text(const uint8_t* data, size_t size, long long baseTextId, uint32_t target) {
    return decode_record_text(snapshot(), data, size, baseTextId, target);
}

std::wstring decode_record_text(const Snapshot& t, const uint8_t* data, size_t size, long long baseTextId,
                                uint32_t target) {
    if (size < 4 || std::memcmp(data, "strs", 4) != 0) return {};
    const auto& keys = t->keys;
    size_t off = 4; uint32_t index = 0;
    while (off + 6 <= size) {
        uint16_t rec_len = rd16(data + off);
        if (rec_len < 6 || off + rec_len > size) break;
        if (index == target) {
            uint16_t base_char = rd16(data + off + 2);
            uint8_t  range_bits = data[off + 4];
            const uint8_t* payload = data + off + 6;
            size_t payload_len = static_cast<size_t>(rec_len) - 6;
            if (base_char == 0 && range_bits == 16 && (payload_len % 2) == 0) {
                std::wstring text(reinterpret_cast<const wchar_t*>(payload), payload_len / 2);
                if (!text.empty() && text.back() == L'\0') text.pop_back();
                return text;
            }
            long long textId = (baseTextId >= 0) ? baseTextId + index : -1;
            auto it = (textId >= 0) ? keys.find(static_cast<uint32_t>(textId)) : keys.end();
            if (it != keys.end()) {
                std::vector<uint8_t> buf(payload, payload + payload_len);
                uint8_t key20[20];
                expand_key(it->second, key20);
                rc4(key20, buf);
                return bitunpack(buf.data(), buf.size(), base_char, range_bits);
            }
            return {}; // packed, no key
        }
        off += rec_len; ++index;
    }
    return {};
}

std::wstring decode(const uint8_t* data, size_t size, long long baseTextId) {
    if (size < 4 || std::memcmp(data, "strs", 4) != 0) return L"(not a strs container)";
    const auto t = snapshot();
    const auto& keys = t->keys;
    std::wstring out;
    wchar_t line[160];
    size_t off = 4;
    uint32_t index = 0, raw_count = 0, dec_count = 0, locked_count = 0;

    while (off + 6 <= size) {
        uint16_t rec_len = rd16(data + off);
        if (rec_len < 6 || off + rec_len > size) break;
        uint16_t base_char = rd16(data + off + 2);
        uint8_t  range_bits = data[off + 4];
        const uint8_t* payload = data + off + 6;
        size_t payload_len = static_cast<size_t>(rec_len) - 6;

        if (base_char == 0 && range_bits == 16 && (payload_len % 2) == 0) {
            std::wstring text(reinterpret_cast<const wchar_t*>(payload), payload_len / 2);
            if (!text.empty() && text.back() == L'\0') text.pop_back();
            swprintf(line, 160, L"#%u  ", index);
            out += line; out += text; out += L"\r\n";
            ++raw_count;
        } else {
            long long textId = (baseTextId >= 0) ? baseTextId + index : -1;
            auto it = (textId >= 0) ? keys.find(static_cast<uint32_t>(textId)) : keys.end();
            if (it != keys.end()) {
                std::vector<uint8_t> buf(payload, payload + payload_len);
                uint8_t key20[20];
                expand_key(it->second, key20);
                rc4(key20, buf);
                std::wstring text = bitunpack(buf.data(), buf.size(), base_char, range_bits);
                swprintf(line, 160, L"#%u  ", index);
                out += line; out += text; out += L"\r\n";
                ++dec_count;
            } else {
                swprintf(line, 160,
                         L"#%u  [packed base=0x%04X rb=%u len=%u]  <no key%s>\r\n",
                         index, base_char, range_bits, rec_len,
                         textId < 0 ? L": textbase unknown" : L" for this textId");
                out += line;
                ++locked_count;
            }
        }
        off += rec_len;
        ++index;
    }

    wchar_t header[320];
    swprintf(header, 320,
             L"=== strs string table ===\r\n%u records (%u raw UTF-16, %u decrypted, %u locked)"
             L"  [keys loaded: %zu]\r\n\r\n",
             index, raw_count, dec_count, locked_count, keys.size());
    return std::wstring(header) + out;
}

} // namespace castlemist::skeys
