#pragma once
#include <string>
#include <vector>
#include <memory>
#include <cstdint>

// Children of a node that BinaryParser has not built yet (its level-by-level
// mode, BinaryParser::open). Only BinaryParser reads or writes the fields.
struct ParsedPending {
    enum class Kind : uint8_t { Fields, Elements, PointerElements, One, OneStruct };
    Kind kind = Kind::Fields;
    uint16_t depth = 0;        // struct nesting the children are read at
    const void* def = nullptr; // the template's JSON for the children (lives as long as the template)
    size_t at = 0;             // where the next child is read (PointerElements: the pointer table)
    size_t count = 0;          // children in all, built or not
    size_t next = 0;           // PointerElements: the next table entry to look at
    size_t table = 0;          // PointerElements: entries in the table
};

// A single node in the parsed binary tree. Leaf nodes have a value and no
// children; group/struct nodes have children and represent a nested scope.
struct ParsedNode {
    std::string name;
    std::string typeName;
    size_t offset = 0;      // byte offset in the source buffer
    size_t size = 0;        // size in bytes covered by this node (incl. children)
    std::string valueString; // human-readable value (leaves only)
    // The children built so far: all of them after BinaryParser::parse, the
    // first few (or none) after BinaryParser::open until expand() is asked.
    std::vector<std::shared_ptr<ParsedNode>> children;
    std::unique_ptr<ParsedPending> pending; // set while some children are not built

    // How many children the node has, built or not.
    size_t childCount() const { return pending ? pending->count : children.size(); }
    bool isLeaf() const { return childCount() == 0; }
};

using ParsedNodePtr = std::shared_ptr<ParsedNode>;
