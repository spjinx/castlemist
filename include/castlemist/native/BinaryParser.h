#pragma once
#include "castlemist/native/ParsedNode.h"
#include <nlohmann/json.hpp>
#include <optional>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include <string>
#include <memory>

// Interprets a raw byte buffer according to a JSON schema ("template") and
// produces a ParsedNode tree that TreeView can render.
//
// Two template shapes are supported:
//
// 1) Linear template (010-Editor-like), a top-level "fields" array:
//    { "name":"MyFormat", "endian":"little", "fields":[ ... ] }
//    Field "type" values:
//      int8/uint8/int16/uint16/int32/uint32/int64/uint64/float/double
//      char (fixed str, needs "count") | cstring | skip | struct (+"fields")
//    "count": int literal OR name of an earlier sibling scalar.
//
// 2) GW2 packfile registry (data-driven, no recompile per format):
//    { "format":"gw2packfile", "pointerSize":64|32,
//      "chunks": { "MODL": {"70":"<typeKey>", ...}, ... },
//      "types":  { "<typeKey>": { "fields":[ <gwField>... ] }, ... } }
//    The engine walks the PF header + chunk headers, routes each chunk to its
//    root struct via (fourcc,version), and follows ArenaNet self-relative
//    pointers (width = pointerSize/8 bytes). See gen_gw2_json.py for encoding.
class BinaryParser {
public:
    // Reads the whole file into a tree, every node built.
    bool parse(const std::vector<uint8_t>& data,
               const nlohmann::json& templateJson,
               ParsedNodePtr& outRoot,
               std::string& error);

    // GW2 packfile mode, level by level: builds the root and its chunks only.
    // A node's children are built by expand(); ParsedNode::childCount() says
    // how many there are before that. Fully expanded, the tree is the one
    // parse() gives. `data` and `templateJson` must outlive every expand()
    // call (ParsedFile keeps them). Other templates are read whole, as parse().
    bool open(const std::vector<uint8_t>& data,
              const nlohmann::json& templateJson,
              ParsedNodePtr& outRoot,
              std::string& error);

    // Builds `node`'s children in order until `limit` of them exist (all by
    // default). Returns how many exist. The node must come from this parser's
    // last open().
    size_t expand(ParsedNode& node, size_t limit = SIZE_MAX);

    // How the elements of an array lie in the file, when they lie one after the
    // other, all of one size and all inside the file. Nothing for any other node.
    struct Elements {
        size_t at = 0, each = 0, count = 0;
        const void* def = nullptr;  // what they are: the same for the same field of the same template
        size_t leaves = 0;          // values in one element; 0 when it points to something else
        bool numbers = false;       // each element is one value
    };
    std::optional<Elements> elements(const ParsedNode& node);

    // Child `i`, null when there is none. An element of an array is made alone, a new
    // one each time, and not kept in the node; a struct's field goes through expand().
    ParsedNodePtr childAt(ParsedNode& node, size_t i);

    // Its children are the elements of an array (not the fields of a struct).
    static bool isArray(const ParsedNode& node);

private:
    const std::vector<uint8_t>* m_buffer = nullptr;
    size_t m_cursor = 0;
    bool m_littleEndian = true;

    // Flat namespace of the last-seen scalar values, keyed by field name.
    // Used to resolve dynamic "count" references like "count": "numEntries".
    std::unordered_map<std::string, int64_t> m_values;

    bool read(const std::vector<uint8_t>& data, const nlohmann::json& templateJson, ParsedNodePtr& outRoot,
              std::string& error, bool lazy);
    ParsedNodePtr parseFieldList(const nlohmann::json& fields, const std::string& groupName);
    ParsedNodePtr parseField(const nlohmann::json& field);
    int64_t resolveCount(const nlohmann::json& field);
    bool hasBytes(size_t n) const;

    template <typename T>
    T readRaw();

    // --- GW2 packfile mode ---
    const nlohmann::json* m_types = nullptr;  // -> templateJson["types"]
    int m_ptrBytes = 8;                       // 4 (32-bit) or 8 (64-bit)
    std::unordered_map<const nlohmann::json*, size_t> m_typeSize;  // a type's fixed size, by its definition
    std::unordered_map<const nlohmann::json*, size_t> m_leaves;    // plainLeaves(), by an element's definition

    ParsedNodePtr parseGw2Packfile(const nlohmann::json& tpl, std::string& error);
    std::string   gwScalar(const std::string& kind);   // reads + advances m_cursor
    ParsedNodePtr gwString(const std::string& kind, const std::string& nodeName);

    // One node, without its children (see the comment in BinaryParser.cpp).
    void levelStruct(ParsedNode& node, const std::string& key, size_t& c, int depth);
    ParsedNodePtr levelField(const nlohmann::json& f, size_t& c, int depth);
    ParsedNodePtr levelElement(const nlohmann::json& elem, const std::string& nodeName, size_t& c, int depth);
    void expandAll(ParsedNode& node, size_t& budget);

    const nlohmann::json* findType(const std::string& key) const;
    size_t typeSize(const nlohmann::json& def);
    size_t fieldSize(const nlohmann::json& f);
    size_t elemSize(const nlohmann::json& el);
    size_t endOfStruct(const std::string& key, size_t c, int depth);
    size_t endOfField(const nlohmann::json& f, size_t c, int depth);
    size_t endOfElem(const nlohmann::json& el, size_t c, int depth);
    size_t elementsAt(const nlohmann::json& el, size_t start, int64_t count);
    size_t plainLeaves(const nlohmann::json& el, int depth);  // values in one element, 0 with a pointer in it
    static int64_t arrayCount(const nlohmann::json& f);
    static const nlohmann::json& elementOf(const nlohmann::json& f, const char* key);

    bool inBounds(size_t pos, size_t n) const;
    uint64_t readUIntAt(size_t pos, int bytes) const;  // little-endian
    template <typename T> T readAt(size_t pos) const;  // no cursor move
};

// A file opened level by level (BinaryParser::open) together with the bytes and
// the template its unbuilt children are read from. The Structure tab holds one
// for the entry on screen and calls expand() as rows are opened.
class ParsedFile {
public:
    // nullptr, with why in `error`, when the bytes cannot be read with the template.
    static std::shared_ptr<ParsedFile> open(std::shared_ptr<const std::vector<uint8_t>> bytes,
                                            std::shared_ptr<const nlohmann::json> tpl, std::string& error);

    const ParsedNodePtr& root() const { return m_root; }
    size_t expand(ParsedNode& node, size_t limit = SIZE_MAX) { return m_parser.expand(node, limit); }
    std::optional<BinaryParser::Elements> elements(const ParsedNode& node) { return m_parser.elements(node); }
    ParsedNodePtr childAt(ParsedNode& node, size_t i) { return m_parser.childAt(node, i); }
    const std::vector<uint8_t>& bytes() const { return *m_bytes; }

private:
    ParsedFile() = default;
    std::shared_ptr<const std::vector<uint8_t>> m_bytes;
    std::shared_ptr<const nlohmann::json> m_template;
    BinaryParser m_parser;
    ParsedNodePtr m_root;
};
