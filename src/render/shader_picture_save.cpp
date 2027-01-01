/// @file
/// @brief Pictures of shaders written into a folder (castlemist/render/shader_picture.h).

#include <string>
#include <system_error>

#include "castlemist/core/write_atomic.h"
#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/render/shader_picture.h"

namespace castlemist::render {

std::string shader_picture_partner_line(const extract::ExeShaders& all, uint32_t shader, const ShaderPicture& picture) {
    if (shader >= all.shaders.size()) return {};
    std::string out;
    if (picture.partner >= 0 && size_t(picture.partner) < all.shaders.size()) {
        const extract::ExeShader& p = all.shaders[size_t(picture.partner)];
        out = (all.shaders[shader].kind == extract::ExeShaderKind::Vertex ? "Goes with " : "Drawn with ") +
              std::string(extract::exe_shader_kind_name(p.kind)) + " shader " + p.id;
    }
    if (!picture.pass.empty()) out += (out.empty() ? "Pass \"" : ", pass \"") + picture.pass + "\"";
    return out.empty() ? out : out + ".";
}

bool save_shader_picture(const ShaderPicture& picture, const std::filesystem::path& file, std::string& why) {
    if (picture.rgba.empty()) {
        why = "there is no picture";
        return false;
    }
    const auto png = exportgltf::encode_png_bytes(picture.size, picture.size, 4, picture.rgba.data());
    return core::write_atomic(file, png.data(), png.size(), why);
}

ShaderPictureSave save_shader_pictures(ShaderPainter& painter, const extract::ExeShaders& all, const std::vector<uint32_t>& which, int size,
                                       const std::filesystem::path& folder, const std::function<bool(size_t)>& step) {
    ShaderPictureSave r;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        r.error = "The folder could not be made.";
        return r;
    }
    const auto write = [&](const std::string& name, const void* data, size_t bytes) {
        std::string why;
        if (core::write_atomic(folder / name, data, bytes, why)) return true;
        r.error = name + " could not be saved: " + why;
        return false;
    };
    std::string table = "id\tkind\tlikely use\tdrawn with\tpass\tshape\tshows\tof\tpixels not flat\tpixels drawn\tnote\n";
    size_t done = 0;
    for (const uint32_t i : which) {
        if (i >= all.shaders.size()) continue;
        const extract::ExeShader& s = all.shaders[i];
        ShaderPictureAsk ask;
        ask.shader = i;
        ask.size = size;
        ask.seconds = 0.4;
        const ShaderPicture p = painter.paint(all, ask);
        r.restarts = painter.restarts();
        ++r.kinds[size_t(s.kind)][size_t(p.kind)];
        if (!p.rgba.empty()) {
            const std::string name = extract::exe_shader_file_name(s) + ".png";
            std::string why;
            if (!save_shader_picture(p, folder / name, why)) {
                r.error = name + " could not be saved: " + why;
                return r;
            }
            ++r.pictures;
        }
        table += s.id + "\t" + extract::exe_shader_kind_name(s.kind) + "\t" + extract::exe_shader_use(s) + "\t" +
                 (p.partner >= 0 ? all.shaders[size_t(p.partner)].id : "") + "\t" + p.pass + "\t" + standin_shape_name(p.shape) + "\t" +
                 p.view + "\t" + shader_picture_kind_name(p.kind) + "\t" + std::to_string(p.varied) + "\t" + std::to_string(p.drawn) + "\t" + p.note + "\n";
        if (step && !step(++done)) {
            r.error = "Stopped.";
            return r;
        }
    }
    write("pictures.txt", table.data(), table.size());
    return r;
}

} // namespace castlemist::render
