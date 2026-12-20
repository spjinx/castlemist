#include "castlemist/exportgltf/texture_issues.h"

#include "castlemist/core/write_atomic.h"

#include <algorithm>
#include <array>

#include "nlohmann/json.hpp"

namespace castlemist::exportgltf {
namespace {

struct ReasonText { const char* key; const char* label; };
constexpr std::array<ReasonText, 4> reasonText{{
    {"no_source", "no texture in the file"},
    {"not_in_dat", "not in your Gw2.dat"},
    {"decode_failed", "could not be read"},
    {"write_failed", "could not be saved"},
}};

}  // namespace

void sort_texture_issues(std::vector<TextureIssue>& issues) {
    std::sort(issues.begin(), issues.end());
    issues.erase(std::unique(issues.begin(), issues.end()), issues.end());
}

std::string texture_issue_summary(const std::vector<TextureIssue>& issues) {
    if (issues.empty()) return {};
    std::array<size_t, reasonText.size()> counts{};
    for (const TextureIssue& issue : issues) ++counts[static_cast<size_t>(issue.reason)];
    std::string text = std::to_string(issues.size()) +
                       (issues.size() == 1 ? " texture missing (" : " textures missing (");
    bool first = true;
    for (size_t i = 0; i < counts.size(); ++i) {
        if (!counts[i]) continue;
        if (!first) text += ", ";
        first = false;
        text += std::to_string(counts[i]) + " " + reasonText[i].label;
    }
    return text + ").";
}

std::string texture_issue_list(const std::vector<TextureIssue>& issues, size_t limit) {
    std::string text;
    for (size_t i = 0; i < std::min(issues.size(), limit); ++i) {
        const TextureIssue& issue = issues[i];
        text += "\n";
        if (issue.modelFileId) text += "Model " + std::to_string(issue.modelFileId) + ", ";
        if (!issue.material.empty()) text += issue.material + ", ";
        text += issue.role;
        if (issue.fileId) text += " (" + std::to_string(issue.fileId) + ")";
        text += " - ";
        text += reasonText[static_cast<size_t>(issue.reason)].label;
    }
    if (issues.size() > limit) text += "\n" + std::to_string(issues.size() - limit) + " more.";
    return text;
}

namespace {

template<class Json>
void add_issues(Json& doc, const std::vector<TextureIssue>& issues) {
    if (issues.empty()) return;
    doc["missingTextureCount"] = issues.size();
    doc["missingTextureSummary"] = texture_issue_summary(issues);
    Json details = Json::array();
    for (const TextureIssue& issue : issues) {
        details.push_back({
            {"modelFileId", issue.modelFileId ? Json(issue.modelFileId) : Json()},
            {"materialIndex", issue.materialIndex ? Json(*issue.materialIndex) : Json()},
            {"material", issue.material.empty() ? Json() : Json(issue.material)},
            {"role", issue.role},
            {"fileId", issue.fileId ? Json(issue.fileId) : Json()},
            {"reason", reasonText[static_cast<size_t>(issue.reason)].key},
        });
    }
    doc["missingTextures"] = std::move(details);
}

}  // namespace

void add_texture_issues(nlohmann::json& doc, const std::vector<TextureIssue>& issues) {
    add_issues(doc, issues);
}

void add_texture_issues(nlohmann::ordered_json& doc, const std::vector<TextureIssue>& issues) {
    add_issues(doc, issues);
}

bool write_texture_issue_log(const std::filesystem::path& path, const std::vector<TextureIssue>& issues) {
    if (issues.empty()) return true;
    std::string error;
    return core::write_atomic(path, texture_issue_summary(issues) +
                                   texture_issue_list(issues, issues.size()) + "\n", error);
}

}  // namespace castlemist::exportgltf
