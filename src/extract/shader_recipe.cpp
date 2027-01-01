/// @file
/// @brief build_shader_recipe: GW2 material facts from the material's own compiled
///        shaders (see shader_recipe.h and docs/research/gw2-shader-facts.md).

#include "castlemist/extract/shader_recipe.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/amat_texture_role.h"

#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/native/dxbc_slice.hpp"
#include "castlemist/native/gw2model_types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>

namespace castlemist::extract {

namespace {

using castlemist::dxbc::NodeKind;

// ---- names -------------------------------------------------------------------

enum class UK { Material, Lighting, Fog, Fade, Stipple, Engine };

UK uniform_kind(const std::string& n) {
    static const std::set<std::string> kLighting = {
        "shRed", "shGreen", "shBlue", "shSun", "shSunColor", "shSunData", "SunColor", "SunDirection",
        "AmbientColor", "BacklightColor", "BacklightDirection", "BacklightShadowInfluence", "LightCount",
        "LightPointAndSpotData", "WorldToShadowA", "WorldToShadowB", "WorldToShadowC", "WorldToShadowD",
        "WorldToBacklightShadowA", "WorldToBacklightShadowB", "LightBuffer"};
    static const std::set<std::string> kFade = {"fxclr", "AlphaRef", "fadedif"};
    static const std::set<std::string> kEngine = {
        "CameraPosition", "ViewProjection", "World", "WorldView", "WorldViewProjection", "StencilId", "ScreenDims",
        "TexelOffset", "Time", "View", "DepthPeelPush", "SubmodelId", "grbones",
        "TexTransform0A", "TexTransform0B", "TexTransform1A", "TexTransform1B", "TexTransform2A", "TexTransform2B",
        "TexTransform3A", "TexTransform3B", "TexTransform4A", "TexTransform4B", "TexTransform5A", "TexTransform5B",
        "TexTransform6A", "TexTransform6B", "TexTransform7A", "TexTransform7B"};
    if (kLighting.count(n) || castlemist::model::isShLightingUniform(n)) return UK::Lighting;
    if (n.rfind("Fog", 0) == 0) return UK::Fog;
    if (kFade.count(n)) return UK::Fade;
    if (n == "StippleDensity") return UK::Stipple;
    if (kEngine.count(n)) return UK::Engine;
    return UK::Material;
}
const char* uk_name(UK k) {
    switch (k) {
    case UK::Material: return "material";
    case UK::Lighting: return "lighting";
    case UK::Fog: return "fog";
    case UK::Fade: return "fade";
    case UK::Stipple: return "stipple";
    case UK::Engine: return "engine";
    }
    return "?";
}

// engine-global texture roles (AMAT sampler textureIndex >= 33; game_shader.cpp)
std::string global_role_name(uint32_t ti) { return castlemist::model::amatGlobalRoleName(ti); }

std::string dim_name(uint32_t d) {
    switch (d) {
    case 1: return "buffer";
    case 2: return "1d";
    case 3: return "2d";
    case 4: return "2dms";
    case 5: return "3d";
    case 6: return "cube";
    case 7: return "1darray";
    case 8: return "2darray";
    case 9: return "2dmsarray";
    case 10: return "cubearray";
    default: return "unknown";
    }
}

std::string hex64(uint64_t h) {
    char b[17];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
    return b;
}

// leaf classes
enum : uint32_t {
    LC_LIGHT = 1u << 0, LC_FOG = 1u << 1, LC_MATTEX = 1u << 2, LC_MATUNI = 1u << 3, LC_VCOLOR = 1u << 4,
    LC_NEUTRAL = 1u << 5, LC_UNKNOWN = 1u << 6, LC_STIPPLE = 1u << 7, LC_FADE = 1u << 8, LC_CONST = 1u << 9,
    LC_UV = 1u << 10, LC_POS = 1u << 11, LC_ENVTEX = 1u << 12
};

void add_unique(std::vector<std::string>& v, const std::string& s) {
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}
template <class T> void add_unique_t(std::vector<T>& v, const T& s) {
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}

struct Binding { int textureIndex = -1; };

/// One decoded + sliced shader stage.
struct Stage {
    const std::vector<uint8_t>* raw = nullptr;
    dxbc::BgfxBlob blob;
    dxbc::Program prog;
    std::unique_ptr<dxbc::Slice> slice;
    std::map<uint32_t, Binding> binds;  // slot -> AMAT binding

    bool ok() const { return prog.ok && prog.complete && slice; }

    const dxbc::BgfxUniform* uniform_at(uint32_t byteOff) const {
        for (const auto& u : blob.uniforms)
            if (u.type != 0 && int(byteOff) >= u.reg && int(byteOff) < u.reg + u.count * 16) return &u;
        return nullptr;
    }
};

bool load_stage(Stage& s, const castlemist::model::AmatShader& sh) {
    s.raw = &sh.dxbc;
    s.prog = dxbc::decodeBgfx(sh.dxbc.data(), sh.dxbc.size(), &s.blob);
    for (const auto& b : sh.samplers) s.binds[b.textureSlot].textureIndex = int(b.textureIndex);
    if (!s.prog.ok) return false;
    s.slice = std::make_unique<dxbc::Slice>(s.prog);
    return true;
}

/// VS output provenance: what each VS output component is made of.
struct Prov {
    uint32_t cls = 0;
    std::set<int> uv;
    std::set<std::string> texTransform;
};

struct VsInfo {
    bool ok = false;
    std::map<uint32_t, Prov> out;  // reg*4+comp
    std::map<std::string, uint32_t> outRegBySem;  // "TEXCOORD3" -> reg
    bool readsColor = false;
    std::string colorChannels;
    bool skinned = false;
};

VsInfo analyse_vs(const Stage& vs) {
    VsInfo v;
    if (!vs.ok()) return v;
    v.ok = true;
    const dxbc::Program& p = vs.prog;
    for (const auto& e : p.osgn) v.outRegBySem[e.semantic + std::to_string(e.semanticIndex)] = e.reg;
    for (const auto& e : p.isgn)
        if (e.semantic == "COLOR" && e.rwMask) {
            v.readsColor = true;
            v.colorChannels = dxbc::componentMaskString(e.rwMask);
        }
    for (const auto& u : vs.blob.uniforms) if (u.name == "grbones") v.skinned = true;
    const dxbc::Slice& sl = *vs.slice;
    for (const auto& kv : sl.outputs) {
        Prov pr;
        for (int lf : sl.leaves(kv.second, true)) {
            const dxbc::Node& n = sl.nodes[size_t(lf)];
            switch (n.kind) {
            case NodeKind::Lit: pr.cls |= LC_CONST; break;
            case NodeKind::In: {
                const dxbc::SigElement* e = p.inputSig(n.a, int(n.b));
                if (!e) { pr.cls |= LC_UNKNOWN; break; }
                if (e->semantic == "COLOR") pr.cls |= LC_VCOLOR;
                else if (e->semantic == "TEXCOORD") { pr.cls |= LC_UV; pr.uv.insert(int(e->semanticIndex)); }
                else pr.cls |= LC_POS | LC_NEUTRAL;  // POSITION / NORMAL / TANGENT / BLEND* / SV_*
                break;
            }
            case NodeKind::CB: {
                const dxbc::BgfxUniform* u = vs.uniform_at(n.b);
                if (!u) { pr.cls |= LC_UNKNOWN; break; }
                switch (uniform_kind(u->name)) {
                case UK::Lighting: pr.cls |= LC_LIGHT; break;
                case UK::Fog: pr.cls |= LC_FOG; break;
                case UK::Material: pr.cls |= LC_MATUNI; break;
                case UK::Fade: pr.cls |= LC_FADE; break;
                case UK::Stipple: pr.cls |= LC_STIPPLE; break;
                case UK::Engine:
                    if (u->name.rfind("TexTransform", 0) == 0) pr.texTransform.insert(u->name.substr(0, 13));
                    pr.cls |= LC_NEUTRAL;
                    break;
                }
                break;
            }
            case NodeKind::Icb: pr.cls |= LC_CONST; break;
            case NodeKind::Tex: pr.cls |= LC_MATTEX; break;
            default: pr.cls |= LC_UNKNOWN; break;
            }
        }
        v.out[kv.first] = std::move(pr);
    }
    return v;
}

/// PS-side leaf classification.
struct PsAnalysis {
    const Stage& ps;
    const VsInfo& vs;
    const std::vector<std::string>& roles;

    PsAnalysis(const Stage& p, const VsInfo& v, const std::vector<std::string>& r) : ps(p), vs(v), roles(r) {}

    int texture_index(uint32_t slot) const {
        auto it = ps.binds.find(slot);
        return it == ps.binds.end() ? -1 : it->second.textureIndex;
    }
    std::string global_of(uint32_t slot) const {
        const int ti = texture_index(slot);
        if (ti >= int(castlemist::model::kAmatGlobalRoleBase)) return global_role_name(uint32_t(ti));
        return std::string();
    }
    std::string role_of(uint32_t slot) const {
        const int ti = texture_index(slot);
        if (ti >= 0 && ti < 33 && size_t(ti) < roles.size()) return roles[size_t(ti)];
        return std::string();
    }
    bool material_tex(uint32_t slot) const {
        const int ti = texture_index(slot);
        if (ti >= 0) return ti < 33;
        return slot < 12;  // unbound: the legacy rule (t0..t11 are material textures)
    }

    /// Provenance of a PS input component through the VS.
    const Prov* prov(uint32_t reg, uint32_t comp) const {
        if (!vs.ok) return nullptr;
        const dxbc::SigElement* e = ps.prog.inputSig(reg, int(comp));
        if (!e) return nullptr;
        auto it = vs.outRegBySem.find(e->semantic + std::to_string(e->semanticIndex));
        if (it == vs.outRegBySem.end()) return nullptr;
        auto pi = vs.out.find(it->second * 4 + comp);
        return pi == vs.out.end() ? nullptr : &pi->second;
    }

    uint32_t classify(int leafId) const {
        const dxbc::Node& n = ps.slice->nodes[size_t(leafId)];
        switch (n.kind) {
        case NodeKind::Lit: case NodeKind::Icb: return LC_CONST;
        case NodeKind::Tex: {
            const std::string g = global_of(n.a);
            if (g == "lightBuffer" || g == "shadow") return LC_LIGHT;
            if (g == "envCube") return LC_LIGHT | LC_ENVTEX;
            if (g == "sceneDepth") return LC_STIPPLE;
            if (!g.empty()) return LC_UNKNOWN;
            if (texture_index(n.a) < 0) {  // unbound slot: the engine's fixed slots
                if (n.a == 13) return LC_LIGHT | LC_ENVTEX;
                if (n.a == 14 || n.a == 15) return LC_LIGHT;
                if (n.a == 12) return LC_STIPPLE;
            }
            return material_tex(n.a) ? LC_MATTEX : LC_UNKNOWN;
        }
        case NodeKind::CB: {
            const dxbc::BgfxUniform* u = ps.uniform_at(n.b);
            if (!u) return LC_UNKNOWN;
            switch (uniform_kind(u->name)) {
            case UK::Lighting: return LC_LIGHT;
            case UK::Fog: return LC_FOG;
            case UK::Fade: return LC_FADE;
            case UK::Stipple: return LC_STIPPLE;
            case UK::Engine: return LC_NEUTRAL;
            case UK::Material: return LC_MATUNI;
            }
            return LC_UNKNOWN;
        }
        case NodeKind::In: {
            const dxbc::SigElement* e = ps.prog.inputSig(n.a, int(n.b));
            if (e && e->semantic.rfind("SV_", 0) == 0) return LC_NEUTRAL | LC_POS;
            const Prov* p = prov(n.a, n.b);
            if (!p) return LC_UNKNOWN;
            // A VS-made value: lighting wins, then fog, then vertex colour; a material
            // uniform only counts when the value is not geometry (VS wind / vegetation
            // uniforms bend positions, which then feed fog and view vectors).
            const uint32_t keep = p->cls & (LC_UV | LC_POS);
            if (p->cls & LC_LIGHT) return LC_LIGHT | keep;
            if (p->cls & LC_FOG) return LC_FOG | keep;
            if (p->cls & LC_VCOLOR) return LC_VCOLOR | (p->cls & LC_MATUNI) | keep;
            if (p->cls & LC_UNKNOWN) return LC_UNKNOWN | keep;
            if ((p->cls & LC_MATUNI) && !(p->cls & LC_POS)) return LC_MATUNI | keep;
            return LC_NEUTRAL | keep;
        }
        case NodeKind::Other: return n.a >= 0x100 ? LC_NEUTRAL : LC_UNKNOWN;  // resinfo & co: neutral
        default: return LC_UNKNOWN;
        }
    }
};

std::string term_class(uint32_t cls) {
    if (cls & LC_LIGHT) return "lit";
    if (cls & LC_UNKNOWN) return "unclassified";
    if (cls & (LC_MATTEX | LC_MATUNI | LC_VCOLOR)) return "emission";
    if (cls & LC_FOG) return "fog";
    return "engine";
}

/// Discard analysis of one shader stage.
void analyse_discards(dxbc::Slice& sl, const PsAnalysis& A, const std::string& pass, int psIndex,
                      std::vector<RecipeDiscard>& out) {
    for (const auto& d : sl.discards) {
        RecipeDiscard r;
        r.pass = pass;
        r.psIndex = psIndex;
        r.guarded = !d.guards.empty();
        r.expr = sl.expr(d.cond, 7);
        std::set<std::string> parts;
        int texLeaf = -1;
        for (int lf : sl.leaves(d.cond)) {
            const uint32_t c = A.classify(lf);
            if (c & LC_MATTEX) { parts.insert("texture"); if (texLeaf < 0) texLeaf = lf; }
            if (c & LC_STIPPLE) parts.insert("stipple");
            if (c & LC_FADE) parts.insert("fade");
            if (c & LC_UNKNOWN) parts.insert("unknown");
            if (c & LC_VCOLOR) parts.insert("vertexColor");
            if (sl.nodes[size_t(lf)].kind == NodeKind::In && (c & (LC_UV | LC_POS | LC_NEUTRAL)) && !(c & LC_VCOLOR)) parts.insert("input");
            if (c & LC_MATUNI) parts.insert("uniform");
        }
        r.parts.assign(parts.begin(), parts.end());
        const bool tex = parts.count("texture") != 0, stip = parts.count("stipple") != 0;
        if (tex && stip) r.kind = "mixed";
        else if (tex) r.kind = "texture";
        else if (stip) r.kind = "stipple";
        else if (parts.count("fade")) r.kind = "fade";
        else if (parts.count("unknown")) r.kind = "unknown";
        else if (parts.count("vertexColor") || parts.count("input")) r.kind = "input";
        else r.kind = "unknown";
        if (texLeaf >= 0) {
            const dxbc::Node& t = sl.nodes[size_t(texLeaf)];
            r.slot = int(t.a);
            r.channel = int(t.b);
            r.textureIndex = A.texture_index(t.a);
            r.role = A.role_of(t.a);
        }
        // threshold: the first float comparison with a material texture curve on one side
        std::vector<int> stack{d.cond};
        std::set<int> seen;
        bool negate = !d.testNonZero;
        while (!stack.empty() && !r.hasThreshold && r.thresholdUniform.empty()) {
            const int n = stack.back();
            stack.pop_back();
            if (n < 0 || !seen.insert(n).second) continue;
            const dxbc::Node& x = sl.nodes[size_t(n)];
            if (x.kind != NodeKind::Op) continue;
            if ((x.op == dxbc::kLt || x.op == dxbc::kGe || x.op == dxbc::kEq || x.op == dxbc::kNe) && x.kids.size() == 2) {
                for (int side = 0; side < 2; ++side) {
                    const int v = x.kids[size_t(side)], k = x.kids[size_t(1 - side)];
                    const auto& cv = sl.curve(v);
                    if (!cv) continue;
                    const dxbc::Node& lf = sl.nodes[size_t(cv->leaf)];
                    if (lf.kind != NodeKind::Tex || !(A.classify(cv->leaf) & LC_MATTEX)) continue;
                    r.curve = dxbc::Slice::curveString(*cv);
                    r.slot = int(lf.a);
                    r.channel = int(lf.b);
                    r.textureIndex = A.texture_index(lf.a);
                    r.role = A.role_of(lf.a);
                    double slope = 1;
                    for (const auto& s : cv->stages) slope *= s.m;
                    // comparison as "v OP k" with v the texture side
                    std::string opn = x.op == dxbc::kLt ? (side == 0 ? "<" : ">") : x.op == dxbc::kGe ? (side == 0 ? ">=" : "<=")
                                      : x.op == dxbc::kEq ? "==" : "!=";
                    if (negate) {
                        if (opn == "<") opn = ">="; else if (opn == ">=") opn = "<"; else if (opn == ">") opn = "<=";
                        else if (opn == "<=") opn = ">"; else if (opn == "==") opn = "!="; else opn = "==";
                    }
                    if (slope < 0) {
                        if (opn == "<") opn = ">"; else if (opn == ">") opn = "<"; else if (opn == "<=") opn = ">=";
                        else if (opn == ">=") opn = "<=";
                    }
                    const char ch = "rgba"[lf.b & 3];
                    if (auto kc = sl.constant(k)) {
                        double t = *kc;
                        bool ok = true;
                        for (auto it = cv->stages.rbegin(); it != cv->stages.rend(); ++it) {
                            if (std::fabs(it->m) < 1e-12) { ok = false; break; }
                            t = (t - it->b) / it->m;
                        }
                        if (ok) {
                            r.hasThreshold = true;
                            r.threshold = t;
                            char b[48];
                            std::snprintf(b, sizeof b, "%c%s%.4g", ch, opn.c_str(), t);
                            r.compare = b;
                        }
                    } else if (sl.isLeaf(k) && sl.nodes[size_t(k)].kind == NodeKind::CB) {
                        const dxbc::BgfxUniform* u = A.ps.uniform_at(sl.nodes[size_t(k)].b);
                        r.thresholdUniform = u ? u->name : "cb";
                        r.compare = std::string(1, ch) + "'" + opn + r.thresholdUniform;
                    }
                    break;
                }
                continue;
            }
            if (x.op == dxbc::kAnd || x.op == dxbc::kOr || x.op == dxbc::kMov) for (int k : x.kids) stack.push_back(k);
        }
        out.push_back(std::move(r));
    }
}

std::string alpha_output(dxbc::Slice& sl, uint32_t reg, const Stage& st, std::string* constantUniform) {
    const int a = sl.output(reg, 3);
    if (a < 0) return "none";
    bool constant = true;
    for (int lf : sl.leaves(a)) {
        const auto k = sl.nodes[size_t(lf)].kind;
        if (k == NodeKind::CB) {
            if (constantUniform && constantUniform->empty()) {
                const dxbc::BgfxUniform* u = st.uniform_at(sl.nodes[size_t(lf)].b);
                *constantUniform = u ? u->name : "cb";
            }
        } else if (k != NodeKind::Lit) {
            constant = false;
        }
    }
    if (constant) return "constant";
    if (constantUniform) constantUniform->clear();
    bool premul = true;
    for (int c = 0; c < 3; ++c) {
        const int n = sl.output(reg, c);
        if (n < 0 || !sl.isFactor(n, a)) { premul = false; break; }
    }
    return premul ? "premultiplied" : "opacity";
}

uint32_t target_reg(const dxbc::Program& p) {
    for (const auto& e : p.osgn)
        if ((e.semantic == "SV_TARGET" || e.semantic == "SV_Target") && e.semanticIndex == 0) return e.reg;
    return 0;
}

/// RecipeAlpha::wholeColour.
float whole_colour(const dxbc::Slice& sl, uint32_t target) {
    // The picture is the one whose green reaches the green: the scene's depth is read as a red.
    int picture = -1;
    for (const int l : sl.leaves(sl.output(target, 1)))
        if (const dxbc::Node& x = sl.nodes[size_t(l)]; x.kind == NodeKind::Tex && x.b == 1) {
            if (picture >= 0 && picture != int(x.a)) return 0;
            picture = int(x.a);
        }
    if (picture < 0) return 0;
    const auto beside = [&](int n) {   // a soft edge, the fog: a factor of its own, however it is made
        if (sl.isLeaf(n)) return false;
        const std::vector<int> under = sl.leaves(n);
        return std::none_of(under.begin(), under.end(), [&](int l) {
            const dxbc::Node& x = sl.nodes[size_t(l)];
            return x.kind == NodeKind::Tex && int(x.a) == picture;
        }) && std::any_of(under.begin(), under.end(), [&](int l) { return sl.nodes[size_t(l)].kind != NodeKind::In || sl.nodes[size_t(l)].b == 3; });
    };
    size_t times = 0;
    for (int c = 0; c < 3; ++c) {
        const int out = sl.output(target, c);
        if (out < 0) return 0;
        const std::vector<dxbc::Term> terms = sl.expand(out, 16, beside);
        if (terms.empty() || terms.size() > 2 || (c && terms.size() != times)) return 0;
        times = terms.size();
        std::vector<int> first;
        for (const dxbc::Term& t : terms) {
            std::vector<int> factors = t.factors;
            std::sort(factors.begin(), factors.end());
            if (&t == &terms.front()) first = factors;
            if (t.capped || t.sign < 0 || factors != first) return 0;
        }
        int texel = 0, colour = 0, opacity = 0;
        for (const int f : first) {
            const dxbc::Node& n = sl.nodes[size_t(f)];
            if (n.kind == NodeKind::Tex && int(n.a) == picture && n.b < 3) ++texel;
            else if (n.kind == NodeKind::In && n.b < 3) ++colour;
            else if (n.kind == NodeKind::In) ++opacity;
            else
                for (const int l : sl.leaves(f)) {   // a soft edge and the like; a texture's alpha is not
                    const dxbc::Node& x = sl.nodes[size_t(l)];
                    if (x.kind == NodeKind::Tex && x.b == 3) return 0;
                }
        }
        if (texel != 1 || colour != 1 || opacity != 1) return 0;
    }
    return float(times);
}

/// RecipeAlpha::redIsOpacity.
bool red_is_opacity(const dxbc::Slice& sl, uint32_t target) {
    const auto reads = [&](int out, auto&& which) {
        const std::vector<int> under = sl.leaves(out);
        return std::any_of(under.begin(), under.end(), [&](int l) { return sl.nodes[size_t(l)].kind == NodeKind::In && which(sl.nodes[size_t(l)]); });
    };
    const int alpha = sl.output(target, 3);
    std::set<uint32_t> colours;   // the inputs whose red reaches the alpha
    for (const int l : sl.leaves(alpha))
        if (const dxbc::Node& x = sl.nodes[size_t(l)]; x.kind == NodeKind::In && x.b == 0) colours.insert(x.a);
    return std::any_of(colours.begin(), colours.end(), [&](uint32_t reg) {
        const auto of = [reg](uint32_t from, uint32_t to) { return [=](const dxbc::Node& x) { return x.a == reg && x.b >= from && x.b <= to; }; };
        if (!reads(alpha, of(3, 3)) || reads(alpha, of(1, 2))) return false;
        // The colour has none of it, or the opacity in all its three.
        const int with = reads(sl.output(target, 0), of(0, 0)) + reads(sl.output(target, 1), of(0, 0)) + reads(sl.output(target, 2), of(0, 0));
        return with % 3 == 0 && !reads(sl.output(target, 0), of(1, 2)) && !reads(sl.output(target, 1), of(1, 2)) && !reads(sl.output(target, 2), of(1, 2));
    });
}

std::shared_ptr<const ShaderRecipe> build_uncached(const castlemist::model::AmatSet& set, int vsIdx, int psIdx,
                                                   const std::vector<std::string>& roles,
                                                   const std::vector<std::string>& boundConstants,
                                                   uint64_t renderState, uint32_t passFlags, bool blended) {
    auto R = std::make_shared<ShaderRecipe>();
    ShaderRecipe& r = *R;
    r.psIndex = psIdx;
    r.vsIndex = vsIdx;
    const auto& shaders = set.shaders;
    const bool psOk = psIdx >= 0 && size_t(psIdx) < shaders.size();
    const bool vsOk = vsIdx >= 0 && size_t(vsIdx) < shaders.size();
    // effect
    r.effect.tokenMatched = set.tokenMatched;
    r.effect.quality = set.selectedQuality;
    r.effect.renderState = renderState;
    r.effect.passFlags = passFlags;
    r.effect.colourWrite = !(passFlags & 0x4);
    r.effect.rgbWrite = !(passFlags & (0x4 | 0x8));
    r.effect.alphaWrite = !(passFlags & (0x4 | 0x4000));
    r.effect.depthTest = !(passFlags & 0x20);
    r.effect.depthWrite = !(passFlags & 0x40);
    r.effect.decalBias = (passFlags & 0x8000) != 0;
    r.effect.hasBlendedEffect = set.hasTrans;
    r.effect.blendedEffect = blended;
    r.legacyPrepassTextureCutout = set.prepassTextureCutout;
    if (!psOk) {
        r.unhandled.push_back("no pixel shader (psIndex " + std::to_string(psIdx) + ")");
        return R;
    }
    const auto& psh = shaders[size_t(psIdx)];
    r.effect.alphaIsConstant = psh.alphaIsConstant;
    r.legacyTextureDiscard = psh.hasTextureDiscard;
    r.psHash = dxbc::fnv1a64(psh.dxbc);

    Stage ps, vs;
    load_stage(ps, psh);
    for (const auto& u : ps.prog.unhandled) add_unique(r.unhandled, "ps: " + u);
    if (vsOk) {
        r.vsHash = dxbc::fnv1a64(shaders[size_t(vsIdx)].dxbc);
        load_stage(vs, shaders[size_t(vsIdx)]);
        for (const auto& u : vs.prog.unhandled) add_unique(r.unhandled, "vs: " + u);
    }
    if (!ps.ok()) {
        if (r.unhandled.empty()) r.unhandled.push_back("ps: not decodable");
        return R;
    }
    r.decoded = !vsOk || vs.ok();
    const VsInfo vi = analyse_vs(vs);
    PsAnalysis A(ps, vi, roles);
    dxbc::Slice& sl = *ps.slice;
    for (const auto& u : sl.unhandled) add_unique(r.unhandled, "ps: " + u);
    for (const auto& u : sl.approximated) add_unique(r.unhandled, "ps: approximated " + u);
    if (sl.hasLoop) add_unique(r.unhandled, "ps: loop (branches taken as a union)");
    if (sl.hasSwitch) add_unique(r.unhandled, "ps: switch (cases taken as a union)");
    if (sl.relativeCb) add_unique(r.unhandled, "ps: relative cbuffer index");
    if (sl.relativeTemp) add_unique(r.unhandled, "ps: relative register index");
    if (vs.slice) {
        for (const auto& u : vs.slice->unhandled) add_unique(r.unhandled, "vs: " + u);
        if (vs.slice->hasLoop) add_unique(r.unhandled, "vs: loop (branches taken as a union)");
    }

    // twin hash
    {
        auto roleFn = [&](uint32_t slot) -> std::string {
            const int ti = A.texture_index(slot);
            if (ti < 0) return "t" + std::to_string(slot);
            if (ti >= int(castlemist::model::kAmatGlobalRoleBase)) return "g" + std::to_string(ti);
            return "m" + std::to_string(ti);
        };
        r.psNormHash = dxbc::fnv1a64(dxbc::normalizedListing(ps.prog, ps.blob.uniforms, roleFn));
    }

    // ---- uses of every PS leaf ----
    std::map<int, std::set<std::string>> uses;  // leaf -> uses
    for (const auto& d : sl.discards)
        for (int lf : sl.leaves(d.cond)) uses[lf].insert("discard");
    const uint32_t tr = target_reg(ps.prog);
    std::string constU;
    r.alpha.output = alpha_output(sl, tr, ps, &constU);
    r.alpha.constantUniform = constU;
    if (r.alpha.output == "opacity" || r.alpha.output == "premultiplied")
        for (int lf : sl.leaves(sl.output(tr, 3))) uses[lf].insert("opacity");
    if ((renderState >> 12) & 0xffff) {
        r.alpha.wholeColour = whole_colour(sl, tr);
        r.alpha.redIsOpacity = red_is_opacity(sl, tr);
    }
    // o0.rgb addends
    std::set<std::vector<int>> seenTerms;
    struct EmTerm { std::vector<int> factors; };
    std::vector<EmTerm> emTerms;
    // class of every node's leaves (no coords), for keeping single-class subtrees whole
    std::vector<uint32_t> nodeCls(sl.nodes.size(), 0);
    for (size_t i = 0; i < sl.nodes.size(); ++i) {  // kids always precede their users
        const dxbc::Node& n = sl.nodes[i];
        if (n.kind == NodeKind::Op || n.kind == NodeKind::Phi) {
            uint32_t c = 0;
            for (int k : n.kids) c |= nodeCls[size_t(k)];
            nodeCls[i] = c;
        } else {
            nodeCls[i] = A.classify(int(i));
        }
    }
    auto keepWhole = [&](int n) {
        const uint32_t c = nodeCls[size_t(n)];
        return !(c & LC_LIGHT) || !(c & (LC_MATTEX | LC_MATUNI | LC_VCOLOR | LC_UNKNOWN));
    };
    for (int c = 0; c < 3; ++c) {
        const int n = sl.output(tr, c);
        if (n < 0) continue;
        // 4096: at 256 the layered armour shaders (AMAT 2313158) ended as one capped lit term and
        // their glow was lost. The largest sums in the archive come to a few thousand terms.
        for (const dxbc::Term& t : sl.expand(n, 4096, keepWhole)) {
            if (t.capped) r.lighting.expansionCapped = true;
            uint32_t cls = 0;
            std::vector<int> lv;
            for (int f : t.factors) sl.leaves(f, lv);
            for (int lf : lv) cls |= A.classify(lf);
            const std::string tc = term_class(cls);
            for (int lf : lv) uses[lf].insert(tc);
            if (tc == "unclassified" && std::getenv("CM_RECIPE_DEBUG"))
                for (int lf : lv)
                    if (A.classify(lf) & LC_UNKNOWN) std::fprintf(stderr, "[recipe] unknown leaf %s\n", sl.expr(lf).c_str());
            std::vector<int> key = t.factors;
            std::sort(key.begin(), key.end());
            if (!seenTerms.insert(key).second) continue;
            if (tc == "lit") ++r.lighting.litAddends;
            else if (tc == "emission") ++r.lighting.unlitAddends;
            else if (tc == "unclassified") ++r.lighting.unclassifiedAddends;
            else if (tc == "fog") ++r.lighting.fogAddends;
            else ++r.lighting.engineAddends;
            if (tc == "emission" && t.sign > 0) emTerms.push_back({t.factors});
            if (cls & LC_ENVTEX) r.lighting.envReflection = true;
        }
    }
    // coordinates
    for (size_t i = 0; i < sl.nodes.size(); ++i) {
        const dxbc::Node& n = sl.nodes[i];
        if (n.kind != NodeKind::Tex) continue;
        for (size_t ci = 0; ci < n.coords.size(); ++ci)
            for (int lf : sl.leaves(n.coords[ci]))
                uses[lf].insert(ci >= n.coordCount ? "lod" : sl.nodes[size_t(lf)].kind == NodeKind::Tex ? "uvOffset" : "coord");
    }

    // ---- samplers ----
    std::map<std::pair<uint32_t, uint32_t>, std::set<std::string>> texUses, texCurves;
    for (auto& kv : uses) {
        const dxbc::Node& n = sl.nodes[size_t(kv.first)];
        if (n.kind != NodeKind::Tex) continue;
        auto& u = texUses[{n.a, n.b}];
        for (const auto& s : kv.second) if (s != "coord") u.insert(s);
    }
    // curves: maximal affine chains of each texture channel, and lerp-by
    {
        const auto& users = sl.users();
        for (size_t i = 0; i < sl.nodes.size(); ++i) {
            const auto& cv = sl.curve(int(i));
            if (!cv) continue;
            const dxbc::Node& lf = sl.nodes[size_t(cv->leaf)];
            if (lf.kind != NodeKind::Tex) continue;
            bool maximal = true;
            for (int u : users[i]) {
                const auto& pc = sl.curve(u);
                if (pc && pc->leaf == cv->leaf) { maximal = false; break; }
            }
            const std::string cs = dxbc::Slice::curveString(*cv);
            // a bare scale (-a, 2a) says nothing; offsets and saturates are the idioms
            const bool informative = cv->stages.size() > 1 || cv->stages[0].sat || std::fabs(cv->stages[0].b) > 1e-9;
            if (maximal && informative) texCurves[{lf.a, lf.b}].insert(cs);
            // lerp(x, y, curve): mad(curve, add(y, -x), x)
            for (int u : users[i]) {
                const dxbc::Node& m = sl.nodes[size_t(u)];
                if (m.kind != NodeKind::Op || m.op != dxbc::kMad || m.kids.size() != 3) continue;
                const int other = m.kids[0] == int(i) ? m.kids[1] : m.kids[1] == int(i) ? m.kids[0] : -1;
                if (other < 0) continue;
                const dxbc::Node& d = sl.nodes[size_t(other)];
                if (d.kind != NodeKind::Op || d.op != dxbc::kAdd) continue;
                for (int k : d.kids) {
                    const dxbc::Node& ng = sl.nodes[size_t(k)];
                    if (ng.kind == NodeKind::Op && ng.op == dxbc::kPseudoNeg && ng.kids[0] == m.kids[2]) {
                        texCurves[{lf.a, lf.b}].insert(cs == "a" ? "lerp" : "lerp by " + cs);
                        break;
                    }
                }
            }
        }
    }
    std::set<uint32_t> slots;
    for (const auto& rd : ps.prog.resources) slots.insert(rd.reg);
    for (const auto& kv : ps.binds) if (kv.first < 128) slots.insert(kv.first);
    bool uvAllProven = vi.ok;
    for (uint32_t slot : slots) {
        RecipeSampler s;
        s.slot = int(slot);
        s.textureIndex = A.texture_index(slot);
        s.role = A.role_of(slot);
        s.global = A.global_of(slot);
        const dxbc::ResourceDecl* rd = ps.prog.resource(slot);
        s.dim = rd ? dim_name(rd->dim) : "undeclared";
        for (int ch = 0; ch < 4; ++ch) {
            auto iu = texUses.find({slot, uint32_t(ch)});
            if (iu != texUses.end()) s.channels[size_t(ch)].uses.assign(iu->second.begin(), iu->second.end());
            auto ic = texCurves.find({slot, uint32_t(ch)});
            if (ic != texCurves.end()) s.channels[size_t(ch)].curves.assign(ic->second.begin(), ic->second.end());
        }
        // coordinates
        std::set<int> uvs;
        std::set<std::string> tts;
        bool sampled = false;
        for (const auto& n : sl.nodes) {
            if (n.kind != NodeKind::Tex || n.a != slot) continue;
            sampled = true;
            const size_t nc = std::min<size_t>(n.coords.size(), n.coordCount);
            for (size_t ci = 0; ci < nc; ++ci)
                for (int lf : sl.leaves(n.coords[ci])) {
                    const dxbc::Node& x = sl.nodes[size_t(lf)];
                    if (x.kind == NodeKind::Tex) { add_unique_t(s.coordOffsetBy, int(x.a)); continue; }
                    if (x.kind != NodeKind::In) continue;
                    const dxbc::SigElement* e = ps.prog.inputSig(x.a, int(x.b));
                    if (e && e->semantic.rfind("SV_", 0) == 0) { s.coordFromPosition = true; continue; }
                    const Prov* p = A.prov(x.a, x.b);
                    if (!p) { s.coordUnknown = true; continue; }
                    for (int u : p->uv) uvs.insert(u);
                    for (const auto& t : p->texTransform) tts.insert(t);
                    if (p->cls & LC_POS) s.coordFromPosition = true;
                }
        }
        s.uvSets.assign(uvs.begin(), uvs.end());
        s.uvTransforms.assign(tts.begin(), tts.end());
        if (sampled && s.global.empty() && A.material_tex(slot)) {
            if (s.uvSets.size() != 1 || s.coordUnknown) uvAllProven = false;
            for (int u : s.uvSets) add_unique_t(r.inputs.uvSets, u);
        }
        if (s.global == "lightBuffer" || (s.textureIndex < 0 && slot == 14)) r.lighting.lightBuffer = true;
        if (s.global == "shadow") r.lighting.shadow = true;
        r.samplers.push_back(std::move(s));
    }
    std::sort(r.inputs.uvSets.begin(), r.inputs.uvSets.end());

    // ---- uniforms ----
    std::set<std::string> bound;
    for (const auto& b : boundConstants) bound.insert(b);
    struct UAcc { std::set<int> comps; bool relative = false; std::set<std::string> feeds; };
    auto collect = [&](const Stage& st, int stage, std::map<std::string, UAcc>& acc, bool withUses) {
        if (!st.slice) return;
        for (size_t i = 0; i < st.slice->nodes.size(); ++i) {
            const dxbc::Node& n = st.slice->nodes[i];
            if (n.kind != NodeKind::CB) continue;
            const dxbc::BgfxUniform* u = st.uniform_at(n.b);
            const std::string nm = u ? u->name : "cb@" + std::to_string(n.b / 16);
            UAcc& a = acc[nm];
            a.comps.insert(int((n.b - uint32_t(u ? u->reg : 0)) / 4) & 3);
            if (n.relative) a.relative = true;
            if (withUses) {
                auto it = uses.find(int(i));
                if (it != uses.end()) a.feeds.insert(it->second.begin(), it->second.end());
            }
            (void)stage;
        }
    };
    std::map<std::string, UAcc> psU, vsU;
    collect(ps, 1, psU, true);
    collect(vs, 0, vsU, false);
    auto emitU = [&](const std::map<std::string, UAcc>& acc, int stage) {
        for (const auto& kv : acc) {
            RecipeUniform u;
            u.name = kv.first;
            u.stage = stage;
            for (int c : kv.second.comps) u.components.push_back("xyzw"[c]);
            const UK k = uniform_kind(kv.first);
            u.kind = kv.first.rfind("cb@", 0) == 0 ? "unknown" : uk_name(k);
            u.bound = k == UK::Material && bound.count(castlemist::model::canonicalTokenName23(kv.first)) != 0;
            u.relative = kv.second.relative;
            u.feeds.assign(kv.second.feeds.begin(), kv.second.feeds.end());
            if (k == UK::Lighting) {
                if (castlemist::model::isShLightingUniform(kv.first)) r.lighting.shRig = true;
                if (kv.first.rfind("Backlight", 0) == 0) r.lighting.backlight = true;
                if (kv.first == "LightCount" || kv.first == "LightPointAndSpotData") r.lighting.localLights = true;
                if (kv.first.rfind("WorldToShadow", 0) == 0) r.lighting.shadow = true;
            }
            r.uniforms.push_back(std::move(u));
        }
    };
    emitU(psU, 1);
    emitU(vsU, 0);
    r.lighting.loop = sl.hasLoop;
    r.lighting.lit = r.lighting.litAddends > 0;

    // ---- inputs ----
    r.inputs.skinned = vi.skinned;
    if (vi.readsColor) {
        r.inputs.vertexColorChannels = vi.colorChannels;
        std::set<std::string> feeds;
        for (auto& kv : uses) {
            const dxbc::Node& n = sl.nodes[size_t(kv.first)];
            if (n.kind != NodeKind::In) continue;
            const Prov* p = A.prov(n.a, n.b);
            if (p && (p->cls & LC_VCOLOR)) feeds.insert(kv.second.begin(), kv.second.end());
        }
        r.inputs.vertexColor = !feeds.empty();
        r.inputs.vertexColorFeeds.assign(feeds.begin(), feeds.end());
    }

    // ---- alpha ----
    if (set.hasTrans && set.transPsIndex >= 0 && size_t(set.transPsIndex) < shaders.size()) {
        if (set.transPsIndex == psIdx) r.alpha.transOutput = r.alpha.output;
        else {
            Stage tps;
            load_stage(tps, shaders[size_t(set.transPsIndex)]);
            r.alpha.transOutput = tps.ok() ? alpha_output(*tps.slice, target_reg(tps.prog), tps, nullptr) : "unknown";
        }
    }
    {
        const RecipeSampler* diffuse = nullptr;
        for (const auto& s : r.samplers) if (s.role == "diffuse") { diffuse = &s; break; }
        if (diffuse) {
            const RecipeChannelUse& a = diffuse->channels[3];
            r.alpha.curves = a.curves;
            const std::set<std::string> u(a.uses.begin(), a.uses.end());
            const bool shine = std::any_of(a.curves.begin(), a.curves.end(), [](const std::string& c) { return c.find("sat(2a-1)") != std::string::npos; });
            const bool lerp = std::any_of(a.curves.begin(), a.curves.end(), [](const std::string& c) { return c.rfind("lerp", 0) == 0; });
            if (u.empty()) r.alpha.diffuseAlpha = "unused";
            else if (lerp) r.alpha.diffuseAlpha = "mixed";
            else if (u.count("discard") && u.count("lit") && shine) r.alpha.diffuseAlpha = "holesAndShine";
            else if (u.count("discard") && !u.count("opacity") && !u.count("emission")) r.alpha.diffuseAlpha = "holes";
            else if (u.count("opacity") && u.count("emission")) r.alpha.diffuseAlpha = "opacityAndGlow";
            else if (u.count("opacity")) r.alpha.diffuseAlpha = "opacity";
            else if (u.count("emission") && !u.count("lit")) r.alpha.diffuseAlpha = "glow";
            else if (u.count("lit") && shine && !u.count("emission")) r.alpha.diffuseAlpha = "shine";
            else if (u.count("lit") && !u.count("emission")) r.alpha.diffuseAlpha = "lit";
            else r.alpha.diffuseAlpha = "mixed";
        }
    }

    // ---- discards ----
    analyse_discards(sl, A, "colour", psIdx, r.discard);
    for (size_t i = 0; i < shaders.size(); ++i) {
        const auto& sh = shaders[i];
        if (!sh.writesNormalEncode || sh.hasShLighting || !sh.hasDiscard) continue;  // extractAmat's prepass filter
        Stage pp;
        load_stage(pp, sh);
        if (!pp.ok()) { add_unique(r.unhandled, "prepass ps " + std::to_string(i) + ": not decodable"); continue; }
        static const VsInfo kNoVs;
        PsAnalysis P(pp, kNoVs, roles);
        analyse_discards(*pp.slice, P, "prepass", int(i), r.discard);
    }

    // ---- emission ----
    {
        std::map<std::string, size_t> bySources;
        for (const EmTerm& t : emTerms) {
            RecipeEmission e;
            std::vector<int> lv;
            for (int f : t.factors) sl.leaves(f, lv);
            std::map<std::pair<uint32_t, int>, std::string> src;  // (slot, ti) -> channels
            std::set<std::string> gates;
            for (int lf : lv) {
                const dxbc::Node& n = sl.nodes[size_t(lf)];
                const uint32_t c = A.classify(lf);
                if (n.kind == NodeKind::Tex && (c & LC_MATTEX)) {
                    std::string& ch = src[{n.a, A.texture_index(n.a)}];
                    const char cc = "rgba"[n.b & 3];
                    if (ch.find(cc) == std::string::npos) ch.push_back(cc);
                } else if (n.kind == NodeKind::CB && (c & LC_MATUNI)) {
                    const dxbc::BgfxUniform* u = ps.uniform_at(n.b);
                    if (u) gates.insert(u->name);
                } else if (c & LC_VCOLOR) {
                    e.vertexColor = true;
                }
            }
            std::string key;
            for (auto& kv : src) {
                std::string ch = kv.second;
                std::sort(ch.begin(), ch.end(), [](char a, char b) { return std::string("rgba").find(a) < std::string("rgba").find(b); });
                RecipeEmissionSource s;
                s.slot = int(kv.first.first);
                s.textureIndex = kv.first.second;
                s.role = A.role_of(kv.first.first);
                s.channels = ch;
                key += std::to_string(s.slot) + ch + ";";
                const auto& cc = r.samplers;
                for (const auto& smp : cc)
                    if (smp.slot == s.slot)
                        for (char c : ch) {
                            const int ci = int(std::string("rgba").find(c));
                            for (const auto& cv : smp.channels[size_t(ci)].curves) add_unique(e.curves, cv);
                        }
                e.sources.push_back(std::move(s));
            }
            e.gates.assign(gates.begin(), gates.end());
            for (const auto& g : e.gates) key += g + ",";
            if (e.vertexColor) key += "vc";
            std::string ex;
            for (size_t i = 0; i < t.factors.size(); ++i) ex += (i ? " * " : "") + sl.expr(t.factors[i], 4);
            e.expr = ex;
            auto it = bySources.find(key);
            if (it != bySources.end()) continue;
            bySources[key] = r.emission.size();
            r.emission.push_back(std::move(e));
        }
    }

    // ---- confidence ----
    const bool exact = !sl.hasLoop && !sl.hasSwitch && sl.unhandled.empty();
    r.confidence.alpha = !r.decoded ? "unknown" : exact ? "proven" : "inferred";
    {
        bool known = true;
        for (const auto& d : r.discard) if (d.kind == "unknown") known = false;
        r.confidence.discard = !known ? "inferred" : exact ? "proven" : "inferred";
    }
    r.confidence.emission = (!vi.ok || r.lighting.unclassifiedAddends > 0 || r.lighting.expansionCapped) ? "unknown" : "inferred";
    r.confidence.uv = !vi.ok ? "unknown" : uvAllProven ? "proven" : "inferred";
    return R;
}

uint64_t mix(uint64_t h, uint64_t v) { return dxbc::fnv1a64(reinterpret_cast<const uint8_t*>(&v), sizeof v, h); }

std::mutex g_cacheMutex;
std::unordered_map<uint64_t, std::shared_ptr<const ShaderRecipe>> g_cache;

}  // namespace

std::shared_ptr<const ShaderRecipe> build_shader_recipe(const castlemist::model::AmatSet& set, int vsIdx, int psIdx,
                                                        const std::vector<std::string>& textureRoles,
                                                        const std::vector<std::string>& boundConstants,
                                                        uint64_t renderState, uint32_t passFlags, bool blendedEffect) {
    // cache key: the blobs (and AMAT bindings) the recipe reads, the roles and constants it names, the flags
    uint64_t key = 1469598103934665603ull;
    auto blob = [&](int idx) {
        if (idx < 0 || size_t(idx) >= set.shaders.size()) { key = mix(key, 0xffffffffull); return; }
        const auto& sh = set.shaders[size_t(idx)];
        key = mix(key, dxbc::fnv1a64(sh.dxbc));
        for (const auto& b : sh.samplers) key = mix(key, (uint64_t(b.textureSlot) << 32) | b.textureIndex);
    };
    blob(psIdx);
    blob(vsIdx);
    blob(set.hasTrans ? set.transPsIndex : -1);
    for (size_t i = 0; i < set.shaders.size(); ++i) {
        const auto& sh = set.shaders[i];
        if (sh.writesNormalEncode && !sh.hasShLighting && sh.hasDiscard) { key = mix(key, i); blob(int(i)); }
    }
    for (const auto& s : textureRoles) key = dxbc::fnv1a64(s + "\x1f", key);
    key = mix(key, 0x5eed);
    for (const auto& s : boundConstants) key = dxbc::fnv1a64(s + "\x1e", key);
    key = mix(key, renderState);
    key = mix(key, (uint64_t(passFlags) << 8) | (blendedEffect ? 1 : 0) | (set.tokenMatched ? 2 : 0) | (set.hasTrans ? 4 : 0) |
                       (set.prepassTextureCutout ? 16 : 0));
    key = mix(key, uint64_t(int64_t(set.selectedQuality)));
    key = mix(key, (uint64_t(uint32_t(psIdx)) << 32) | uint32_t(vsIdx));
    {
        std::lock_guard<std::mutex> lk(g_cacheMutex);
        auto it = g_cache.find(key);
        if (it != g_cache.end()) return it->second;
    }
    std::shared_ptr<const ShaderRecipe> r;
    try {
        r = build_uncached(set, vsIdx, psIdx, textureRoles, boundConstants, renderState, passFlags, blendedEffect);
    } catch (const std::exception& ex) {
        auto f = std::make_shared<ShaderRecipe>();
        f->psIndex = psIdx;
        f->vsIndex = vsIdx;
        f->unhandled.push_back(std::string("recipe failed: ") + ex.what());
        r = f;
    } catch (...) {
        auto f = std::make_shared<ShaderRecipe>();
        f->unhandled.push_back("recipe failed");
        r = f;
    }
    std::lock_guard<std::mutex> lk(g_cacheMutex);
    auto ins = g_cache.emplace(key, r);
    return ins.first->second;
}

bool shader_doubles_texture_times_colour(const std::vector<uint8_t>& psBlob) {
    try {
        const dxbc::Program prog = dxbc::decodeBgfx(psBlob.data(), psBlob.size(), nullptr);
        const auto& code = prog.code;
        auto temp = [](const dxbc::Operand& o) { return o.type == dxbc::kOpTemp; };
        // Whether what stands in the register before @p at is a texture's sample, multiplied by an input and by whatever else.
        const auto product = [&](auto&& self, uint32_t reg, size_t at, bool input, int deep) -> bool {
            for (size_t j = at; deep < 6 && j-- > 0;) {
                const dxbc::Instruction& from = code[j];
                if (from.decl || from.ops.empty() || !temp(from.ops[0]) || from.ops[0].reg() != reg) continue;
                if (dxbc::isSample(from.opcode)) return input;
                if (from.opcode != dxbc::kMul || from.ops.size() < 3) return false;
                const dxbc::Operand &a = from.ops[1], &b = from.ops[2];
                input = input || a.type == dxbc::kOpInput || b.type == dxbc::kOpInput;
                return (temp(a) && self(self, a.reg(), j, input, deep + 1)) || (temp(b) && self(self, b.reg(), j, input, deep + 1));
            }
            return false;
        };
        for (size_t i = 0; i < code.size(); ++i) {
            const dxbc::Instruction& add = code[i];
            // add rM.xyz, rN, rN (M = N in AMAT 19255; another register in 1861600: add r2.xyz, r1, r1)
            if (add.decl || add.opcode != dxbc::kAdd || add.ops.size() < 3) continue;
            if (!temp(add.ops[0]) || !temp(add.ops[1]) || !temp(add.ops[2])) continue;
            const uint32_t reg = add.ops[1].reg();
            if (add.ops[2].reg() != reg || add.ops[1].modifier || add.ops[2].modifier) continue;
            if (product(product, reg, i, false, 0)) return true;
        }
    } catch (...) {}
    return false;
}

float shader_depth_fade(const std::vector<uint8_t>& psBlob, const std::vector<GameConstOverride>& psConsts) {
    try {
        dxbc::BgfxBlob blob;
        const dxbc::Program prog = dxbc::decodeBgfx(psBlob.data(), psBlob.size(), &blob);
        const dxbc::BgfxUniform* dims = nullptr;
        for (const dxbc::BgfxUniform& u : blob.uniforms)
            if (u.name == "ScreenDims") dims = &u;
        if (!dims) return 0;
        const dxbc::Slice sl(prog);
        // The scene's depth less the pixel's own, and nothing else but the planes.
        const auto distance = [&](int n) {
            bool texel = false, planes = false, own = false;
            for (int l : sl.leaves(n)) {
                const dxbc::Node& x = sl.nodes[size_t(l)];
                if (x.kind == NodeKind::Tex && x.a == 12) texel = true;
                else if (x.kind == NodeKind::CB && int(x.b) >= dims->reg + 8 && int(x.b) < dims->reg + 16) planes = true;
                else if (x.kind == NodeKind::In) own = true;
                else return false;
            }
            return texel && planes && own;
        };
        const auto value = [&](int n) -> float {   // of a constant, 0 when it is not known
            const dxbc::Node& x = sl.nodes[size_t(n)];
            if (x.kind == NodeKind::Lit) return x.litf();
            if (x.kind != NodeKind::CB || x.relative) return 0;
            for (const GameConstOverride& c : psConsts)
                if (int(x.b) >= c.byteOff && int(x.b) < c.byteOff + 16) return c.value[(int(x.b) - c.byteOff) / 4];
            return 0;
        };
        for (const dxbc::Node& n : sl.nodes) {
            if (n.kind != NodeKind::Op || !n.sat || n.kids.size() != 2) continue;
            float over = 0;
            if (n.op == dxbc::kDiv && distance(n.kids[0])) over = value(n.kids[1]);
            else if (n.op == dxbc::kMul)
                for (int k : {0, 1})
                    if (distance(n.kids[size_t(k)]))
                        if (const float by = value(n.kids[size_t(1 - k)]); by > 0) over = 1.0f / by;
            if (over > 0 && std::isfinite(over)) return over;
        }
    } catch (...) {}
    return 0;
}

bool placement_colours_all(const castlemist::model::AmatSet& set, int vsIdx, int psIdx) {
    try {
        auto reads = [&](int i, Stage& s) {
            return i >= 0 && size_t(i) < set.shaders.size() && load_stage(s, set.shaders[size_t(i)]) &&
                   std::any_of(s.blob.uniforms.begin(), s.blob.uniforms.end(), [](const dxbc::BgfxUniform& u) { return u.name == "ModelColor"; });
        };
        Stage ps, vs;
        if (!reads(psIdx, ps)) return reads(vsIdx, vs);
        dxbc::Slice& sl = *ps.slice;
        const auto out = sl.outputs.find(target_reg(ps.prog) * 4);
        if (out == sl.outputs.end()) return false;
        bool coloured = false;
        for (const dxbc::Term& t : sl.expand(out->second, 4096)) {
            bool texture = false, colour = false;
            for (int f : t.factors)
                for (int lf : sl.leaves(f)) {
                    const dxbc::Node& n = sl.nodes[size_t(lf)];
                    if (n.kind == NodeKind::CB) {
                        const dxbc::BgfxUniform* u = ps.uniform_at(n.b);
                        colour = colour || (u && u->name == "ModelColor");
                    } else if (n.kind == NodeKind::Tex && n.b == 0) {   // red of a texture of the material's own
                        const auto b = ps.binds.find(n.a);
                        texture = texture || (b != ps.binds.end() && b->second.textureIndex >= 0 && b->second.textureIndex < 33);
                    }
                }
            if (texture && !colour) return false;
            coloured = coloured || (texture && colour);
        }
        return coloured;
    } catch (...) {}
    return false;
}

SpriteColour sprite_colour(const ModelMaterialCPU& material) {
    SpriteColour out;
    if (!material.hasRenderState) return out;
    out.gain = material.sceneDistortion ? -1.0f : material.colourTimesTwo ? 2.0f : 1.0f;
    if (out.gain < 0) return out;
    bool picture = false, reflection = false;
    if (material.recipe)
        for (const RecipeSampler& s : material.recipe->samplers)
            for (size_t c = 0; c < 3; ++c)
                for (const std::string& use : s.channels[c].uses)
                    if (use == "lit" || use == "emission" || use == "unclassified") (s.dim == "cube" ? reflection : picture) = true;
    if (reflection && !picture) {
        out.gain = -1;
        return out;
    }
    // One that does not blend covers what is behind it: nothing of the law is read off such a picture.
    if (((material.renderState >> 12) & 0xffff) == 0) return out;
    if (material.recipe && material.recipe->alpha.wholeColour > 0 && ((material.renderState >> 12) & 0xf) != 5) {   // 5: the blend takes the alpha
        out.whole = true;
        out.gain = material.recipe->alpha.wholeColour;
    }
    out.law = material.spriteLaw;
    if (!out.law.known && out.whole) {
        out.law.known = out.law.colour_fade = true;   // the rest is as the picture and its alpha say
        out.law.gain = out.gain;
    }
    return out;
}

bool samples_scene(const ShaderRecipe& r) {
    // Volumes and ground decals read the same texture for a stencil id they discard by, and
    // 3790448's sword stripe for its opacity: they are not see-through because of it.
    for (const RecipeSampler& s : r.samplers)
        if (s.textureIndex == 36)
            for (size_t c = 0; c < 3; ++c)
                for (const std::string& use : s.channels[c].uses)
                    if (use == "lit" || use == "emission" || use == "unclassified") return true;
    return false;
}

size_t shader_recipe_cache_size() {
    std::lock_guard<std::mutex> lk(g_cacheMutex);
    return g_cache.size();
}

nlohmann::json shader_facts_json(const ShaderRecipe& r) {
    using nlohmann::json;
    json j;
    j["version"] = r.version;
    j["source"] = r.source;
    j["psHash"] = hex64(r.psHash);
    j["psNormHash"] = hex64(r.psNormHash);
    j["vsHash"] = hex64(r.vsHash);
    j["psIndex"] = r.psIndex;
    j["vsIndex"] = r.vsIndex;
    j["decoded"] = r.decoded;
    char rs[32];
    std::snprintf(rs, sizeof rs, "0x%llx", static_cast<unsigned long long>(r.effect.renderState));
    char pf[16];
    std::snprintf(pf, sizeof pf, "0x%x", r.effect.passFlags);
    j["effect"] = {{"tokenMatched", r.effect.tokenMatched}, {"quality", r.effect.quality}, {"renderState", rs},
                   {"passFlags", pf}, {"depthWrite", r.effect.depthWrite}, {"depthTest", r.effect.depthTest},
                   {"colourWrite", r.effect.colourWrite}, {"rgbWrite", r.effect.rgbWrite},
                   {"alphaWrite", r.effect.alphaWrite}, {"decalBias", r.effect.decalBias}, {"cull", r.effect.cull},
                   {"hasBlendedEffect", r.effect.hasBlendedEffect}, {"blendedEffect", r.effect.blendedEffect},
                   {"alphaIsConstant", r.effect.alphaIsConstant}};
    const auto& L = r.lighting;
    j["lighting"] = {{"lit", L.lit}, {"shRig", L.shRig}, {"lightBuffer", L.lightBuffer}, {"backlight", L.backlight},
                     {"localLights", L.localLights}, {"envReflection", L.envReflection}, {"shadow", L.shadow},
                     {"loop", L.loop}, {"litAddends", L.litAddends}, {"unlitAddends", L.unlitAddends},
                     {"unclassifiedAddends", L.unclassifiedAddends}, {"fogAddends", L.fogAddends},
                     {"engineAddends", L.engineAddends}, {"expansionCapped", L.expansionCapped}};
    j["inputs"] = {{"vertexColor", {{"used", r.inputs.vertexColor}, {"channels", r.inputs.vertexColorChannels},
                                    {"feeds", r.inputs.vertexColorFeeds}}},
                   {"uvSets", r.inputs.uvSets}, {"skinned", r.inputs.skinned}};
    json samplers = json::array();
    for (const auto& s : r.samplers) {
        json ch = json::object();
        for (int c = 0; c < 4; ++c) {
            const auto& u = s.channels[size_t(c)];
            if (u.uses.empty() && u.curves.empty()) continue;
            ch[std::string(1, "rgba"[c])] = {{"uses", u.uses}, {"curves", u.curves}};
        }
        samplers.push_back({{"slot", s.slot}, {"textureIndex", s.textureIndex}, {"role", s.role},
                            {"global", s.global.empty() ? json(nullptr) : json(s.global)}, {"dim", s.dim},
                            {"uvSets", s.uvSets}, {"uvTransforms", s.uvTransforms}, {"coordOffsetBy", s.coordOffsetBy},
                            {"coordFromPosition", s.coordFromPosition}, {"coordUnknown", s.coordUnknown},
                            {"channels", ch}});
    }
    j["samplers"] = samplers;
    json uniforms = json::array();
    for (const auto& u : r.uniforms)
        uniforms.push_back({{"name", u.name}, {"stage", u.stage == 0 ? "vs" : "ps"}, {"components", u.components},
                            {"kind", u.kind}, {"bound", u.bound}, {"relative", u.relative}, {"feeds", u.feeds}});
    j["uniforms"] = uniforms;
    j["alpha"] = {{"output", r.alpha.output}, {"constantUniform", r.alpha.constantUniform},
                  {"diffuseAlpha", r.alpha.diffuseAlpha}, {"curves", r.alpha.curves},
                  {"transOutput", r.alpha.transOutput}};
    json discard = json::array();
    for (const auto& d : r.discard) {
        json x = {{"pass", d.pass}, {"psIndex", d.psIndex}, {"kind", d.kind}, {"parts", d.parts}, {"guarded", d.guarded},
                  {"expr", d.expr}};
        if (d.slot >= 0)
            x["texture"] = {{"slot", d.slot}, {"textureIndex", d.textureIndex}, {"role", d.role},
                            {"channel", std::string(1, "rgba"[d.channel & 3])}};
        else
            x["texture"] = nullptr;
        if (!d.curve.empty()) x["curve"] = d.curve;
        x["threshold"] = d.hasThreshold ? json(d.threshold) : json(nullptr);
        if (!d.thresholdUniform.empty()) x["thresholdUniform"] = d.thresholdUniform;
        if (!d.compare.empty()) x["compare"] = d.compare;
        discard.push_back(std::move(x));
    }
    j["discard"] = discard;
    json emission = json::array();
    for (const auto& e : r.emission) {
        json src = json::array();
        for (const auto& s : e.sources)
            src.push_back({{"slot", s.slot}, {"textureIndex", s.textureIndex}, {"role", s.role}, {"channels", s.channels}});
        emission.push_back({{"sources", src}, {"gates", e.gates}, {"vertexColor", e.vertexColor}, {"curves", e.curves},
                            {"expr", e.expr}});
    }
    j["emission"] = emission;
    j["unhandled"] = r.unhandled;
    j["confidence"] = {{"alpha", r.confidence.alpha}, {"discard", r.confidence.discard},
                       {"emission", r.confidence.emission}, {"uv", r.confidence.uv}};
    j["legacy"] = {{"textureDiscard", r.legacyTextureDiscard}, {"prepassTextureCutout", r.legacyPrepassTextureCutout}};
    return j;
}

}  // namespace castlemist::extract
