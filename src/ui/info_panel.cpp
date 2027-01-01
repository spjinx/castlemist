#include "castlemist/ui/info_panel.h"

#include <cwchar>
#include <string>

#include "castlemist/core/text.h"           // from_ascii
#include "castlemist/native/gw2model.hpp" // castlemist::model::describeFvf
#include "castlemist/db/index_db.h"   // pre-computed sizes/type from the gw2index SQLite
#include "castlemist/ui/shell_windows.h"
#include "detail/star_view.h"          // the star-field section (star_view_model.cpp)

namespace castlemist::info {

namespace {

struct State {
    std::wstring dat_info;
};

State* get_state(HWND panel) { return reinterpret_cast<State*>(GetWindowLongPtrW(panel, GWLP_USERDATA)); }

void set_panel_text(HWND panel, const std::wstring& entry_info, const std::wstring& texture = {}) {
    State* state = get_state(panel);
    if (state == nullptr) {
        return;
    }
    std::wstring combined = texture + state->dat_info;
    if (!entry_info.empty()) {
        combined += L"\r\n";
        combined += entry_info;
    }
    SetWindowTextW(panel, combined.c_str());
}

std::wstring texture_summary(uint32_t base_id, const std::string& magic) {
    const auto t = castlemist::db::lookup_texture(base_id);
    if (!t.found)
        return L"=== Texture metadata ===\r\nRun File > Build Index DB to add mip levels.\r\n\r\n";

    std::wstring text = L"=== Texture metadata ===\r\n";
    text.append(magic.begin(), magic.end());
    text += L"  /  ";
    text.append(t.fourcc.begin(), t.fourcc.end());
    if (t.format_id >= 0) text += L"  (format ID " + std::to_wstring(t.format_id) + L")";
    text += L"\r\n" + std::to_wstring(t.width) + L" x " + std::to_wstring(t.height)
          + L"  |  " + std::to_wstring(t.mip_count) + (t.mip_count == 1 ? L" mip level" : L" mip levels");
    text += L"\r\nSurface: " + std::to_wstring(t.surface_bytes) + L" bytes\r\n";
    text += t.complete ? L"Decode: complete\r\n" : L"Decode: incomplete\r\n";
    if (!t.error.empty()) {
        text.append(t.error.begin(), t.error.end());
        text += L"\r\n";
    }
    if (!t.mips.empty()) {
        text += L"\r\nMip   Dimensions  Flags     Bytes\r\n";
        for (const auto& mip : t.mips) {
            wchar_t row[96];
            swprintf(row, 96, L"%3d  %5dx%-5d 0x%03X %9lld\r\n", mip.level, mip.width,
                     mip.height, static_cast<unsigned>(mip.flags), mip.surface_bytes);
            text += row;
        }
    }
    return text + L"\r\n";
}

const wchar_t* dxgi_format_name(uint32_t format) {
    switch (format) {
    case 71: return L"BC1_UNORM (DXT1)";
    case 74: return L"BC2_UNORM (DXT2/3)";
    case 77: return L"BC3_UNORM (DXT4/5)";
    case 80: return L"BC4_UNORM (ATI1)";
    case 83: return L"BC5_UNORM (ATI2/3Dc)";
    case 95: return L"BC6H_UF16 (HDR)";
    case 98: return L"BC7_UNORM";
    case 28: return L"R8G8B8A8_UNORM (decoded RGBA)";
    default: return L"Unknown";
    }
}

// Channel layout (RGB / RGBA / RG / R / ...) inferred from the DXGI format.
const wchar_t* channel_layout(uint32_t format) {
    switch (format) {
    case 71: return L"RGB (BC1, 4 bpp, optional 1-bit alpha)";
    case 74: return L"RGBA (BC2, explicit alpha)";
    case 77: return L"RGBA (BC3, interpolated alpha)";
    case 80: return L"R (BC4, single channel)";
    case 83: return L"RG (BC5, two channel -- normal map)";
    case 95: return L"RGB (BC6H, HDR float)";
    case 98: return L"RGBA (BC7)";
    case 28: return L"RGBA (8-bit per channel)";
    default: return L"Unknown";
    }
}

// Whether the preview pixels are native block-compressed (GPU-decoded) or a
// fully decoded RGBA8888 surface.
bool is_block_compressed(uint32_t format) { return format != 28; }

void append_image_info(std::wstring& text, const ExtractedEntry& entry) {
    std::wstring format_label;
    if (!entry.preview_format_label.empty()) {
        format_label.assign(entry.preview_format_label.begin(), entry.preview_format_label.end());
    } else {
        format_label = dxgi_format_name(entry.preview_dxgi_format);
    }

    uint32_t bytes = static_cast<uint32_t>(entry.preview_pixels.size());
    wchar_t buf[512];
    swprintf(buf, 512,
             L"\r\n--- Image ---\r\n"
             L"Image type: 2D texture\r\n"
             L"Dimensions: %u x %u\r\n"
             L"Source format: %ls\r\n"
             L"DXGI format: %ls\r\n"
             L"Pixel layout: %ls\r\n"
             L"Data type: %ls\r\n"
             L"Preview payload: %u bytes\r\n",
             entry.preview_width, entry.preview_height, format_label.c_str(),
             dxgi_format_name(entry.preview_dxgi_format), channel_layout(entry.preview_dxgi_format),
             is_block_compressed(entry.preview_dxgi_format) ? L"block-compressed (GPU-decoded)"
                                                            : L"uncompressed RGBA8888",
             bytes);
    text += buf;
    if (!entry.preview_note.empty()) {  // e.g. a PIMG atlas's pages outside the preview
        text += entry.preview_note;
        text += L"\r\n";
    }
    if (entry.preview_dxgi_format == 28 && entry.preview_pixels.size() >= 4 &&
        static_cast<uint64_t>(entry.preview_pitch) == uint64_t(entry.preview_width) * 4 &&
        uint64_t(entry.preview_pitch) * entry.preview_height == entry.preview_pixels.size()) {
        unsigned lo = 255, hi = 0;
        size_t transparent = 0;
        const std::vector<uint8_t>& stored = entry.map_water ? entry.stored_pixels : entry.preview_pixels;
        for (size_t i = 3; i < stored.size(); i += 4) {
            const unsigned a = stored[i];
            if (a < lo) lo = a;
            if (a > hi) hi = a;
            if (a == 0) ++transparent;
        }
        swprintf(buf, 512, entry.map_water ? L"Alpha range: %u to %u / 255 (the depth of the water)\r\nLand: %zu of %zu pixels\r\n"
                                 : L"Alpha range: %u to %u / 255\r\nFully transparent: %zu of %zu pixels\r\n",
                 lo, hi, transparent, stored.size() / 4);
        text += buf;
    }
}

void append_model_info(std::wstring& text, const ExtractedEntry& entry) {
    if (entry.collision) {
        // A model's collision file: the file's own facts, not the drawn stand-in's.
        text += L"\r\n--- Model collision ---\r\n";
        for (const auto& f : castlemist::extract::collision_facts(entry.collision->data))
            text += std::wstring(f.name.begin(), f.name.end()) + L": " + std::wstring(f.value.begin(), f.value.end()) + L"\r\n";
        text += L"Sizes are in the model's units: a stored point (x, y, z) is drawn at (32x, 32y, -32z).\r\n";
        return;
    }
    if (!entry.model) {
        text += L"\r\n--- Model ---\r\n"
                L"Detected a .modl packfile, but no struct template is loaded.\r\n"
                L"Use File -> Load Struct JSON... (gw2_packfile.json) to preview it.\r\n";
        return;
    }
    const ModelPreview& m = *entry.model;

    wchar_t buf[512];
    swprintf(buf, 512,
             L"\r\n--- Model ---\r\n"
             L"Meshes/submeshes: %zu\r\n"
             L"Materials: %zu\r\n"
             L"Textures decoded: %zu\r\n"
             L"Total vertices: %u\r\n"
             L"Total triangles: %u\r\n"
             L"Bounding radius: %.2f\r\n",
             m.meshes.size(), m.materials.size(), m.textures.size(), m.totalVerts, m.totalTris, m.radius);
    text += buf;

    // Its sounds: the script's own, then each shared script's (shell::parse_info links both).
    for (size_t i = 0; i < m.soundGroups.size(); ++i) {
        const ModelSoundGroup& g = m.soundGroups[i];
        text += i == 0 ? L"\r\n--- Sounds ---\r\nSound script: " : L"\r\n--- Shared sounds ---\r\nAlso uses the shared script: ";
        if (!g.name.empty()) text += castlemist::core::from_ascii(g.name) + L", ";
        text += L"file " + std::to_wstring(g.fileId) + L", ";
        text += g.sounds.empty() ? std::wstring(L"no sounds of its own")
                                 : std::to_wstring(g.sounds.size()) + (g.sounds.size() == 1 ? L" sound" : L" sounds");
        text += L"\r\n";
        constexpr size_t kNames = 40;
        std::wstring names;
        for (size_t k = 0; k < g.sounds.size() && k < kNames; ++k)
            names += (k ? L", " : L"") + castlemist::core::from_ascii(g.sounds[k].empty() ? std::string("(no name)") : g.sounds[k]);
        if (g.sounds.size() > kNames) names += L" and " + std::to_wstring(g.sounds.size() - kNames) + L" more";
        if (!names.empty()) text += L"    " + names + L"\r\n";
    }

    // Skeleton (bind pose) + embedded-animation summary.
    text += L"\r\n--- Skeleton / Animation ---\r\n";
    if (!m.joints.empty()) {
        std::wstring stypew(m.skeletonType.begin(), m.skeletonType.end());
        swprintf(buf, 512, L"Skeleton: %zu bones  (SKEL v%d, %ls)\r\n", m.joints.size(), m.skeletonVersion,
                 stypew.c_str());
        text += buf;
        // A few root/leading bone names for orientation.
        int shown = 0;
        for (const ModelJoint& j : m.joints) {
            if (j.name.empty()) continue;
            std::wstring nw(j.name.begin(), j.name.end());
            swprintf(buf, 512, L"    [%d] parent=%d  %ls\r\n", shown, j.parent, nw.c_str());
            text += buf;
            if (++shown >= 8) break;
        }
        if (m.joints.size() > 8) text += L"    ...\r\n";
    } else if (m.externalSkeletonRef != 0) {
        swprintf(buf, 512, L"Skeleton: external rig (fileId %u) -- not embedded in this .modl\r\n",
                 m.externalSkeletonRef);
        text += buf;
    } else {
        text += L"Skeleton: none (static model)\r\n";
    }
    if (m.hasAnimation) {
        std::wstring atypew(m.animationType.begin(), m.animationType.end());
        swprintf(buf, 512, L"Animation: %zu clip(s) decoded  (ANIM v%d, %ls)\r\n", m.animClips.size(),
                 m.animationVersion, atypew.c_str());
        text += buf;
        int shown = 0;
        for (const castlemist::granny::Anim& c : m.animClips) {
            std::wstring nw(c.name.begin(), c.name.end());
            swprintf(buf, 512, L"    \"%ls\"  %.3fs, %zu tracks\r\n", nw.c_str(), c.duration, c.tracks.size());
            text += buf;
            if (++shown >= 8) break;
        }
        if (m.animClips.size() > 8) text += L"    ...\r\n";
        if (!m.animClipErrors.empty()) {   // N7: a malformed clip is reported, never shown as decoded
            swprintf(buf, 512, L"    WARNING: %zu clip(s) malformed, not decoded:\r\n", m.animClipErrors.size());
            text += buf;
            for (size_t i = 0; i < m.animClipErrors.size() && i < 4; ++i) {
                const ModelAnimClipError& e = m.animClipErrors[i];
                swprintf(buf, 512, L"      token %llu (bank %u): ", (unsigned long long)e.token, e.bankFileId);
                text += buf;
                text += castlemist::core::from_ascii(e.message);
                text += L"\r\n";
            }
            if (m.animClipErrors.size() > 4) text += L"      ...\r\n";
        }
        text += L"    Use the clip dropdown + Play to pose the skeleton.\r\n"
                L"    (Embedded clips are usually the static \"zeropose\"; real\r\n"
                L"     locomotion lives in separate external anim files.)\r\n";
    } else {
        text += L"Animation: none embedded\r\n";
    }

    // Per-mesh: FVF breakdown with per-component sizes + stride.
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const ModelMeshCPU& mesh = m.meshes[i];
        int stride = 0;
        std::vector<std::string> comps = castlemist::model::describeFvf(mesh.fvf, &stride);
        swprintf(buf, 512,
                 L"\r\n  Mesh #%zu  material=%u  verts=%u  tris=%zu\r\n"
                 L"    FVF 0x%08X  stride=%dB  (%zu components):\r\n",
                 i, mesh.materialIndex, mesh.vertexCount, mesh.indices.size() / 3, mesh.fvf, stride, comps.size());
        text += buf;
        for (const std::string& c : comps) {
            text += L"      - ";
            text.append(c.begin(), c.end());
            text += L"\r\n";
        }
    }

    // Textures used, with size + role.
    if (!m.textures.empty()) {
        text += L"\r\n  Textures:\r\n";
        for (const ModelTextureCPU& t : m.textures) {
            if (!t.fileId) continue;   // made here (a see-through surface), not a file
            std::wstring fmtw(t.fmt.begin(), t.fmt.end());
            swprintf(buf, 512, L"    fileId %u: %d x %d  %ls  [%ls]\r\n", t.fileId, t.width, t.height, fmtw.c_str(),
                     t.isNormal ? L"normal" : L"diffuse");
            text += buf;
        }
    }
}

// Bink cinematic: the stream facts, straight from its header.
void append_video_info(std::wstring& text, const ExtractedEntry& entry) {
    if (entry.kind == PreviewKind::Video && entry.video.ok) {
        const VideoMeta& v = entry.video;
        wchar_t vb[512];
        std::wstring codec(v.codec.begin(), v.codec.end());
        swprintf(vb, 512,
                 L"\r\n--- Video ---\r\n"
                 L"Codec: %ls\r\n"
                 L"Resolution: %u x %u\r\n"
                 L"Frames: %u\r\n"
                 L"Frame rate: %.3f fps (%u/%u)\r\n"
                 L"Duration: %.2f s\r\n"
                 L"Audio tracks: %u\r\n"
                 L"Alpha plane: %ls\r\n",
                 codec.c_str(), v.width, v.height, v.frames,
                 v.fps_den ? static_cast<double>(v.fps_num) / v.fps_den : 0.0, v.fps_num, v.fps_den,
                 v.seconds, v.tracks, v.has_alpha ? L"yes" : L"no");
        text += vb;
    }
}

// The preview kind in the words the inspector uses.
const wchar_t* detected_type(PreviewKind kind) {
    switch (kind) {
    case PreviewKind::Image: return L"Image";
    case PreviewKind::Model: return L"Model";
    case PreviewKind::Map: return L"Map (mapc/area)";
    case PreviewKind::Text: return L"Text";
    case PreviewKind::Strs: return L"String table (strs)";
    case PreviewKind::Audio: return L"Audio";
    case PreviewKind::Content: return L"Content datastore (cntc)";
    case PreviewKind::Video: return L"Video (Bink)";
    case PreviewKind::Cinematic: return L"Cinematic (CINP)";
    case PreviewKind::StarField: return L"Star field (STAR)";
    default: break;
    }
    return L"Binary";
}

} // namespace

HWND create(HWND parent, HINSTANCE instance, int control_id) {
    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0,
                                 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(control_id)), instance,
                                 nullptr);
    if (edit != nullptr) {
        static HFONT font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                         FIXED_PITCH | FF_MODERN, L"Consolas");
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(edit, EM_SETLIMITTEXT, 0, 0); // lift the default edit-control text cap
        SetWindowLongPtrW(edit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new State()));
    }
    return edit;
}

void show_dat_info(HWND panel, const Gw2Dat& data_gw2) {
    State* state = get_state(panel);
    if (state == nullptr) {
        return;
    }

    wchar_t buf[2048];
    swprintf(buf, 2048,
             L"=== Archive ===\r\n"
             L"File: %hs\r\n"
             L"Size: %llu bytes\r\n"
             L"Version: %u\r\n"
             L"Header size: %u bytes\r\n"
             L"Chunk size: %u bytes\r\n"
             L"MFT offset: 0x%llX\r\n"
             L"MFT size: %u bytes\r\n"
             L"MFT entries: %zu\r\n"
             L"Assets (base ids): %zu\r\n"
             L"File ids: %zu\r\n",
             data_gw2.file_info.file_path.c_str(), static_cast<unsigned long long>(data_gw2.file_info.file_size),
             static_cast<unsigned>(data_gw2.dat_header.version), data_gw2.dat_header.header_size,
             data_gw2.dat_header.chunk_size, static_cast<unsigned long long>(data_gw2.dat_header.mft_offset),
             data_gw2.dat_header.mft_size, data_gw2.mft_data_list.size(), data_gw2.mft_base_id_data_list.size(),
             data_gw2.mft_file_id_data_list.size());

    state->dat_info = buf;
    set_panel_text(panel, L"");
}

void show_entry_info(HWND panel, const Gw2Dat& data_gw2, uint32_t mft_index, const ExtractedEntry& entry,
                     const std::wstring& extra) {
    if (mft_index >= data_gw2.mft_data_list.size()) {
        return;
    }
    const MftData& mft = data_gw2.mft_data_list[mft_index];

    const wchar_t* kind_name = detected_type(entry.kind);

    wchar_t buf[1024];
    int written = swprintf(buf, 1024,
                            L"\r\n=== Selected Entry ===\r\n"
                            L"MFT index: %u\r\n"
                            L"Detected type: %ls\r\n"
                            L"Offset: 0x%llX\r\n"
                            L"Stored size: %u bytes\r\n"
                            L"Compression flag: %u\r\n"
                            L"Entry flag: %u\r\n"
                            L"Counter: %u\r\n"
                            L"CRC32C: 0x%08X\r\n"
                            L"Compressed (before) bytes: %zu\r\n"
                            L"Decompressed (after) bytes: %zu\r\n",
                            mft_index, kind_name, static_cast<unsigned long long>(mft.offset), mft.size,
                            mft.compression_flag, mft.entry_flag, mft.counter, mft.crc, entry.compressed.size(),
                            entry.decompressed.size());

    std::wstring text(buf, static_cast<size_t>(written > 0 ? written : 0));

    if (!entry.damage.empty())
        text += L"Damaged: " + std::wstring(entry.damage.begin(), entry.damage.end()) + L"\r\n";   // ASCII

    append_video_info(text, entry);

    // Pre-computed truth from the gw2index DB (baseId == mft_index + 1), when an
    // index is open: the DECOMPRESSED size and verified compression state are known
    // without decompressing anything, and they also cover entries whose preview
    // failed to build (where entry.decompressed is empty).
    std::wstring texture;
    if (castlemist::db::is_open()) {
        castlemist::db::EntryInfo ie = castlemist::db::lookup(mft_index + 1);
        if (ie.found) {
            if (ie.type == "texture") texture = texture_summary(mft_index + 1, ie.magic);
            wchar_t ib[512];
            std::wstring ty(ie.type.begin(), ie.type.end());
            std::wstring co(ie.container.begin(), ie.container.end());
            swprintf(ib, 512,
                     L"\r\n--- Index (gw2index DB) ---\r\n"
                     L"Indexed type: %ls%ls%ls\r\n"
                     L"On-disk size: %lld bytes\r\n"
                     L"Stripped (no CRC): %lld bytes\r\n"
                     L"Uncompressed size: %lld bytes\r\n"
                     L"Compression: flag %d, actually compressed: %ls\r\n",
                     ty.empty() ? L"?" : ty.c_str(),
                     co.empty() ? L"" : L" / ", co.c_str(),
                     ie.size, ie.size_stripped, ie.size_final,
                     ie.comp_flag, ie.actually_compressed ? L"yes" : L"NO (mis-flagged)");
            text += ib;
            if (!ie.chunks.empty()) {
                text += L"Chunks: ";
                for (size_t i = 0; i < ie.chunks.size(); ++i) {
                    if (i) text += L", ";
                    text += std::wstring(ie.chunks[i].begin(), ie.chunks[i].end());
                }
                text += L"\r\n";
            }
            if (!ie.error.empty())
                text += L"Index error: " + std::wstring(ie.error.begin(), ie.error.end()) + L"\r\n";
        }
    }

    if (entry.kind == PreviewKind::Image) {
        append_image_info(text, entry);
    } else if (entry.kind == PreviewKind::Model) {
        append_model_info(text, entry);
    } else if (entry.kind == PreviewKind::Map) {
        text += L"\r\n--- Map ---\r\n";
        text += L"The preview shows the map's world_summary. Open it with " + castlemist::ui::shell::menu_place_w("tools.map-window") +
                L"; export it with File > Export World (Map)...\r\n";
    } else if (entry.kind == PreviewKind::StarField) {
        text += castlemist::ui::stars::info_text(entry.star_field.field, entry.star_field.atlas_status);
        if (entry.star_field.field.ok())
            text += L"Hover a star for its details. Open atlas (preview toolbar) opens the atlas entry; "
                    L"Export CSV... writes every star; gw2dat_cli star-field dumps them as JSON.\r\n";
    }

    if (texture.empty() && entry.kind == PreviewKind::Image && entry.decompressed.size() >= 4 &&
        (entry.decompressed[0] == 'A' || entry.decompressed[0] == 'C') && entry.decompressed[1] == 'T') {
        texture = L"=== Texture metadata ===\r\nOpen the matching index DB to see mip levels.\r\n\r\n";
    }
    text += extra;
    set_panel_text(panel, text, texture);
}

// The format's facts go under the heading there is: an archive entry's "--- Image ---"
// (and the blank line before it) would make a section of their own.
static void append_facts(std::wstring& text, const ExtractedEntry& entry) {
    std::wstring facts;
    append_video_info(facts, entry);
    if (entry.kind == PreviewKind::Image) append_image_info(facts, entry);
    else if (entry.kind == PreviewKind::Model) append_model_info(facts, entry);
    size_t at = 0;
    while (at < facts.size()) {
        size_t nl = facts.find(L'\n', at);
        if (nl == std::wstring::npos) nl = facts.size() - 1;
        std::wstring line = facts.substr(at, nl + 1 - at);
        at = nl + 1;
        std::wstring bare = line;
        while (!bare.empty() && (bare.back() == L'\n' || bare.back() == L'\r')) bare.pop_back();
        const bool heading = bare.size() > 6 && bare.compare(0, 3, L"---") == 0 &&
                             bare.compare(bare.size() - 3, 3, L"---") == 0;
        if (bare.empty() || heading) continue;
        text += line;
    }
}

void show_loose_info(HWND panel, const ExtractedEntry& entry, const std::wstring& path, uint64_t file_bytes) {
    if (get_state(panel) == nullptr) return;
    // Only what the file itself says: no archive header, MFT fields, index row or
    // texture metadata, which belong to archive entries.
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    std::wstring text = L"=== Loose file ===\r\n";
    text += L"File: " + name + L"\r\n";
    text += L"Path: " + path + L"\r\n";
    text += L"Size: " + std::to_wstring(file_bytes) + L" bytes\r\n";
    text += std::wstring(L"Detected type: ") + detected_type(entry.kind) + L"\r\n";
    if (entry.decompressed.size() != file_bytes)
        text += L"Decompressed bytes: " + std::to_wstring(entry.decompressed.size()) + L"\r\n";
    append_facts(text, entry);
    SetWindowTextW(panel, text.c_str());
}

void show_made_info(HWND panel, const ExtractedEntry& entry, const std::wstring& title, const std::wstring& note) {
    if (get_state(panel) == nullptr) return;
    std::wstring text = L"=== Made by Castlemist ===\r\n";
    text += L"Name: " + title + L"\r\n";
    text += L"What: " + note + L"\r\n";
    append_facts(text, entry);
    SetWindowTextW(panel, text.c_str());
}

} // namespace castlemist::info
