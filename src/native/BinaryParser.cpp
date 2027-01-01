#include "castlemist/native/BinaryParser.h"
#include <cstring>
#include <cstdio>
#include <algorithm>

bool BinaryParser::hasBytes(size_t n) const {
    return m_buffer && (m_cursor + n <= m_buffer->size());
}

template <typename T>
T BinaryParser::readRaw() {
    T value{};
    if (!hasBytes(sizeof(T))) {
        // Clamp cursor to end so callers relying on m_cursor for offsets stay sane.
        m_cursor = m_buffer ? m_buffer->size() : 0;
        return value;
    }
    std::memcpy(&value, m_buffer->data() + m_cursor, sizeof(T));
    m_cursor += sizeof(T);
    if (!m_littleEndian && sizeof(T) > 1) {
        auto* bytes = reinterpret_cast<uint8_t*>(&value);
        std::reverse(bytes, bytes + sizeof(T));
    }
    return value;
}

int64_t BinaryParser::resolveCount(const nlohmann::json& field) {
    if (!field.contains("count")) return 1;
    const auto& c = field["count"];
    if (c.is_number_integer()) return c.get<int64_t>();
    if (c.is_string()) {
        auto it = m_values.find(c.get<std::string>());
        return (it != m_values.end()) ? it->second : 0;
    }
    return 1;
}

ParsedNodePtr BinaryParser::parseField(const nlohmann::json& field) {
    auto node = std::make_shared<ParsedNode>();
    std::string name = field.value("name", std::string("field"));
    std::string type = field.value("type", std::string("uint8"));
    node->name = name;
    node->typeName = type;
    node->offset = m_cursor;

    // --- Nested struct (optionally repeated) ---
    if (type == "struct" && field.contains("fields")) {
        if (!field.contains("count")) {
            auto sub = parseFieldList(field["fields"], name);
            node->children = sub->children;
            node->size = m_cursor - node->offset;
            return node;
        }
        int64_t count = resolveCount(field);
        for (int64_t i = 0; i < count; ++i) {
            node->children.push_back(parseFieldList(field["fields"], name + "[" + std::to_string(i) + "]"));
        }
        node->size = m_cursor - node->offset;
        node->valueString = "[" + std::to_string(count) + " elements]";
        return node;
    }

    // --- skip ---
    if (type == "skip") {
        int64_t count = resolveCount(field);
        m_cursor += (size_t)std::max<int64_t>(count, 0);
        node->size = (size_t)std::max<int64_t>(count, 0);
        node->valueString = "(skipped " + std::to_string(count) + " bytes)";
        return node;
    }

    // --- strings ---
    if (type == "cstring") {
        std::string s;
        while (hasBytes(1)) {
            uint8_t c = readRaw<uint8_t>();
            if (c == 0) break;
            s.push_back((char)c);
        }
        node->valueString = s;
        node->size = m_cursor - node->offset;
        return node;
    }
    if (type == "char") {
        int64_t count = resolveCount(field);
        std::string s;
        for (int64_t i = 0; i < count && hasBytes(1); ++i) {
            s.push_back((char)readRaw<uint8_t>());
        }
        node->valueString = s;
        node->size = m_cursor - node->offset;
        return node;
    }

    // --- numeric scalar / array ---
    auto readOne = [&]() -> std::string {
        if (!hasBytes(1)) return "<eof>";
        if (type == "int8")   return std::to_string((int)(int8_t)readRaw<uint8_t>());
        if (type == "uint8")  { int64_t v = readRaw<uint8_t>();  m_values[name] = v; return std::to_string(v); }
        if (type == "int16")  return std::to_string(readRaw<int16_t>());
        if (type == "uint16") { int64_t v = readRaw<uint16_t>(); m_values[name] = v; return std::to_string(v); }
        if (type == "int32")  return std::to_string(readRaw<int32_t>());
        if (type == "uint32") { int64_t v = readRaw<uint32_t>(); m_values[name] = v; return std::to_string(v); }
        if (type == "int64")  return std::to_string(readRaw<int64_t>());
        if (type == "uint64") { int64_t v = (int64_t)readRaw<uint64_t>(); m_values[name] = v; return std::to_string(v); }
        if (type == "float")  return std::to_string(readRaw<float>());
        if (type == "double") return std::to_string(readRaw<double>());
        return "<unknown type: " + type + ">";
    };

    bool isArray = field.contains("count");
    if (!isArray) {
        node->valueString = readOne();
    } else {
        int64_t count = resolveCount(field);
        std::string joined;
        for (int64_t i = 0; i < count; ++i) {
            if (!hasBytes(1)) { joined += "<eof>"; break; }
            joined += readOne();
            if (i + 1 < count) joined += ", ";
        }
        node->valueString = "[" + joined + "]";
    }
    node->size = m_cursor - node->offset;
    return node;
}

ParsedNodePtr BinaryParser::parseFieldList(const nlohmann::json& fields, const std::string& groupName) {
    auto group = std::make_shared<ParsedNode>();
    group->name = groupName;
    group->typeName = "struct";
    group->offset = m_cursor;
    for (const auto& f : fields) {
        group->children.push_back(parseField(f));
    }
    group->size = m_cursor - group->offset;
    return group;
}

bool BinaryParser::parse(const std::vector<uint8_t>& data,
                          const nlohmann::json& templateJson,
                          ParsedNodePtr& outRoot,
                          std::string& error) {
    return read(data, templateJson, outRoot, error, /*lazy=*/false);
}

bool BinaryParser::open(const std::vector<uint8_t>& data,
                         const nlohmann::json& templateJson,
                         ParsedNodePtr& outRoot,
                         std::string& error) {
    return read(data, templateJson, outRoot, error, /*lazy=*/true);
}

bool BinaryParser::read(const std::vector<uint8_t>& data,
                         const nlohmann::json& templateJson,
                         ParsedNodePtr& outRoot,
                         std::string& error,
                         bool lazy) {
    m_buffer = &data;
    m_cursor = 0;
    m_values.clear();
    m_littleEndian = templateJson.value("endian", std::string("little")) != "big";
    m_types = nullptr;
    m_typeSize.clear();

    // --- GW2 packfile registry mode ---
    if (templateJson.value("format", std::string()) == "gw2packfile") {
        try {
            outRoot = parseGw2Packfile(templateJson, error);
            if (outRoot && !lazy) {
                size_t budget = 4000000u;
                expandAll(*outRoot, budget);
            }
        } catch (const std::exception& e) {
            error = std::string("GW2 parse error: ") + e.what();
            return false;
        }
        return outRoot != nullptr;
    }

    if (!templateJson.contains("fields") || !templateJson["fields"].is_array()) {
        error = "Template must contain a top-level 'fields' array.";
        return false;
    }

    try {
        std::string rootName = templateJson.value("name", std::string("Root"));
        outRoot = parseFieldList(templateJson["fields"], rootName);
    } catch (const std::exception& e) {
        error = std::string("Parse error: ") + e.what();
        return false;
    }
    return true;
}

// =====================================================================
// GW2 packfile mode (data-driven; follows ArenaNet self-relative pointers)
// =====================================================================
static const std::unordered_map<std::string,int> kScalarSize = {
    {"byte",1},{"byte3",3},{"byte4",4},{"byte16",16},{"word",2},{"word3",6},
    {"dword",4},{"dword2",8},{"dword4",16},{"qword",8},{"float",4},{"float2",8},
    {"float3",12},{"float4",16},{"double",8},{"token32",4},{"token64",8},
};
// "fileref" is not a scalar: like "filename" it is a self-relative pointer to the
// compressed fileId pair (PackCompositeFileDataV16.meshBase/meshOverlap sit one
// pointer apart), so gwString decodes both.

bool BinaryParser::inBounds(size_t pos, size_t n) const {
    return m_buffer && pos <= m_buffer->size() && n <= m_buffer->size() - pos;
}

template <typename T>
T BinaryParser::readAt(size_t pos) const {
    T v{};
    if (inBounds(pos, sizeof(T))) std::memcpy(&v, m_buffer->data() + pos, sizeof(T));
    return v;
}

uint64_t BinaryParser::readUIntAt(size_t pos, int bytes) const {
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i)
        if (inBounds(pos + (size_t)i, 1)) v |= (uint64_t)(*m_buffer)[pos + i] << (8 * i);
    return v;
}

std::string BinaryParser::gwScalar(const std::string& k) {
    auto it = kScalarSize.find(k);
    if (it == kScalarSize.end()) return std::string("<?>");
    size_t p = m_cursor; int sz = it->second;
    std::string out;
    auto flt = [&](int off){ return std::to_string(readAt<float>(p + off)); };
    if      (k == "byte")    out = std::to_string((unsigned)readAt<uint8_t>(p));
    else if (k == "word")    out = std::to_string(readAt<uint16_t>(p));
    else if (k == "dword") out = std::to_string(readAt<uint32_t>(p));
    else if (k == "qword")   out = std::to_string((unsigned long long)readAt<uint64_t>(p));
    else if (k == "float")   out = flt(0);
    else if (k == "double")  out = std::to_string(readAt<double>(p));
    else if (k == "float2")  out = flt(0) + ", " + flt(4);
    else if (k == "float3")  out = flt(0) + ", " + flt(4) + ", " + flt(8);
    else if (k == "float4")  out = flt(0) + ", " + flt(4) + ", " + flt(8) + ", " + flt(12);
    else if (k == "dword2")  out = std::to_string(readAt<uint32_t>(p)) + ", " + std::to_string(readAt<uint32_t>(p+4));
    else if (k == "dword4")  { for (int i=0;i<4;i++){ if(i) out+=", "; out+=std::to_string(readAt<uint32_t>(p+4*i)); } }
    else if (k == "word3")   { for (int i=0;i<3;i++){ if(i) out+=", "; out+=std::to_string(readAt<uint16_t>(p+2*i)); } }
    else if (k == "token32") { char b[16]; std::snprintf(b,sizeof b,"0x%08X",readAt<uint32_t>(p)); out=b; }
    else if (k == "token64") { char b[24]; std::snprintf(b,sizeof b,"0x%016llX",(unsigned long long)readAt<uint64_t>(p)); out=b; }
    else { for (int i=0;i<sz;i++){ char b[4]; std::snprintf(b,sizeof b,"%02X ",(unsigned)readAt<uint8_t>(p+i)); out+=b; } }
    m_cursor += (size_t)sz;
    return out;
}

ParsedNodePtr BinaryParser::gwString(const std::string& kind, const std::string& nodeName) {
    auto node = std::make_shared<ParsedNode>();
    node->name = nodeName; node->typeName = kind; node->offset = m_cursor;
    size_t ptrPos = m_cursor;
    uint64_t stored = readUIntAt(ptrPos, m_ptrBytes);
    m_cursor = ptrPos + (size_t)m_ptrBytes;
    if (stored == 0) { node->valueString = "(null)"; node->size = m_cursor - node->offset; return node; }
    size_t t = ptrPos + (size_t)stored;
    if (!inBounds(t, 1)) { node->valueString = "(OOB)"; node->size = m_cursor - node->offset; return node; }
    if (kind == "filename" || kind == "fileref") {
        // Byte-exact port of the game's fileName->fileId decoder
        // sub_140DAB4A0 (Arena\Services\File3\FileArchive.cpp:702), verified in
        // IDA: words are low, high, third, fourth; the id is
        //   0xFF00*high + low - 0xFF00FF
        // gated by a validity check (low/high must be >= 0x100; a non-zero
        // third must itself be >= 0x100 and fourth must be 0). An invalid ref
        // yields fileId 0 in-game, so we report the same rather than a bogus id.
        uint16_t lo     = inBounds(t + 1, 1) ? readAt<uint16_t>(t) : 0;
        uint16_t hi     = inBounds(t + 3, 1) ? readAt<uint16_t>(t + 2) : 0;
        uint16_t third  = inBounds(t + 5, 1) ? readAt<uint16_t>(t + 4) : 0;
        uint16_t fourth = inBounds(t + 7, 1) ? readAt<uint16_t>(t + 6) : 0;
        bool invalid = lo < 0x100 || hi < 0x100 ||
                       (third != 0 && (third < 0x100 || fourth != 0));
        if (invalid) {
            node->valueString = "fileId=0 (invalid)";
        } else {
            long id = 0xFF00L * (long)hi + (long)lo - 0xFF00FF;
            node->valueString = "fileId=" + std::to_string(id);
            if (third != 0) node->valueString += " subId=" + std::to_string(third);
        }
    } else if (kind == "char_ptr") {
        std::string s; size_t q = t;
        for (int i = 0; i < 4096 && inBounds(q, 1); ++i) { char c = (char)(*m_buffer)[q++]; if (!c) break; s += c; }
        node->valueString = s;
    } else { // wchar_ptr, UTF-16LE
        std::string s; size_t q = t;
        for (int i = 0; i < 4096 && inBounds(q, 2); ++i) { uint16_t c = readAt<uint16_t>(q); q += 2; if (!c) break; s += (c < 128) ? (char)c : '?'; }
        node->valueString = s;
    }
    node->size = m_cursor - node->offset;
    return node;
}

// ---------------------------------------------------------------------
// Level-by-level reading.
//
// A packfile's layout is fixed by its template: every field and element has a
// size known without reading it, and whatever it points to lies elsewhere. So a
// node is built with its own row only (name, type, value, offset, size and how
// many children it has) and a ParsedPending that says how to build the
// children. expand() builds them when they are wanted; parse() builds them all,
// which gives the tree the one-pass reader gave.
//
// The one-pass reader stopped an inline array where the file ends, so a struct
// that crosses the end of the file is shorter than its template says. endOf*()
// follow that rule: a part that fits in the file takes its fixed size, a part
// that does not is walked field by field.
// ---------------------------------------------------------------------
namespace {

const std::string kEmpty;
const std::string kFieldName = "field";
const std::string kDword = "dword";
const nlohmann::json kDwordElem = "dword";

// o[key] when it is a string, else dflt. Never throws.
const std::string& strOf(const nlohmann::json& o, const char* key, const std::string& dflt) {
    if (!o.is_object()) return dflt;
    auto it = o.find(key);
    return (it != o.end() && it->is_string()) ? it->get_ref<const std::string&>() : dflt;
}

const nlohmann::json* memberOf(const nlohmann::json& o, const char* key) {
    if (!o.is_object()) return nullptr;
    auto it = o.find(key);
    return it != o.end() ? &*it : nullptr;
}

bool isStringKind(const std::string& k) {
    return k == "filename" || k == "fileref" || k == "wchar_ptr" || k == "char_ptr";
}

size_t scalarSize(const std::string& k) {
    auto it = kScalarSize.find(k);
    return it == kScalarSize.end() ? 0 : (size_t)it->second;
}

size_t mulSat(size_t a, size_t b) {
    if (a == 0 || b == 0) return 0;
    return a > SIZE_MAX / b ? SIZE_MAX : a * b;
}

size_t addSat(size_t a, size_t b) { return a > SIZE_MAX - b ? SIZE_MAX : a + b; }

} // namespace

const nlohmann::json* BinaryParser::findType(const std::string& key) const {
    if (!m_types || !m_types->is_object()) return nullptr;
    auto it = m_types->find(key);
    return it != m_types->end() ? &*it : nullptr;
}

size_t BinaryParser::typeSize(const nlohmann::json& def) {
    auto it = m_typeSize.find(&def);
    if (it != m_typeSize.end()) return it->second;
    // A type that holds itself inline has no size; the template generator never
    // writes one. Counted as 0 while it is being measured, so this ends.
    m_typeSize[&def] = 0;
    size_t total = 0;
    if (const nlohmann::json* fields = memberOf(def, "fields"))
        for (const auto& f : *fields) total = addSat(total, fieldSize(f));
    m_typeSize[&def] = total;
    return total;
}

size_t BinaryParser::elemSize(const nlohmann::json& el) {
    if (el.is_string()) {
        const std::string& k = el.get_ref<const std::string&>();
        return isStringKind(k) ? (size_t)m_ptrBytes : scalarSize(k);
    }
    if (const nlohmann::json* key = memberOf(el, "struct")) {
        if (!key->is_string()) return 0;
        const nlohmann::json* def = findType(key->get_ref<const std::string&>());
        return def ? typeSize(*def) : 0;
    }
    return 0;
}

int64_t BinaryParser::arrayCount(const nlohmann::json& f) {
    const nlohmann::json* c = memberOf(f, "count");
    return (c && c->is_number()) ? c->get<int64_t>() : 0;
}

const nlohmann::json& BinaryParser::elementOf(const nlohmann::json& f, const char* key) {
    const nlohmann::json* el = memberOf(f, key);
    return el ? *el : kDwordElem;
}

size_t BinaryParser::fieldSize(const nlohmann::json& f) {
    const std::string& kind = strOf(f, "kind", kDword);
    if (kind == "struct") {
        const nlohmann::json* def = findType(strOf(f, "type", kEmpty));
        return def ? typeSize(*def) : 0;
    }
    if (kind == "array") {
        const int64_t count = arrayCount(f);
        return count > 0 ? mulSat((size_t)count, elemSize(elementOf(f, "element"))) : 0;
    }
    if (kind == "ptr" || isStringKind(kind)) return (size_t)m_ptrBytes;
    if (kind == "variant" || kind == "array_ptr" || kind == "ptr_array_ptr") return 4 + (size_t)m_ptrBytes;
    return scalarSize(kind);
}

// Where the cursor is after the struct `key` is read at `c`, called at nesting `depth`.
size_t BinaryParser::endOfStruct(const std::string& key, size_t c, int depth) {
    if (depth + 1 > 200) return c;
    const nlohmann::json* def = findType(key);
    if (!def) return c;
    const size_t fixed = typeSize(*def);
    if (inBounds(c, fixed)) return c + fixed;
    if (const nlohmann::json* fields = memberOf(*def, "fields"))
        for (const auto& f : *fields) c = endOfField(f, c, depth + 1);
    return c;
}

size_t BinaryParser::endOfElem(const nlohmann::json& el, size_t c, int depth) {
    if (el.is_string()) return addSat(c, elemSize(el));
    if (const nlohmann::json* key = memberOf(el, "struct"))
        return key->is_string() ? endOfStruct(key->get_ref<const std::string&>(), c, depth) : c;
    return c;
}

size_t BinaryParser::endOfField(const nlohmann::json& f, size_t c, int depth) {
    const size_t fixed = fieldSize(f);
    if (inBounds(c, fixed)) return c + fixed;
    const std::string& kind = strOf(f, "kind", kDword);
    if (kind == "struct") return endOfStruct(strOf(f, "type", kEmpty), c, depth);
    if (kind == "array") {
        const nlohmann::json& el = elementOf(f, "element");
        if (elemSize(el) == 0) return c;  // elements that take no bytes never move the cursor
        const int64_t count = arrayCount(f);
        for (int64_t i = 0; i < count; ++i) {
            if (!inBounds(c, 1)) break;
            c = endOfElem(el, c, depth);
        }
        return c;
    }
    return addSat(c, fixed);
}

// How many elements of `count` an array at `start` has: the one-pass reader
// stopped before the first element that starts at or past the end of the file.
size_t BinaryParser::elementsAt(const nlohmann::json& el, size_t start, int64_t count) {
    if (count <= 0 || !inBounds(start, 1)) return 0;
    const size_t each = elemSize(el);
    if (each == 0) return (size_t)count;
    const size_t room = m_buffer->size() - start;
    const size_t fit = room / each + (room % each ? 1 : 0);
    return std::min<size_t>((size_t)count, fit);
}

// The body of a struct node: its type, and its fields as children to build.
void BinaryParser::levelStruct(ParsedNode& node, const std::string& key, size_t& c, int depth) {
    node.typeName = key;
    node.offset = c;
    const nlohmann::json* def = depth + 1 > 200 ? nullptr : findType(key);
    if (!def) {
        node.valueString = (depth + 1 > 200) ? "(max depth)" : ("(missing type: " + key + ")");
        return;
    }
    const nlohmann::json* fields = memberOf(*def, "fields");
    if (fields && !fields->empty()) {
        auto p = std::make_unique<ParsedPending>();
        p->kind = ParsedPending::Kind::Fields;
        p->depth = (uint16_t)(depth + 1);
        p->def = fields;
        p->at = c;
        p->count = fields->size();
        node.pending = std::move(p);
    }
    c = endOfStruct(key, c, depth);
    node.size = c - node.offset;
}

ParsedNodePtr BinaryParser::levelElement(const nlohmann::json& elem, const std::string& nodeName, size_t& c,
                                         int depth) {
    if (elem.is_string()) {
        const std::string& k = elem.get_ref<const std::string&>();
        m_cursor = c;
        if (isStringKind(k)) {
            auto node = gwString(k, nodeName);
            c = m_cursor;
            return node;
        }
        auto node = std::make_shared<ParsedNode>();
        node->name = nodeName; node->typeName = k; node->offset = c;
        node->valueString = kScalarSize.count(k) ? gwScalar(k) : ("<unknown elem: " + k + ">");
        c = m_cursor;
        node->size = c - node->offset;
        return node;
    }
    auto node = std::make_shared<ParsedNode>();
    node->name = nodeName;
    const nlohmann::json* key = memberOf(elem, "struct");
    if (key && key->is_string()) {
        levelStruct(*node, key->get_ref<const std::string&>(), c, depth);
        return node;
    }
    node->valueString = "<bad elem>";
    return node;
}

ParsedNodePtr BinaryParser::levelField(const nlohmann::json& f, size_t& c, int depth) {
    const std::string& name = strOf(f, "name", kFieldName);
    const std::string& kind = strOf(f, "kind", kDword);
    if (isStringKind(kind)) {
        m_cursor = c;
        auto node = gwString(kind, name);
        c = m_cursor;
        return node;
    }
    auto node = std::make_shared<ParsedNode>();
    node->name = name; node->typeName = kind; node->offset = c;

    if (kind == "struct") {
        levelStruct(*node, strOf(f, "type", kEmpty), c, depth);
        node->size = c - node->offset;
        return node;
    }
    if (kind == "array") {
        const int64_t count = arrayCount(f);
        const nlohmann::json& el = elementOf(f, "element");
        const size_t n = elementsAt(el, c, count);
        if (n != 0) {
            auto p = std::make_unique<ParsedPending>();
            p->kind = ParsedPending::Kind::Elements;
            p->depth = (uint16_t)depth;
            p->def = &el;
            p->at = c;
            p->count = n;
            node->pending = std::move(p);
        }
        c = endOfField(f, c, depth);
        node->valueString = "[" + std::to_string(count) + "]";
        node->size = c - node->offset;
        return node;
    }
    if (kind == "ptr") {
        const size_t ptrPos = c;
        const uint64_t stored = readUIntAt(ptrPos, m_ptrBytes);
        c = ptrPos + (size_t)m_ptrBytes;
        if (stored != 0) {
            const size_t target = ptrPos + (size_t)stored;
            if (inBounds(target, 1)) {
                auto p = std::make_unique<ParsedPending>();
                p->kind = ParsedPending::Kind::One;
                p->depth = (uint16_t)depth;
                p->def = &elementOf(f, "target");
                p->at = target;
                p->count = 1;
                node->pending = std::move(p);
            } else node->valueString = "(ptr OOB)";
        } else node->valueString = "(null)";
        node->size = c - node->offset;
        return node;
    }
    if (kind == "variant") {
        // {u32 index; ptr} -> an instance of alternatives[index]
        const uint32_t index = (uint32_t)readUIntAt(c, 4);
        const size_t ptrPos = c + 4;
        const uint64_t stored = readUIntAt(ptrPos, m_ptrBytes);
        c = ptrPos + (size_t)m_ptrBytes;
        const nlohmann::json* alts = memberOf(f, "alternatives");
        const size_t altCount = (alts && alts->is_array()) ? alts->size() : 0;
        node->valueString = "index=" + std::to_string(index);
        if (stored == 0) {
            node->valueString += " (null)";
        } else if (index >= altCount) {
            node->valueString += " (no such alternative)";
        } else {
            const size_t target = ptrPos + (size_t)stored;
            if (inBounds(target, 1)) {
                auto p = std::make_unique<ParsedPending>();
                p->kind = ParsedPending::Kind::OneStruct;
                p->depth = (uint16_t)depth;
                p->def = &(*alts)[index];
                p->at = target;
                p->count = 1;
                node->pending = std::move(p);
            } else node->valueString += " (ptr OOB)";
        }
        node->size = c - node->offset;
        return node;
    }
    if (kind == "array_ptr" || kind == "ptr_array_ptr") {
        const uint32_t count = (uint32_t)readUIntAt(c, 4);
        const size_t ptrPos = c + 4;
        const uint64_t stored = readUIntAt(ptrPos, m_ptrBytes);
        c = ptrPos + (size_t)m_ptrBytes;
        node->valueString = "count=" + std::to_string(count);
        const nlohmann::json& el = elementOf(f, "element");
        if (stored != 0 && count != 0 && count < 5000000u) {
            const size_t target = ptrPos + (size_t)stored;
            if (inBounds(target, 1)) {
                auto p = std::make_unique<ParsedPending>();
                p->depth = (uint16_t)depth;
                p->def = &el;
                p->at = target;
                if (kind == "array_ptr") {
                    p->kind = ParsedPending::Kind::Elements;
                    p->count = elementsAt(el, target, count);
                } else {
                    // A table of pointers: an entry that is null or points outside the
                    // file has no child, so the children are counted off the table.
                    p->kind = ParsedPending::Kind::PointerElements;
                    p->table = count;
                    size_t live = 0;
                    for (uint32_t i = 0; i < count; ++i) {
                        const size_t pp = target + (size_t)i * (size_t)m_ptrBytes;
                        if (!inBounds(pp, 1)) { p->table = i; break; }
                        const uint64_t st2 = readUIntAt(pp, m_ptrBytes);
                        if (st2 != 0 && inBounds(pp + (size_t)st2, 1)) ++live;
                    }
                    p->count = live;
                }
                if (p->count != 0) node->pending = std::move(p);
            }
        }
        node->size = c - node->offset;
        return node;
    }
    // scalar
    m_cursor = c;
    node->valueString = kScalarSize.count(kind) ? gwScalar(kind) : ("<unknown kind: " + kind + ">");
    c = m_cursor;
    node->size = c - node->offset;
    return node;
}

size_t BinaryParser::expand(ParsedNode& node, size_t limit) {
    ParsedPending* p = node.pending.get();
    if (!p) return node.children.size();
    if (!m_buffer || !m_types) {  // nothing to read from: the node keeps what it has
        node.pending.reset();
        return node.children.size();
    }
    const size_t want = std::min(limit, p->count);
    if (want > node.children.size()) node.children.reserve(want);
    const nlohmann::json& def = *static_cast<const nlohmann::json*>(p->def);
    try {
        while (node.children.size() < want) {
            const size_t i = node.children.size();
            ParsedNodePtr child;
            switch (p->kind) {
            case ParsedPending::Kind::Fields:
                child = levelField(def[i], p->at, p->depth);
                break;
            case ParsedPending::Kind::Elements:
                if (!inBounds(p->at, 1)) { p->count = i; break; }
                child = levelElement(def, node.name + "[" + std::to_string(i) + "]", p->at, p->depth);
                break;
            case ParsedPending::Kind::PointerElements:
                while (!child && p->next < p->table) {
                    const size_t entry = p->next++;
                    const size_t pp = p->at + entry * (size_t)m_ptrBytes;
                    const uint64_t st2 = readUIntAt(pp, m_ptrBytes);
                    size_t t2 = pp + (size_t)st2;
                    if (st2 != 0 && inBounds(t2, 1))
                        child = levelElement(def, node.name + "[" + std::to_string(entry) + "]", t2, p->depth);
                }
                if (!child) p->count = i;
                break;
            case ParsedPending::Kind::One:
                child = levelElement(def, node.name + "*", p->at, p->depth);
                break;
            case ParsedPending::Kind::OneStruct:
                child = std::make_shared<ParsedNode>();
                child->name = node.name + "*";
                levelStruct(*child, def.is_string() ? def.get_ref<const std::string&>() : kEmpty, p->at, p->depth);
                break;
            }
            if (!child) break;
            node.children.push_back(std::move(child));
        }
    } catch (const std::exception&) {
        // A template this reader cannot follow: the node keeps the children it has.
        p->count = node.children.size();
    }
    const size_t built = node.children.size();
    if (built >= p->count) node.pending.reset();
    return built;
}

bool BinaryParser::isArray(const ParsedNode& node) {
    return node.pending && (node.pending->kind == ParsedPending::Kind::Elements ||
                            node.pending->kind == ParsedPending::Kind::PointerElements);
}

size_t BinaryParser::plainLeaves(const nlohmann::json& el, int depth) {
    if (depth > 200) return 0;
    if (el.is_string()) return scalarSize(el.get_ref<const std::string&>()) ? 1 : 0;
    const nlohmann::json* key = memberOf(el, "struct");
    const nlohmann::json* def = key && key->is_string() ? findType(key->get_ref<const std::string&>()) : nullptr;
    const nlohmann::json* fields = def ? memberOf(*def, "fields") : nullptr;
    if (!fields || fields->empty()) return 0;
    size_t total = 0;
    for (const auto& f : *fields) {
        const std::string& kind = strOf(f, "kind", kDword);
        size_t n = 0;
        if (kind == "struct") {
            n = plainLeaves(nlohmann::json{{"struct", strOf(f, "type", kEmpty)}}, depth + 1);
        } else if (kind == "array") {
            const int64_t count = arrayCount(f);
            // An empty array is one row of its own.
            n = count > 0 ? mulSat((size_t)count, plainLeaves(elementOf(f, "element"), depth + 1)) : 1;
        } else {
            n = scalarSize(kind) ? 1 : 0;
        }
        if (n == 0) return 0;
        total = addSat(total, n);
    }
    return total;
}

std::optional<BinaryParser::Elements> BinaryParser::elements(const ParsedNode& node) {
    const ParsedPending* p = node.pending.get();
    if (!p || p->kind != ParsedPending::Kind::Elements || !m_buffer || !m_types) return std::nullopt;
    const nlohmann::json& def = *static_cast<const nlohmann::json*>(p->def);
    const size_t each = elemSize(def), built = node.children.size();
    if (each == 0 || p->at < built * each) return std::nullopt;
    const size_t at = p->at - built * each;
    if (mulSat(p->count, each) == SIZE_MAX || !inBounds(at, p->count * each)) return std::nullopt;
    auto known = m_leaves.find(&def);
    if (known == m_leaves.end()) known = m_leaves.emplace(&def, plainLeaves(def, 0)).first;
    return Elements{at, each, p->count, &def, known->second, def.is_string() && known->second == 1};
}

ParsedNodePtr BinaryParser::childAt(ParsedNode& node, size_t i) {
    if (i < node.children.size()) return node.children[i];
    if (!node.pending || i >= node.pending->count) return nullptr;
    if (const std::optional<Elements> e = elements(node)) {
        size_t c = e->at + i * e->each;
        try {
            return levelElement(*static_cast<const nlohmann::json*>(e->def), node.name + "[" + std::to_string(i) + "]", c,
                                node.pending->depth);
        } catch (const std::exception&) {
            return nullptr;
        }
    }
    if (node.pending->kind == ParsedPending::Kind::PointerElements && node.children.empty() && m_buffer) {
        const ParsedPending& p = *node.pending;
        size_t entry = i;
        if (p.count != p.table) {  // some entries have no child
            size_t live = 0;
            for (entry = 0; entry < p.table; ++entry) {
                const size_t pp = p.at + entry * (size_t)m_ptrBytes;
                const uint64_t st = readUIntAt(pp, m_ptrBytes);
                if (st != 0 && inBounds(pp + (size_t)st, 1) && live++ == i) break;
            }
        }
        if (entry >= p.table) return nullptr;
        const size_t pp = p.at + entry * (size_t)m_ptrBytes;
        size_t c = pp + (size_t)readUIntAt(pp, m_ptrBytes);
        try {
            return levelElement(*static_cast<const nlohmann::json*>(p.def), node.name + "[" + std::to_string(entry) + "]", c, p.depth);
        } catch (const std::exception&) {
            return nullptr;
        }
    }
    expand(node, i + 1);
    return i < node.children.size() ? node.children[i] : nullptr;
}

// Builds everything under `node`, as the one-pass reader did. `budget` is the
// field nodes still allowed (the one-pass reader's 4 000 000 cap): past it the
// rest is left out and marked.
void BinaryParser::expandAll(ParsedNode& node, size_t& budget) {
    if (node.pending) {
        const bool fields = node.pending->kind == ParsedPending::Kind::Fields;
        const size_t count = node.pending->count;
        if (budget == 0 || (fields && count > budget)) {
            budget = 0;
            node.pending.reset();
            if (node.valueString.empty()) node.valueString = "(node cap)";
            return;
        }
        if (fields) budget -= count;
        expand(node);
    }
    for (const auto& child : node.children)
        if (child) expandAll(*child, budget);
}

ParsedNodePtr BinaryParser::parseGw2Packfile(const nlohmann::json& tpl, std::string& error) {
    m_types = tpl.contains("types") ? &tpl["types"] : nullptr;
    if (!m_types) { error = "gw2packfile template missing 'types'."; return nullptr; }
    static const nlohmann::json emptyObj = nlohmann::json::object();
    const nlohmann::json& chunks    = tpl.contains("chunks")    ? tpl["chunks"]    : emptyObj;
    const nlohmann::json& fileTypes = tpl.contains("fileTypes") ? tpl["fileTypes"] : emptyObj;
    // Per-chunk explicit schema pick from the UI: { "<chunkOffset>": "<typeKey>" }.
    // Lets the user apply a DIFFERENT strucTab to a chunk than the file-type default.
    const nlohmann::json& overrides = tpl.contains("chunkOverrides") ? tpl["chunkOverrides"] : emptyObj;

    size_t size = m_buffer->size();
    auto root = std::make_shared<ParsedNode>();
    root->name = "PackFile"; root->typeName = "gw2packfile"; root->offset = 0; root->size = size;

    if (size < 12 || (*m_buffer)[0] != 'P' || (*m_buffer)[1] != 'F') {
        error = "Not a PF packfile (missing 'PF' signature)."; return nullptr;
    }
    uint16_t pfVersion = readAt<uint16_t>(2);
    // Pointer width is encoded in PF version bit 2 (value & 4):
    //   set   -> 64-bit (8-byte) pointers,  clear -> 32-bit (4-byte).
    // Matches Gw2 Packfile.cpp:  v48 = (pfVersion & 4) ? 8 : 4.
    // A template may still force a width via "forcePointerSize": 32|64.
    int forced = tpl.value("forcePointerSize", 0);
    m_ptrBytes = (forced == 32) ? 4 : (forced == 64) ? 8 : ((pfVersion & 4) ? 8 : 4);
    m_typeSize.clear();  // sizes depend on the pointer width
    m_leaves.clear();

    // Container type = the file-type fourcc at offset 8; it selects which set of
    // strucTabs (chunk schemas) to use, because the same chunk fourcc (e.g. SKEL)
    // is registered by several file-types with DIFFERENT strucTabs.
    // A UI may override it via "containerOverride".
    std::string container = tpl.value("containerOverride", std::string());
    if (container.empty()) {
        char ctype[5] = {0};
        for (int i = 0; i < 4; ++i) ctype[i] = (char)(*m_buffer)[8 + i];
        container = ctype;
    }
    const nlohmann::json& group = fileTypes.contains(container) ? fileTypes[container] : emptyObj;

    uint16_t headerSize = readAt<uint16_t>(6);
    root->valueString = "container=" + container + ", PF v" + std::to_string(pfVersion) +
                        ", " + std::to_string(m_ptrBytes * 8) + "-bit ptr" +
                        (forced ? " (forced)" : " (auto)") +
                        (group.empty() ? "  [no file-type schema, using global]" : "");

    // Header detail node (so opening a file shows its header up-front).
    {
        auto h = std::make_shared<ParsedNode>();
        h->name = "Header"; h->typeName = "PF"; h->offset = 0; h->size = headerSize;
        auto add = [&](const std::string& n, const std::string& t, size_t off, size_t sz, const std::string& v){
            auto x = std::make_shared<ParsedNode>(); x->name=n; x->typeName=t; x->offset=off; x->size=sz; x->valueString=v; h->children.push_back(x);
        };
        add("signature","char[2]",0,2,"PF");
        add("pfVersion","uint16",2,2,std::to_string(pfVersion)+((pfVersion&4)?" (64-bit)":" (32-bit)"));
        add("headerSize","uint16",6,2,std::to_string(headerSize));
        add("containerType","char[4]",8,4,container);
        root->children.push_back(h);
    }

    size_t pos = headerSize >= 12 ? (size_t)headerSize : 12;

    while (pos + 16 <= size) {
        char fourcc[5] = {0};
        for (int i = 0; i < 4; ++i) fourcc[i] = (char)(*m_buffer)[pos + i];
        uint32_t chunkSize = (uint32_t)readUIntAt(pos + 4, 4);
        uint16_t version   = (uint16_t)readUIntAt(pos + 8, 2);
        uint16_t chunkHdr  = (uint16_t)readUIntAt(pos + 10, 2);
        size_t   dataStart = pos + chunkHdr;

        auto cnode = std::make_shared<ParsedNode>();
        cnode->name = std::string(fourcc) + "  (v" + std::to_string(version) + ")";
        cnode->typeName = "chunk"; cnode->offset = pos; cnode->size = (size_t)chunkSize + 8;

        // Resolve schema: explicit per-chunk override first, then file-type group, then global.
        std::string key; std::string vs = std::to_string(version);
        std::string offKey = std::to_string(pos);
        if (overrides.contains(offKey))                                  key = overrides[offKey].get<std::string>();
        else if (group.contains(fourcc) && group[fourcc].contains(vs))   key = group[fourcc][vs].get<std::string>();
        else if (chunks.contains(fourcc) && chunks[fourcc].contains(vs)) key = chunks[fourcc][vs].get<std::string>();
        if (!key.empty() && inBounds(dataStart, 1)) {
            // The chunk's root struct: its fields are the chunk node's own children.
            ParsedNode s;
            size_t c = dataStart;
            levelStruct(s, key, c, 0);
            cnode->pending = std::move(s.pending);
            if (!cnode->pending && !s.valueString.empty()) cnode->valueString = s.valueString;
        } else {
            cnode->valueString = key.empty() ? "(no schema for this chunk/version)" : "(bad data offset)";
        }
        root->children.push_back(cnode);

        size_t next = pos + 8 + (size_t)chunkSize;
        if (next <= pos) break;
        pos = next;
    }
    if (root->children.empty()) error = "No chunks found after PF header.";
    return root;
}

// =====================================================================
// ParsedFile
// =====================================================================
std::shared_ptr<ParsedFile> ParsedFile::open(std::shared_ptr<const std::vector<uint8_t>> bytes,
                                             std::shared_ptr<const nlohmann::json> tpl, std::string& error) {
    if (!bytes || !tpl) {
        error = "Nothing to read.";
        return nullptr;
    }
    std::shared_ptr<ParsedFile> file(new ParsedFile());
    file->m_bytes = std::move(bytes);
    file->m_template = std::move(tpl);
    if (!file->m_parser.open(*file->m_bytes, *file->m_template, file->m_root, error) || !file->m_root) return nullptr;
    return file;
}
