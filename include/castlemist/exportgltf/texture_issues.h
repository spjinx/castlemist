#pragma once

#include "castlemist/extract/model_types.h"

#include <compare>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "nlohmann/json_fwd.hpp"

namespace castlemist::exportgltf {

struct TextureIssue {
    uint32_t modelFileId = 0;
    std::optional<uint32_t> materialIndex;
    std::string material;
    uint32_t fileId = 0;
    std::string role;
    extract::MissingTextureReason reason = extract::MissingTextureReason::NoSource;
    auto operator<=>(const TextureIssue&) const = default;
};

void sort_texture_issues(std::vector<TextureIssue>& issues);
void add_texture_issues(nlohmann::json& doc, const std::vector<TextureIssue>& issues);
void add_texture_issues(nlohmann::ordered_json& doc, const std::vector<TextureIssue>& issues);
std::string texture_issue_summary(const std::vector<TextureIssue>& issues);
std::string texture_issue_list(const std::vector<TextureIssue>& issues, size_t limit);
bool write_texture_issue_log(const std::filesystem::path& path, const std::vector<TextureIssue>& issues);

}  // namespace castlemist::exportgltf
