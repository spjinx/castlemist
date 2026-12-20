// The VRChat avatar export with its GW2 locomotion (castlemist/ripper/vrchat_avatar.h).

#include "castlemist/ripper/vrchat_avatar.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>

#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/animator.h"

namespace castlemist::ripper {

AvatarExportReport export_vrchat_avatar(const character::CharacterManifest& manifest, const std::string& dat_path,
                                        const std::string& out_dir, AssemblyOptions options,
                                        const VrchatOptions& vrc, const std::string& stances,
                                        const std::vector<std::string>& extra_clips) {
    AvatarExportReport r;
    nlohmann::json plan;
    try {
        std::string st = stances;
        st.erase(std::remove(st.begin(), st.end(), ','), st.end());
        if (st.empty()) {
            r.animator_error = "not asked";
        } else {
            Gw2Dat dat;
            load_dat_file(dat, dat_path);
            CharacterAnimator an = plan_character_animator(dat, manifest.race + manifest.gender, st, true, extra_clips);
            if (!an.ok) {
                r.animator_error = an.error.empty() ? std::string("no animator for this race") : an.error;
            } else {
                options.animations = true;
                options.clip_select = an.clipSelect;
                r.animator_clips = an.clipSelect.size();
                plan = std::move(an.json);
            }
        }
    } catch (const std::exception& e) {
        r.animator_error = std::string("the animator could not be planned: ") + e.what();
    }
    try {
        r.vrchat = export_vrchat(manifest, dat_path, out_dir, options, vrc);
    } catch (const std::exception& e) {
        r.vrchat.ok = false;
        r.vrchat.error = std::string("VRChat export failed: ") + e.what();
    }
    if (!r.vrchat.ok || plan.is_null()) return r;
    const std::string& glb = r.vrchat.glb;
    const std::string path =
        (glb.size() > 4 ? glb.substr(0, glb.size() - std::string(".glb").size()) : glb) + ".animator.json";
    std::ofstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    if (!(f << plan.dump(1))) {
        r.animator_error = "cannot write " + path;
        return r;
    }
    r.animator = path;
    if (plan.contains("stances") && plan["stances"].is_array())
        for (const nlohmann::json& s : plan["stances"])
            r.animator_stances.push_back({{"stance", s.value("stance", nlohmann::json())},
                                          {"states", s.contains("states") ? s["states"].size() : 0},
                                          {"clips", s.contains("clips") ? s["clips"].size() : 0},
                                          {"missing", s.value("missing", nlohmann::json())},
                                          {"extras", s.value("extras", nlohmann::json())}});
    return r;
}

} // namespace castlemist::ripper
