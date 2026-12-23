/// @file
/// @brief The Character Ripper preview's view controls (castlemist/ui/preview_controls.h).

#include "castlemist/ui/preview_controls.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace castlemist::ui::preview {

const char* armor_label(int index) {
    static const char* const kLabels[kArmorSlots.size()] = {"Head", "Shoulders", "Chest", "Hands",
                                                           "Legs", "Feet",      "Back"};
    return index >= 0 && static_cast<size_t>(index) < kArmorSlots.size() ? kLabels[index] : "";
}

bool ArmorToggles::shown(int index) const {
    if (index < 0 || static_cast<size_t>(index) >= kArmorSlots.size()) return false;
    return !off_.count(kArmorSlots[static_cast<size_t>(index)]);
}

void ArmorToggles::set_shown(int index, bool on) {
    if (index < 0 || static_cast<size_t>(index) >= kArmorSlots.size()) return;
    const std::string slot = kArmorSlots[static_cast<size_t>(index)];
    if (on) off_.erase(slot);
    else off_.insert(slot);
}

void ArmorToggles::set_all(bool on) {
    off_.clear();
    if (!on)
        for (const char* s : kArmorSlots) off_.insert(s);
}

character::CharacterManifest without_hidden(const character::CharacterManifest& manifest,
                                            const ArmorToggles& toggles) {
    character::CharacterManifest out = manifest;
    if (toggles.all_shown()) return out;
    const std::set<std::string>& off = toggles.off();
    std::erase_if(out.pieces, [&](const character::ManifestPiece& p) {
        return off.count(p.slot) || (p.slot == "HelmAquatic" && off.count("Helm"));
    });
    return out;
}

namespace {

float clamped(float v, float lo, float hi, float fallback) {
    if (std::isnan(v)) return fallback;
    return std::clamp(v, lo, hi);
}

} // namespace

void Light::clamp() {
    const Light d;
    turn = clamped(turn, -180.0f, 180.0f, d.turn);
    height = clamped(height, 0.0f, 1.0f, d.height);
    brightness = clamped(brightness, 0.0f, 4.0f, d.brightness);
    ambient = clamped(ambient, 0.0f, 3.0f, d.ambient);
}

bool Light::is_default() const { return *this == Light{}; }

void set_turn(Light& light, float degrees) {
    light.turn = degrees;
    light.follow = true;
    light.clamp();
}

void set_height(Light& light, float height) {
    light.height = height;
    light.follow = true;
    light.clamp();
}

int frame_count(float duration, float fps) {
    if (!(duration > 0.0f) || !(fps > 0.0f)) return 1;
    return std::max(1, static_cast<int>(std::floor(duration * fps + 1e-3f)) + 1);
}

float frame_time(int frame, float duration, float fps) {
    if (!(fps > 0.0f) || !(duration > 0.0f)) return 0.0f;
    const int last = frame_count(duration, fps) - 1;
    return std::min(duration, static_cast<float>(std::clamp(frame, 0, last)) / fps);
}

int frame_at(float time, float duration, float fps) {
    if (!(fps > 0.0f) || !(duration > 0.0f) || std::isnan(time)) return 0;
    const int last = frame_count(duration, fps) - 1;
    return std::clamp(static_cast<int>(std::lround(time * fps)), 0, last);
}

Pose bind_pose() { return Pose{}; }

Pose play(int clip) {
    if (clip < 0) return bind_pose();
    return Pose{Pose::Kind::Playing, clip, 0.0f};
}

int idle_clip(const std::vector<std::string>& names) {
    for (const char* want : {"ugmidle", "idle"}) {
        int best = -1;
        for (size_t i = 0; i < names.size(); ++i) {
            std::string n = names[i];
            std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (n.find(want) == std::string::npos) continue;
            if (best < 0 || n.size() < names[static_cast<size_t>(best)].size()) best = static_cast<int>(i);
        }
        if (best >= 0) return best;
    }
    return -1;
}

Pose pause(const Pose& pose, float now) {
    if (pose.kind == Pose::Kind::Bind || pose.clip < 0) return bind_pose();
    return Pose{Pose::Kind::Paused, pose.clip, std::isnan(now) || now < 0 ? 0.0f : now};
}

Pose pause_on_frame(const Pose& pose, int frame, float duration, float fps) {
    if (pose.clip < 0) return bind_pose();
    return Pose{Pose::Kind::Paused, pose.clip, frame_time(frame, duration, fps)};
}

} // namespace castlemist::ui::preview
