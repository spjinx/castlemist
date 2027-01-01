/// @file
/// @brief A cinematic's actors on the game's shaders (world_actors.h).

#include "world_actors.h"

#include "detail/shader_compile.h"
#include "world_camera.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace castlemist::render {

/// How far a body is taken to reach from where it stands, for the lamps' shadows.
static constexpr float kActorReach = 300;

using Microsoft::WRL::ComPtr;

namespace {

constexpr size_t kSlots = 2048;   ///< parts of all actors together; an actor past them keeps the Materials look

/// The picture before a fading actor, laid over it.
constexpr const char* kBack = R"(
Texture2D t : register(t0);
float4 VSMain(uint id : SV_VertexID) : SV_POSITION { return float4(id == 1 ? 3 : -1, id == 2 ? -3 : 1, 0, 1); }
float4 PSMain(float4 p : SV_POSITION) : SV_Target { return float4(t.Load(int3(p.xy, 0)).rgb, 1); }
)";

/// The bones @p v follows: those with a weight, or the one a rigid mesh hangs on.
void bones_of(const GVertex& v, bool rigid, std::vector<uint32_t>& out) {
    out.clear();
    for (int k = 0; k < 4; ++k)
        if (rigid ? k == 0 : v.bwt[k] > 0.0f) out.push_back(v.bidx[k]);
}

} // namespace

std::vector<ActorPart> cut_actor(const ModelPreview& m, size_t most) {
    struct Making {
        ActorPart part;
        std::map<uint32_t, uint32_t> at;   ///< bone -> its number in the part
        uint64_t shownBy = 0;
    };
    std::vector<Making> parts;
    std::map<uint64_t, size_t> open;       // visBone -> the part still being filled
    const size_t joints = std::max<size_t>(m.joints.size(), 1);
    most = std::max<size_t>(most, 12);     // a triangle names 12 at most
    const auto fits = [&](const Making& p, const std::set<uint32_t>& bones) {
        size_t fresh = 0;
        for (uint32_t b : bones) fresh += !p.at.count(b);
        return p.at.size() + fresh <= most;
    };
    const auto part_for = [&](uint64_t shownBy, const ModelMeshCPU& mesh, const std::set<uint32_t>& bones) -> Making& {
        const auto it = open.find(shownBy);
        if (it != open.end() && fits(parts[it->second], bones)) return parts[it->second];
        open[shownBy] = parts.size();
        Making& p = parts.emplace_back();
        p.shownBy = shownBy;
        p.part.mesh = mesh.sourceIndex;
        p.part.model.materials.resize(m.materials.size());
        return p;
    };
    // @p tris of @p mesh into part @p p, its vertices renumbered.
    const auto put = [&](Making& p, const ModelMeshCPU& mesh, const std::vector<uint32_t>& tris, bool rigid,
                         const std::set<uint32_t>& bones) {
        for (uint32_t b : bones)
            if (p.at.emplace(b, static_cast<uint32_t>(p.part.bones.size())).second) p.part.bones.push_back(b);
        ModelMeshCPU out;
        out.materialIndex = mesh.materialIndex;
        out.fvf = mesh.fvf;
        out.hasSkin = mesh.hasSkin;
        out.sourceIndex = mesh.sourceIndex;
        std::vector<uint32_t> to(mesh.vertices.size(), UINT32_MAX);
        for (uint32_t i : tris) {
            if (to[i] == UINT32_MAX) {
                to[i] = static_cast<uint32_t>(out.vertices.size());
                GVertex v = mesh.vertices[i];
                for (int k = 0; k < 4; ++k) {
                    const uint32_t b = std::min<uint32_t>(v.bidx[k], static_cast<uint32_t>(joints));
                    const auto n = p.at.find(b < joints ? b : 0);
                    // The shader reads a bone of no weight too: any it has will do.
                    v.bidx[k] = (rigid ? k == 0 : v.bwt[k] > 0.0f) && n != p.at.end() ? n->second : 0;
                }
                out.vertices.push_back(v);
            }
            out.indices.push_back(to[i]);
        }
        out.vertexCount = static_cast<uint32_t>(out.vertices.size());
        p.part.model.meshes.push_back(std::move(out));
    };
    for (const ModelMeshCPU& mesh : m.meshes) {
        std::vector<uint32_t> tris;
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
            if (std::max({mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]}) < mesh.vertices.size())
                tris.insert(tris.end(), mesh.indices.begin() + static_cast<std::ptrdiff_t>(i),
                            mesh.indices.begin() + static_cast<std::ptrdiff_t>(i) + 3);
        if (tris.empty()) continue;
        const GameSkinKind kind = game_mesh_skin_kind(mesh.hasSkin, mesh.fvf);
        const bool rigid = kind == GameSkinKind::Rigid;
        std::vector<uint32_t> of;
        std::set<uint32_t> all;
        const auto gather = [&](uint32_t i, std::set<uint32_t>& into) {
            if (kind == GameSkinKind::Static) return;
            bones_of(mesh.vertices[i], rigid, of);
            for (uint32_t b : of) into.insert(b < joints ? b : 0);
        };
        for (uint32_t i : tris) gather(i, all);
        if (all.size() <= most) {
            put(part_for(mesh.visBone, mesh, all), mesh, tris, rigid, all);
            continue;
        }
        std::vector<uint32_t> run;
        std::set<uint32_t> bones;
        for (size_t i = 0; i < tris.size(); i += 3) {
            std::set<uint32_t> with = bones;
            for (size_t k = 0; k < 3; ++k) gather(tris[i + k], with);
            if (with.size() > most) {
                put(part_for(mesh.visBone, mesh, bones), mesh, run, rigid, bones);
                run.clear();
                with.clear();
                for (size_t k = 0; k < 3; ++k) gather(tris[i + k], with);
            }
            bones = std::move(with);
            run.insert(run.end(), tris.begin() + static_cast<std::ptrdiff_t>(i), tris.begin() + static_cast<std::ptrdiff_t>(i) + 3);
        }
        put(part_for(mesh.visBone, mesh, bones), mesh, run, rigid, bones);
    }
    std::vector<ActorPart> out;
    for (Making& p : parts) out.push_back(std::move(p.part));
    return out;
}

std::shared_ptr<const ModelPreview> mark_scene_readers(std::shared_ptr<const ModelPreview> game, std::set<uint32_t>& readers) {
    readers.clear();
    if (!game) return game;
    for (size_t i = 0; i < game->gameMaterials.size(); ++i)
        for (const GameSamplerCPU& s : game->gameMaterials[i].samplers)
            if (s.engineRole == 36) readers.insert(static_cast<uint32_t>(i));
    if (readers.empty()) return game;
    auto out = std::make_shared<ModelPreview>(*game);
    for (GameMaterial& g : out->gameMaterials)
        for (GameSamplerCPU& s : g.samplers)
            if (s.engineRole == 36) s.global = 6;
    return out;
}

std::shared_ptr<const std::vector<ActorPart>> cut_actor_shared(const ModelPreview& m) {
    return std::make_shared<const std::vector<ActorPart>>(cut_actor(m));
}

std::vector<float> part_palette(const std::vector<float>& palette, const std::vector<uint32_t>& bones) {
    std::vector<float> out;
    out.reserve(bones.size() * 16);
    for (uint32_t b : bones)
        for (size_t k = 0; k < 16; ++k) {
            const size_t at = static_cast<size_t>(b) * 16 + k;
            out.push_back(at < palette.size() ? palette[at] : k % 5 == 0 ? 1.0f : 0.0f);
        }
    return out;
}

WorldTimeLight viewer_light(const std::array<float, 3>& rgb, const WorldCamera& cam) {
    WorldTimeLight out;
    out.have = true;
    Vec3 fwd, right, up;
    world_camera_basis(cam, fwd, right, up);
    const Vec3 l = norm({up.x * 0.35f - fwd.x, up.y * 0.35f - fwd.y, up.z * 0.35f - fwd.z});
    out.sunDir[0] = l.x, out.sunDir[1] = l.y, out.sunDir[2] = l.z;
    MapEnvRig r;
    r.present = true;
    r.sunIntensity = r.fillIntensity = 1.0f;
    for (size_t k = 0; k < 3; ++k) {
        const float v = std::isfinite(rgb[k]) ? std::clamp(rgb[k], 0.0f, 2.0f) : 0.0f;
        out.sun[k] = 0.75f * v;
        out.ambient[k] = 0.30f * v;
        out.sunColor[k] = out.fillColor[k] = r.sunColor[k] = r.fillColor[k] = v;
    }
    game_map_env_uniforms(out.vals, r, out.sunDir, 1.0f);
    out.vals["shSunColor"] = {out.sun[0], out.sun[1], out.sun[2], 1};
    const char* const rows[3] = {"shRed", "shGreen", "shBlue"};
    for (int k = 0; k < 3; ++k) out.vals[rows[k]] = {0, 0, 0, out.ambient[k]};
    out.vals["TimeOfDay"] = {1, 1, 1, 1};
    return out;
}

std::vector<ShaderText> WorldActors::shader_texts() {
    std::vector<ShaderText> out = ActorLayer::shader_texts();
    out.push_back({kBack, "VSMain", "vs_5_0"});
    out.push_back({kBack, "PSMain", "ps_5_0"});
    return out;
}

bool WorldActors::create(ID3D11Device* dev) {
    ok_ = false;
    ComPtr<ID3DBlob> v, p;
    if (!pass_.create(dev) || !pass_.create_prepass(dev) || FAILED(compile_shader(kBack, "VSMain", "vs_5_0", &v)) ||
        FAILED(compile_shader(kBack, "PSMain", "ps_5_0", &p)) ||
        FAILED(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &backVs_)) ||
        FAILED(dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &backPs_)))
        return false;
    D3D11_BLEND_DESC b{};
    auto& t = b.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = D3D11_BLEND_BLEND_FACTOR;
    t.DestBlend = D3D11_BLEND_INV_BLEND_FACTOR;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO;
    t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_DEPTH_STENCIL_DESC d{};
    if (FAILED(dev->CreateBlendState(&b, &backBlend_)) || FAILED(dev->CreateDepthStencilState(&d, &noDepth_))) return false;
    pass_.reset(kSlots);
    gameLight_.reset();
    known_.clear();
    next_ = 0;
    return ok_ = true;
}

void WorldActors::resize(ID3D11Device* dev, int w, int h) {
    if (!ok_) return;
    pass_.resize_prepass(dev, w, h);
    before_.Reset();
    beforeSrv_.Reset();
    ownDsv_.Reset();
    ownDepth_.Reset();
    scene_.Reset();
    sceneSrv_.Reset();
}

void WorldActors::add(ID3D11Device* dev, int actor, const std::vector<ActorPart>& parts,
                      std::shared_ptr<const ModelPreview> game, const GameVals& vals) {
    if (!ok_ || actor < 0) return;
    if (known_.size() <= static_cast<size_t>(actor)) known_.resize(static_cast<size_t>(actor) + 1);
    Actor& a = known_[static_cast<size_t>(actor)];
    if (a.given) return;
    a.given = true;
    if (!game || next_ + parts.size() > kSlots) return;
    std::set<uint32_t> readers;
    game = mark_scene_readers(std::move(game), readers);
    for (const ActorPart& p : parts) {
        const uint32_t slot = next_++;
        pass_.add(slot, game);
        pass_.build(dev, slot, p.model, vals);
        const bool scene = std::any_of(p.model.meshes.begin(), p.model.meshes.end(),
                                       [&](const ModelMeshCPU& mesh) { return readers.count(mesh.materialIndex) > 0; });
        a.parts.push_back({slot, p.bones, p.mesh, scene});
    }
}

int WorldActors::state(int actor, const TextureCache& tex) {
    if (!ok_ || actor < 0) return -1;
    if (static_cast<size_t>(actor) >= known_.size() || !known_[static_cast<size_t>(actor)].given) return 0;
    const Actor& a = known_[static_cast<size_t>(actor)];
    if (a.parts.empty()) return -1;
    static const ModelPreview there;   // state() only asks whether the geometry is in
    int out = 1;
    for (const Actor::Part& p : a.parts) {
        const GameModelWorld::State s = pass_.state(p.slot, &there, tex);
        if (s == GameModelWorld::State::NoShader) return -1;
        if (s != GameModelWorld::State::Ready) out = 0;
        else if (!p.bones.empty() && !pass_.can_animate(p.slot, p.bones.size())) return -1;
    }
    return out;
}

ActorLayer::Frame WorldActors::layer_frame(const Frame& f) const {
    ActorLayer::Frame l;
    l.dev = f.dev;
    l.ctx = f.ctx;
    l.world = f.world;
    l.textures = f.tex;
    l.mat = f.mat;
    l.time = f.time;
    return l;
}

std::vector<WorldGamePass::PrepassInst> WorldActors::prepass_of(const std::vector<const Item*>& items) {
    std::vector<WorldGamePass::PrepassInst> in;
    for (const Item* i : items)
        for (const Item::P& p : i->parts) in.push_back({p.slot, &i->world, 0, p.pose.empty() ? nullptr : &p.pose});
    return in;
}

void WorldActors::add_normals(const Frame& f, const WorldGamePass& map, bool gloss) {
    if (!ok_ || !withMap_ || !map.normal_target()) return;
    std::vector<const Item*> solid;
    for (Item& i : items_)
        if ((i.withMap = i.onGame && !i.a->fading() && i.a->casts)) solid.push_back(&i);
    if (solid.empty()) return;
    map_ = &map;
    pass_.begin_frame(*f.game);
    const auto in = prepass_of(solid);
    if (gloss) pass_.own_normals(f.ctx, in, f.dsv, f.dss, f.dssRead, f.rs, *f.tex, f.w, f.h, map.normal_target());
    else pass_.plain_normals(f.ctx, in, f.dsv, f.dss, f.rs, *f.tex, f.w, f.h, map.normal_target());
}

void WorldActors::light_of(const Frame& f, const std::vector<const Item*>& items, uint32_t steps, ID3D11DepthStencilView* dsv,
                           ID3D11ShaderResourceView* depth) {
    const auto in = prepass_of(items);
    const bool lamps = withMap_ && f.lamps && items.front()->a->casts;
    if ((steps || lamps) && depth && pass_.light_target_to_fill() && gameLight_.ready(f.dev, f.w, f.h)) {
        const bool gloss = (steps & kStepShine) != 0;
        if (gloss) pass_.own_normals(f.ctx, in, dsv, f.dss, f.dssRead, f.rs, *f.tex, f.w, f.h);
        else pass_.plain_normals(f.ctx, in, dsv, f.dss, f.rs, *f.tex, f.w, f.h);
        WorldGameLight::Frame l;
        l.dev = f.dev, l.ctx = f.ctx, l.cam = f.cam, l.w = f.w, l.h = f.h;
        l.target = pass_.light_target_to_fill(), l.normals = pass_.light_normals(), l.depth = depth;
        l.vals = f.vals, l.encode = pass_.light_encode(), l.steps = steps, l.live = f.live;
        l.corners = f.corners;
        if (gameLight_.draw(l)) {
            pass_.light_filled();
            if (lamps) f.lamps(pass_, depth, gloss);
            return;
        }
    }
    pass_.light_prepass(f.ctx, in, dsv, f.dss, f.rs, *f.tex, *f.vals, f.w, f.h);
}

void WorldActors::cast(ShadowPictures& to) const {
    // Where its limbs reach nobody knows: into every picture of the sun, and of the lamps that reach near it.
    const auto add = [&](const ShadowCaster& c) {
        for (int k = 0; k < to.count(); ++k)
            if (to.of_lamp(k) ? to.reaches(k, &c.world->m[12], kActorReach) : to.draws(k)) to.add(k, c);
    };
    uint32_t own = static_cast<uint32_t>(kSlots);   // the slots of those in the Materials look, each its own
    for (const Item& i : items_) {
        if (i.a->fading() || !i.a->casts) continue;
        if (i.onGame) {
            for (const Item::P& p : i.parts)
                if (const GameModelWorld* g = pass_.ready(p.slot))
                    add({ShadowCaster::Of::Actors, p.slot, g, nullptr, 0, &i.world, p.pose.empty() ? nullptr : &p.pose});
        } else if (const MeshGPU* m = layer_ ? layer_->mesh(i.a->model) : nullptr) {
            add({ShadowCaster::Of::Actors, own++, nullptr, m, 0, &i.world, i.a->palette.empty() ? nullptr : &i.a->palette, &i.a->hidden});
        }
    }
}

void WorldActors::place(const Frame& f) {
    items_.clear();
    map_ = nullptr;
    game_ = plain_ = 0;
    if (!ok_) return;
    items_.reserve(actors_.size());
    for (const CineActorDraw& a : actors_) {
        if (a.model < 0 || !finite16(a.world.data())) continue;
        Item i;
        i.a = &a;
        i.world = colmajor_to_rowvec(a.world.data());
        for (size_t k = 0; k < 3; ++k) i.d2 += (a.world[12 + k] - f.cam->pos[k]) * (a.world[12 + k] - f.cam->pos[k]);
        i.onGame = state(a.model, *f.tex) == 1;
        if (i.onGame) {
            for (const Actor::Part& p : known_[static_cast<size_t>(a.model)].parts)
                if (!a.hides(p.mesh)) i.parts.push_back({p.slot, part_palette(a.palette, p.bones), p.scene});
            ++game_;
        } else {
            ++plain_;
        }
        items_.push_back(std::move(i));
    }
}

void WorldActors::prepare(const Frame& f) {
    if (!ok_) return;
    pass_.begin_frame(*f.game);
    pass_.clear_light();
    std::vector<const Item*> solid;
    for (const Item& i : items_)
        if (i.onGame && !i.a->fading() && !i.withMap) solid.push_back(&i);
    if (!solid.empty()) light_of(f, solid, f.steps & (kStepLive | kStepTouch), f.dsv, f.depth);
}

int WorldActors::draw_item(const Frame& f, const Item& i, bool blended, size_t& tris) {
    int draws = 0;
    pass_.bind_common(f.ctx);
    pass_.set_clip(i.a->clip, i.a->clip_seconds);
    pass_.lend_light(i.withMap && map_ ? map_->light() : nullptr);
    f.ctx->RSSetState(f.rs);
    for (const Item::P& p : i.parts) {
        if (blended && !pass_.has_blended(p.slot)) continue;
        if (p.scene) pass_.set_scene(scene_behind(f));
        draws += p.pose.empty() ? pass_.draw_instance(f.dev, f.ctx, p.slot, i.world, blended, *f.tex, f.dss, f.dssRead, tris)
                                : pass_.draw_animated(f.dev, f.ctx, p.slot, i.world, p.pose, blended, *f.tex, f.dss, f.dssRead, tris);
    }
    pass_.set_scene(nullptr);
    pass_.lend_light(nullptr);
    ID3D11ShaderResourceView* none[16] = {};
    f.ctx->PSSetShaderResources(0, 16, none);
    return draws;
}

ID3D11ShaderResourceView* WorldActors::scene_behind(const Frame& f) {
    ComPtr<ID3D11Resource> r;
    ComPtr<ID3D11Texture2D> t;
    f.rtv->GetResource(&r);
    if (FAILED(r.As(&t))) return nullptr;
    if (!scene_) {
        D3D11_TEXTURE2D_DESC d;
        t->GetDesc(&d);
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags = 0;
        if (FAILED(f.dev->CreateTexture2D(&d, nullptr, &scene_)) ||
            FAILED(f.dev->CreateShaderResourceView(scene_.Get(), nullptr, &sceneSrv_))) {
            scene_.Reset();
            return nullptr;
        }
    }
    // Still bound as a texture from the part before.
    ID3D11ShaderResourceView* none[16] = {};
    f.ctx->PSSetShaderResources(0, 16, none);
    f.ctx->CopyResource(scene_.Get(), t.Get());
    return sceneSrv_.Get();
}

int WorldActors::draw_solid(const Frame& f, const Mat4& viewProj, size_t& tris) {
    int draws = 0;
    for (const Item& i : items_) {
        if (!i.onGame) {
            if (f.live) f.live->bind_sampler(f.ctx);
            if (layer_) layer_->draw(layer_frame(f), *i.a, 1);
        } else if (!i.a->fading()) {
            draws += draw_item(f, i, false, tris);
        }
    }
    if (floor_ && layer_) {
        if (f.live) f.live->bind_sampler(f.ctx);   // the floor takes the shadows too
        layer_->draw_floor(f.ctx, viewProj, f.cam->pos, std::max(f.cam->farDist, 1.0f) * 0.7f, floorAt_, floorCell_);
    }
    return draws;
}

bool WorldActors::fade_targets(const Frame& f) {
    ComPtr<ID3D11Resource> r;
    ComPtr<ID3D11Texture2D> t;
    f.rtv->GetResource(&r);
    if (FAILED(r.As(&t))) return false;
    if (!before_) {
        D3D11_TEXTURE2D_DESC d;
        t->GetDesc(&d);
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags = 0;
        D3D11_TEXTURE2D_DESC z = d;
        z.Format = DXGI_FORMAT_R24G8_TYPELESS;
        z.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        D3D11_DEPTH_STENCIL_VIEW_DESC asDepth{};
        asDepth.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        asDepth.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        const CD3D11_SHADER_RESOURCE_VIEW_DESC toRead(D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R24_UNORM_X8_TYPELESS);
        ComPtr<ID3D11Texture2D> depth;
        if (FAILED(f.dev->CreateTexture2D(&d, nullptr, &before_)) ||
            FAILED(f.dev->CreateShaderResourceView(before_.Get(), nullptr, &beforeSrv_)) ||
            FAILED(f.dev->CreateTexture2D(&z, nullptr, &depth)) || FAILED(f.dev->CreateDepthStencilView(depth.Get(), &asDepth, &ownDsv_)) ||
            FAILED(f.dev->CreateShaderResourceView(depth.Get(), &toRead, &ownDepth_))) {
            before_.Reset();
            return false;
        }
    }
    f.ctx->CopyResource(before_.Get(), t.Get());
    return true;
}

int WorldActors::draw_through(const Frame& f, size_t& tris) {
    int draws = 0;
    std::vector<const Item*> order;
    for (const Item& i : items_) order.push_back(&i);
    std::stable_sort(order.begin(), order.end(), [](const Item* a, const Item* b) { return a->d2 > b->d2; });
    // The light buffer holds the solid actors until a fading one needs it.
    for (const Item* i : order) {
        if (!i->onGame) {
            if (layer_) layer_->draw(layer_frame(f), *i->a, 2);
        } else if (!i->a->fading()) {
            draws += draw_item(f, *i, true, tris);
        }
    }
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(f.w), static_cast<float>(f.h), 0, 1};
    for (const Item* i : order) {
        if (!i->onGame || !i->a->fading() || !fade_targets(f)) continue;
        light_of(f, {i}, i->a->casts ? f.steps : f.steps & (kStepLive | kStepTouch), ownDsv_.Get(), ownDepth_.Get());
        f.ctx->OMSetRenderTargets(1, &f.rtv, f.dsv);
        f.ctx->RSSetViewports(1, &vp);
        draws += draw_item(f, *i, false, tris);
        draws += draw_item(f, *i, true, tris);
        const float gone = 1.0f - std::clamp(i->a->opacity, 0.0f, 1.0f);
        const float factor[4] = {gone, gone, gone, gone};
        f.ctx->IASetInputLayout(nullptr);
        f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        f.ctx->VSSetShader(backVs_.Get(), nullptr, 0);
        f.ctx->PSSetShader(backPs_.Get(), nullptr, 0);
        f.ctx->PSSetShaderResources(0, 1, beforeSrv_.GetAddressOf());
        f.ctx->OMSetBlendState(backBlend_.Get(), factor, 0xffffffff);
        f.ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
        f.ctx->Draw(3, 0);
        ID3D11ShaderResourceView* none = nullptr;
        f.ctx->PSSetShaderResources(0, 1, &none);
    }
    if (layer_)
        for (const Item& i : items_) layer_->draw_glow(layer_frame(f), *i.a);
    if (stage_ && stage_->any() && f.cam) {
        const Mat4 viewProj = world_camera_viewproj(*f.cam, static_cast<float>(f.w) / static_cast<float>(std::max(f.h, 1)));
        draws += stage_->draw({f.dev, f.ctx, f.tex, nullptr, f.dssRead, f.rs, viewProj}, *f.cam);
    }
    return draws;
}

} // namespace castlemist::render
