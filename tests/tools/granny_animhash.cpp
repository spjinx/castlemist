/// @file
/// @brief cm_granny_animhash: the Granny decoder's real-data equivalence harness.
///
///     cm_granny_animhash --dat <Gw2.dat> --template <gw2_packfile.json>
///                        (--ids <file> | [--offset N] [--count N] [--step N])
///
/// Decodes every Granny clip of every MODL listed (MFT indices, the archive's
/// row numbers) and prints one JSON line per clip:
///   {"index","clip","ptrSize","bytes","status","valid","hash","decoded","inRange",
///    "edge","wide","nonFiniteInRange","nonFiniteEdge","usage",["error"]}
/// then a summary line with clip counts, the largest blob and the largest budget
/// use (granny::Usage) per pointer width. "hash" is the value the old
/// `gw2dat_cli animhash` printed, so JSONL written before this harness moved
/// still compares; the split hashes are described in animhash.h.
///
/// Development tooling, built with the tests and never shipped (decision N5:
/// gw2dat_cli carries no product logic of its own). Arguments are checked before
/// the archive is opened: --step 0, an unreadable or malformed --ids file, or a
/// number that is not a plain decimal is an error, never an empty scan.

#include "animhash.h"

#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace {

using nlohmann::json;
namespace ah = castlemist::animhash;
namespace gr = castlemist::granny;

int usage(const std::string& why) {
    std::fprintf(stderr, "cm_granny_animhash: %s\n"
                         "usage: cm_granny_animhash --dat <Gw2.dat> --template <packfile.json> "
                         "(--ids <file> | [--offset N] [--count N] [--step N])\n", why.c_str());
    return 2;
}

std::vector<uint8_t> decompress(const std::vector<uint8_t>& raw, uint16_t flag) {
    std::vector<uint8_t> s = castlemist::cmp::strip_crc32(std::span<const uint8_t>(raw));
    if (flag == 0) return s;
    if (s.size() < 8) throw std::runtime_error("entry too small for a Method0 header");
    const uint32_t size = (uint32_t)s[4] | ((uint32_t)s[5] << 8) | ((uint32_t)s[6] << 16) | ((uint32_t)s[7] << 24);
    return castlemist::cmp::decompress_method0(std::span<const uint8_t>(s).subspan(8), size);
}

} // namespace

int main(int argc, char** argv) {
    std::map<std::string, std::string> args;
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        if (k.rfind("--", 0) != 0 || i + 1 >= argc) return usage("expected --key value pairs, got \"" + k + "\"");
        args[k.substr(2)] = argv[++i];
    }
    for (const auto& [k, v] : args)
        if (k != "dat" && k != "template" && k != "ids" && k != "offset" && k != "count" && k != "step")
            return usage("unknown option --" + k);
    if (!args.count("dat") || !args.count("template")) return usage("--dat and --template are required");

    // Everything about which rows to read is settled before the archive opens.
    std::vector<uint64_t> ids;
    ah::Range range;
    const bool useIds = args.count("ids") != 0;
    if (useIds) {
        if (args.count("offset") || args.count("count") || args.count("step"))
            return usage("--ids does not combine with --offset/--count/--step");
        std::ifstream in(args["ids"], std::ios::binary);
        if (!in) return usage("cannot read --ids file \"" + args["ids"] + "\"");
        std::string err;
        if (!ah::readIds(in, ids, err)) return usage("--ids \"" + args["ids"] + "\": " + err);
    } else {
        for (auto [key, field] : {std::pair{"offset", &range.offset}, std::pair{"count", &range.count},
                                  std::pair{"step", &range.step}})
            if (args.count(key) && !ah::parseU64(args[key], *field))
                return usage(std::string("--") + key + " \"" + args[key] + "\" is not a plain unsigned decimal");
        std::string err;
        if (!ah::checkRange(range, err)) return usage(err);
    }

    Gw2Dat dat;
    try { load_dat_file(dat, args["dat"]); }
    catch (const std::exception& e) { return usage(std::string("cannot load --dat: ") + e.what()); }
    json tpl;
    {
        std::ifstream t(args["template"], std::ios::binary);
        if (!t) return usage("cannot open --template");
        try { t >> tpl; } catch (const std::exception& e) { return usage(std::string("--template JSON: ") + e.what()); }
    }

    struct Max { uint64_t bytes = 0, tracks = 0, samples = 0, strings = 0, work = 0; };
    std::map<int, Max> maxByWidth;
    std::map<std::string, uint64_t> statusCount;
    uint64_t scanned = 0, modl = 0, clips = 0, missing = 0, wideCurves = 0;
    ah::Fnv all;

    auto visit = [&](uint64_t idx) {
        if (idx >= dat.mft_data_list.size()) { ++missing; return; }
        const MftData& e = dat.mft_data_list[idx];
        if (e.size == 0) return;
        std::vector<uint8_t> data;
        try { data = decompress(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag); }
        catch (...) { return; }
        ++scanned;
        if (data.size() < 16 || data[0] != 'P' || data[1] != 'F' || std::memcmp(&data[8], "MODL", 4) != 0) return;
        ++modl;
        castlemist::model::Model m;
        try { m = castlemist::model::Extractor(data, tpl).extract(); } catch (...) { return; }
        for (size_t ci = 0; ci < m.anim.clips.size(); ++ci) {
            const castlemist::model::AnimClip& c = m.anim.clips[ci];
            if (c.rawGranny.empty()) continue;
            ++clips;
            const gr::Anim an = gr::parse(c.rawGranny.data(), c.rawGranny.size(), c.ptrSize);
            const ah::ClipHashes h = ah::hashClip(an);
            all.u(h.legacy);
            wideCurves += h.wideCurves;
            ++statusCount[gr::statusName(an.status)];
            Max& mx = maxByWidth[c.ptrSize];
            mx.bytes = std::max<uint64_t>(mx.bytes, c.rawGranny.size());
            if (an.status == gr::Status::Ok) {
                mx.tracks = std::max(mx.tracks, an.usage.tracks);
                mx.samples = std::max(mx.samples, an.usage.samples);
                mx.strings = std::max(mx.strings, an.usage.stringBytes);
                mx.work = std::max(mx.work, an.usage.work);
            }
            json line = {{"index", idx}, {"clip", ci}, {"ptrSize", c.ptrSize}, {"bytes", c.rawGranny.size()},
                         {"status", gr::statusName(an.status)}, {"valid", an.valid}, {"hash", h.legacy},
                         {"decoded", h.decoded}, {"inRange", h.inRange}, {"edge", h.edge}, {"wide", h.wide},
                         {"nonFiniteInRange", h.nonFiniteInRange}, {"nonFiniteEdge", h.nonFiniteEdge},
                         {"usage", {{"tracks", an.usage.tracks}, {"samples", an.usage.samples},
                                    {"strings", an.usage.stringBytes}, {"work", an.usage.work}}}};
            if (!an.error.empty()) line["error"] = an.error;
            std::printf("%s\n", line.dump().c_str());
        }
    };
    if (useIds) for (uint64_t idx : ids) visit(idx);
    else ah::forEachRow(range, dat.mft_data_list.size(), visit);

    json widths = json::object();
    for (const auto& [w, m] : maxByWidth)
        widths[std::to_string(w)] = {{"maxBytes", m.bytes}, {"maxTracks", m.tracks}, {"maxSamples", m.samples},
                                     {"maxStringBytes", m.strings}, {"maxWork", m.work}};
    json status = json::object();
    for (const auto& [s, n] : statusCount) status[s] = n;
    const gr::Limits lim;
    std::printf("%s\n", json{{"summary", true}, {"scanned", scanned}, {"modl", modl}, {"clips", clips},
                             {"rowsPastEnd", missing}, {"status", status}, {"combined", all.h},
                             {"wideCurves", wideCurves}, {"byPtrSize", widths},
                             {"limits", {{"tracks", lim.tracks}, {"samples", lim.samples},
                                         {"stringBytes", lim.stringBytes}, {"work", lim.work}}}}.dump().c_str());
    return 0;
}
