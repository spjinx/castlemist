/// @file
/// @brief Temporary rows for the category tree. The same few type, container,
/// magic and fact strings recur across hundreds of thousands of entries.

#pragma once

#include "castlemist/db/entry_kind.h"

#include <string_view>
#include <unordered_set>

namespace castlemist::db {

class CatalogTable {
public:
    /// A string of the table's: one pointer, so a row stays small.
    class Text {
    public:
        Text() = default;
        explicit Text(const std::string& s) : s_(&s) {}
        std::string_view view() const { return s_ ? std::string_view(*s_) : std::string_view(); }
        bool empty() const { return view().empty(); }
        size_t find(char c) const { return view().find(c); }
        friend bool operator==(const Text& a, std::string_view b) { return a.view() == b; }

    private:
        const std::string* s_ = nullptr;
    };
    struct Row {
        uint32_t base_id = 0, width = 0, height = 0, rig_file_id = 0;
        uint64_t size = 0;
        Text type, container, magic, fact;
        bool geom = false, glyphs = false;

        CatalogInput input() const {
            return {base_id, std::string(type.view()), std::string(container.view()), std::string(magic.view()), geom,
                    size, std::string(fact.view()), width, height, glyphs, rig_file_id};
        }
    };

    CatalogTable() = default;
    CatalogTable(const CatalogTable&) = delete;
    CatalogTable& operator=(const CatalogTable&) = delete;

    /// Same stages and failure result as load_catalog_inputs(). Rows borrow their
    /// strings from this table, up to the next read.
    const char* read(const std::function<void(const char*, float)>& step = {});
    std::vector<Row> rows;

private:
    std::unordered_set<std::string> strings_;
};

std::vector<Kind> classify_rows(std::vector<CatalogTable::Row>& rows, int clue_revision);

} // namespace castlemist::db
