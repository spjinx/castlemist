// dxbc_slice.hpp -- dataflow slicer over the dxbc_ir.hpp instruction list.
//
// Builds a per-component expression DAG for a decoded SM4/SM5 program:
//   * leaves are Tex(slot, channel, coords), CB(cb, byte offset) -> a bgfx uniform by
//     the caller's table, In(v#, component) -> an ISGN semantic, Lit(bits), and a few
//     opaque kinds (Other, Undef, Icb, IdxTemp);
//   * straight-line code is exact (a `mov` without modifiers or _sat passes its source
//     node through, so identity tests work); if/else and loops are taken as the UNION
//     of their branches through Phi nodes, and a loop is flagged;
//   * sinks are the o# components at the end of the program and every `discard`
//     (its condition, plus the conditions of the ifs around it as guards).
// Queries: leaves of a node, affine "curves" of a single leaf (sat(2a-1), sat(2a),
// sat(2a)-0.5, ...), lerp-by detection, discard thresholds, and a bounded
// sum-of-products expansion of an output for the lit / unlit addend split.
//
// Nothing here knows GW2 names; the recipe layer (extract/shader_recipe) classifies
// leaves (lighting / fog / material / vertex colour) through the uniform table and
// the AMAT sampler bindings.
#pragma once

#include "castlemist/native/dxbc_ir.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace castlemist::dxbc {

enum class NodeKind : uint8_t { Lit, Tex, CB, In, Other, Undef, Icb, IdxTemp, Op, Phi };

/// Pseudo-opcodes for source modifiers (Op nodes).
constexpr uint32_t kPseudoNeg = 0x1000;
constexpr uint32_t kPseudoAbs = 0x1001;

struct Node {
    NodeKind kind = NodeKind::Undef;
    uint32_t op = 0;          ///< Op: opcode or kPseudo*; Phi: 1 = from a loop
    bool sat = false;         ///< result is saturated
    std::vector<int> kids;    ///< Op operands; Phi: {cond, a, b}; Icb / IdxTemp / relative CB: index (+ written values)
    std::vector<int> coords;  ///< Tex: coordinate nodes, then lod / bias / derivative / compare / offset nodes
    uint8_t coordCount = 0;   ///< Tex: how many of `coords` are texture coordinates
    uint32_t a = 0, b = 0;    ///< Lit: bits / -; Tex: slot / channel; CB: cb / byte offset; In: reg / comp; Other: operand type
    int instr = -1;           ///< index into Program::code that created it
    bool relative = false;    ///< CB / Icb / IdxTemp read through a register index
    bool approximate = false; ///< Op: component dependencies could not be resolved

    float litf() const { float f; std::memcpy(&f, &a, 4); return f; }
};

struct DiscardSink {
    int instr = -1;
    int cond = -1;
    bool testNonZero = true;
    std::vector<int> guards;  ///< enclosing if conditions (node ids)
};

/// One stage of an affine curve of a leaf: v' = m * v + b, then saturate if `sat`.
struct CurveStage { double m = 1, b = 0; bool sat = false; };
struct Curve { int leaf = -1; std::vector<CurveStage> stages; };

/// A sum-of-products term of an output component.
struct Term { int sign = 1; std::vector<int> factors; bool capped = false; };

class Slice {
public:
    std::vector<Node> nodes;
    std::map<uint32_t, int> outputs;   ///< key reg*4+comp -> final node
    std::vector<DiscardSink> discards;
    std::vector<std::string> unhandled;    ///< things that limit the slice (call, side effects)
    std::vector<std::string> approximated; ///< ops modelled as "all sources" (exactness lost, leaves kept)
    bool hasLoop = false, hasSwitch = false, relativeCb = false, relativeTemp = false;
    const Program* prog = nullptr;

    explicit Slice(const Program& p) { build(p); }

    int output(uint32_t reg, int comp) const {
        auto it = outputs.find(reg * 4 + uint32_t(comp));
        return it == outputs.end() ? -1 : it->second;
    }

    // ---- leaves --------------------------------------------------------------
    /// Leaves reachable from `n`. `intoCoords`: also the leaves of texture coordinates.
    void leaves(int n, std::vector<int>& out, bool intoCoords = false) const {
        std::vector<char> seen(nodes.size(), 0);
        leavesRec(n, out, intoCoords, seen);
    }
    std::vector<int> leaves(int n, bool intoCoords = false) const {
        std::vector<int> v;
        if (n >= 0) leaves(n, v, intoCoords);
        return v;
    }
    /// Every opcode reachable from `n` (not into coords).
    void opsUnder(int n, std::set<uint32_t>& out) const {
        std::vector<char> seen(nodes.size(), 0);
        opsRec(n, out, seen);
    }
    bool isLeaf(int n) const {
        const NodeKind k = nodes[size_t(n)].kind;
        return k != NodeKind::Op && k != NodeKind::Phi;
    }
    bool isConst(int n) const { return nodes[size_t(n)].kind == NodeKind::Lit; }

    // ---- curves ----------------------------------------------------------------
    /// The affine curve of a single non-constant leaf that `n` computes, if any.
    const std::optional<Curve>& curve(int n) {
        if (curveMemo_.size() != nodes.size()) { curveMemo_.assign(nodes.size(), std::nullopt); curveDone_.assign(nodes.size(), 0); }
        if (!curveDone_[size_t(n)]) { curveDone_[size_t(n)] = 1; curveMemo_[size_t(n)] = computeCurve(n); }
        return curveMemo_[size_t(n)];
    }
    /// Constant value of a node, when it folds to one.
    std::optional<double> constant(int n) const {
        const Node& x = nodes[size_t(n)];
        if (x.kind == NodeKind::Lit) return double(x.litf());
        if (x.kind != NodeKind::Op) return std::nullopt;
        std::vector<double> v;
        for (int k : x.kids) { auto c = constant(k); if (!c) return std::nullopt; v.push_back(*c); }
        double r;
        switch (x.op) {
        case kPseudoNeg: r = -v[0]; break;
        case kPseudoAbs: r = std::fabs(v[0]); break;
        case kAdd: r = v[0] + v[1]; break;
        case kMul: r = v[0] * v[1]; break;
        case kMad: r = v[0] * v[1] + v[2]; break;
        case kMov: r = v[0]; break;
        default: return std::nullopt;
        }
        if (x.sat) r = std::min(1.0, std::max(0.0, r));
        return r;
    }

    /// Readable spelling of a curve with the leaf written `a`: "sat(2a-1)", "sat(2a)-0.5".
    static std::string curveString(const Curve& c, const char* var = "a") {
        std::string s = var;
        auto num = [](double v) {
            char b[32];
            std::snprintf(b, sizeof b, "%.4g", v);
            return std::string(b);
        };
        for (const CurveStage& st : c.stages) {
            std::string t;
            const bool simple = s.size() == 1;
            if (std::fabs(st.m - 1) > 1e-6) {
                if (std::fabs(st.m + 1) < 1e-6) t = "-" + (simple ? s : "(" + s + ")");
                else t = num(st.m) + (simple ? s : "(" + s + ")");
            } else {
                t = s;
            }
            if (std::fabs(st.b) > 1e-6) t += (st.b > 0 ? "+" : "") + num(st.b);
            s = st.sat ? "sat(" + t + ")" : t;
        }
        return s;
    }

    // ---- expansion -----------------------------------------------------------
    /// Sum-of-products expansion of `n`, through add / neg / mul / mad / dp# / mov / Phi
    /// (a Phi contributes the terms of both branches). A product that would pass
    /// `budget` terms stays one factor and the term is marked `capped`. `keepWhole`
    /// (optional) names nodes to keep as one factor without expanding them (the
    /// recipe keeps a subtree whole when its leaves are all of one class).
    std::vector<Term> expand(int n, size_t budget = 256, const std::function<bool(int)>& keepWhole = {}) const {
        std::vector<Term> t;
        expandRec(n, t, budget, 0, keepWhole);
        return t;
    }

    /// Is `f` a factor of `n` through a mul / mad-product chain (no sums crossed)?
    bool isFactor(int n, int f, int depth = 0) const {
        if (n == f) return true;
        if (n < 0 || depth > 64) return false;
        const Node& x = nodes[size_t(n)];
        if (x.kind != NodeKind::Op) return false;
        if (x.op == kMul) return isFactor(x.kids[0], f, depth + 1) || isFactor(x.kids[1], f, depth + 1);
        if (x.op == kMov) return isFactor(x.kids[0], f, depth + 1);
        return false;
    }

    /// Children that consume `n` (as an operand; `coordUsers` for texture coordinates).
    const std::vector<std::vector<int>>& users() {
        if (users_.size() != nodes.size()) {
            users_.assign(nodes.size(), {});
            coordUsers_.assign(nodes.size(), {});
            for (size_t i = 0; i < nodes.size(); ++i) {
                for (int k : nodes[i].kids) users_[size_t(k)].push_back(int(i));
                for (int k : nodes[i].coords) coordUsers_[size_t(k)].push_back(int(i));
            }
        }
        return users_;
    }
    const std::vector<std::vector<int>>& coordUsers() { users(); return coordUsers_; }

    /// Short pretty-print of an expression (depth-limited).
    std::string expr(int n, int depth = 6) const {
        if (n < 0) return "?";
        const Node& x = nodes[size_t(n)];
        char b[64];
        switch (x.kind) {
        case NodeKind::Lit: std::snprintf(b, sizeof b, "%.4g", double(x.litf())); return b;
        case NodeKind::Tex: std::snprintf(b, sizeof b, "t%u.%c", x.a, "xyzw"[x.b & 3]); return b;
        case NodeKind::CB: std::snprintf(b, sizeof b, "cb%u[%u].%c%s", x.a, x.b / 16, "xyzw"[(x.b / 4) & 3], x.relative ? "[rel]" : ""); return b;
        case NodeKind::In: std::snprintf(b, sizeof b, "v%u.%c", x.a, "xyzw"[x.b & 3]); return b;
        case NodeKind::Undef: return "undef";
        case NodeKind::Other: return "other";
        case NodeKind::Icb: return "icb[..]";
        case NodeKind::IdxTemp: return "x[..]";
        default: break;
        }
        if (depth <= 0) return "...";
        std::string s;
        if (x.kind == NodeKind::Phi) s = x.op ? "loop(" : "phi(";
        else if (x.op == kPseudoNeg) s = "-(";
        else if (x.op == kPseudoAbs) s = "abs(";
        else { const char* nm = opcodeName(x.op); s = std::string(nm ? nm : "?") + "("; }
        for (size_t i = 0; i < x.kids.size(); ++i) s += (i ? "," : "") + expr(x.kids[i], depth - 1);
        s += ")";
        return x.sat ? "sat(" + s + ")" : s;
    }

private:
    std::vector<std::optional<Curve>> curveMemo_;
    std::vector<char> curveDone_;
    std::vector<std::vector<int>> users_, coordUsers_;
    std::map<uint64_t, int> leafMemo_;

    struct State {
        std::unordered_map<uint32_t, int> temps, outs;
        std::map<uint32_t, std::vector<int>> idx;  // indexable temp -> values written
    };
    struct Frame { int kind = 0; int cond = -1; State before, thenState; bool inElse = false; std::vector<State> cases; };

    int add(Node n) { nodes.push_back(std::move(n)); return int(nodes.size()) - 1; }
    int leaf(NodeKind k, uint32_t a, uint32_t b, int instr = -1) {
        const uint64_t key = (uint64_t(k) << 56) ^ (uint64_t(a) << 28) ^ b;
        auto it = leafMemo_.find(key);
        if (it != leafMemo_.end()) return it->second;
        Node n; n.kind = k; n.a = a; n.b = b; n.instr = instr;
        const int id = add(std::move(n));
        leafMemo_[key] = id;
        return id;
    }
    int lit(uint32_t bits) { return leaf(NodeKind::Lit, bits, 0); }
    int op(uint32_t opc, std::vector<int> kids, bool sat = false, int instr = -1) {
        Node n; n.kind = NodeKind::Op; n.op = opc; n.kids = std::move(kids); n.sat = sat; n.instr = instr;
        return add(std::move(n));
    }

    static uint32_t srcComp(const Operand& o, int c) {
        if (o.numComponents != 4) return 0;
        if (o.selMode == 0) return uint32_t(c);
        return o.swz[size_t(c)];
    }
    static std::vector<int> dstComps(const Operand& d) {
        std::vector<int> v;
        if (d.numComponents == 4 && d.selMode == 0) { for (int c = 0; c < 4; ++c) if ((d.mask >> c) & 1) v.push_back(c); }
        else v.push_back(0);
        return v;
    }

    int readIndex(const Operand& o, int k, State& st, int instr) {
        if (o.rel[size_t(k)] < 0) return -1;
        const Operand& r = o.relative[size_t(o.rel[size_t(k)])];
        return read(r, 0, st, instr);
    }

    /// Node of source operand `o` for destination component `c`.
    int read(const Operand& o, int c, State& st, int instr) {
        const uint32_t comp = srcComp(o, c);
        int n = -1;
        switch (o.type) {
        case kOpImm32: n = lit(o.numComponents == 4 ? o.imm[comp] : o.imm[0]); break;
        case kOpTemp: {
            if (o.rel[0] >= 0) { relativeTemp = true; n = leaf(NodeKind::Undef, 0, 0); break; }
            auto it = st.temps.find(o.reg() * 4 + comp);
            n = it == st.temps.end() ? leaf(NodeKind::Undef, 0, 0) : it->second;
            break;
        }
        case kOpInput:
            if (o.rel[0] >= 0) { relativeTemp = true; }
            n = leaf(NodeKind::In, o.reg(), comp);
            break;
        case kOpConstantBuffer: {
            const uint32_t cb = uint32_t(o.idx[0]);
            const uint32_t elem = uint32_t(o.idx[1]);
            if (o.rel[1] >= 0 || o.rel[0] >= 0) {
                relativeCb = true;
                Node x; x.kind = NodeKind::CB; x.a = cb; x.b = elem * 16 + comp * 4; x.relative = true; x.instr = instr;
                const int idx = readIndex(o, o.rel[1] >= 0 ? 1 : 0, st, instr);
                if (idx >= 0) x.kids.push_back(idx);
                n = add(std::move(x));
            } else {
                n = leaf(NodeKind::CB, cb, elem * 16 + comp * 4);
            }
            break;
        }
        case kOpImmConstantBuffer: {
            Node x; x.kind = NodeKind::Icb; x.a = uint32_t(o.idx[0]); x.b = comp; x.instr = instr;
            x.relative = o.rel[0] >= 0;
            const int idx = readIndex(o, 0, st, instr);
            if (idx >= 0) x.kids.push_back(idx);
            n = add(std::move(x));
            break;
        }
        case kOpIndexableTemp: {
            Node x; x.kind = NodeKind::IdxTemp; x.a = o.reg(); x.b = comp; x.instr = instr; x.relative = o.rel[1] >= 0;
            const int idx = readIndex(o, 1, st, instr);
            if (idx >= 0) x.kids.push_back(idx);
            auto it = st.idx.find(o.reg() * 4 + comp);
            if (it != st.idx.end()) x.kids.insert(x.kids.end(), it->second.begin(), it->second.end());
            n = add(std::move(x));
            break;
        }
        default:
            n = leaf(NodeKind::Other, o.type, comp);
            break;
        }
        if (o.modifier == 2 || o.modifier == 3) n = op(kPseudoAbs, {n}, false, instr);
        if (o.modifier == 1 || o.modifier == 3) n = op(kPseudoNeg, {n}, false, instr);
        return n;
    }

    void write(const Operand& d, int c, int node, State& st) {
        if (d.type == kOpTemp) st.temps[d.reg() * 4 + uint32_t(c)] = node;
        else if (d.type == kOpOutput) st.outs[d.reg() * 4 + uint32_t(c)] = node;
        else if (d.type == kOpOutputDepth) st.outs[0xfff0u + uint32_t(c)] = node;
        else if (d.type == kOpIndexableTemp) st.idx[d.reg() * 4 + uint32_t(c)].push_back(node);
        // null and anything else: discarded
    }

    static State mergeStates(Slice& s, const State& a, const State& b, int cond, bool loop) {
        State m;
        auto mergeMap = [&](const std::unordered_map<uint32_t, int>& x, const std::unordered_map<uint32_t, int>& y,
                            std::unordered_map<uint32_t, int>& out) {
            std::set<uint32_t> keys;
            for (auto& kv : x) keys.insert(kv.first);
            for (auto& kv : y) keys.insert(kv.first);
            for (uint32_t k : keys) {
                auto ix = x.find(k), iy = y.find(k);
                const int nx = ix == x.end() ? s.leaf(NodeKind::Undef, 0, 0) : ix->second;
                const int ny = iy == y.end() ? s.leaf(NodeKind::Undef, 0, 0) : iy->second;
                if (nx == ny) { out[k] = nx; continue; }
                Node p; p.kind = NodeKind::Phi; p.op = loop ? 1 : 0; p.kids = {cond < 0 ? s.leaf(NodeKind::Undef, 0, 0) : cond, nx, ny};
                out[k] = s.add(std::move(p));
            }
        };
        mergeMap(a.temps, b.temps, m.temps);
        mergeMap(a.outs, b.outs, m.outs);
        m.idx = a.idx;
        for (auto& kv : b.idx) {
            auto& v = m.idx[kv.first];
            for (int x : kv.second) if (std::find(v.begin(), v.end(), x) == v.end()) v.push_back(x);
        }
        return m;
    }

    static int coordCount(uint32_t dim) {
        switch (dim) {
        case 1: case 2: return 1;            // buffer, 1d
        case 3: case 4: case 7: return 2;    // 2d, 2dms, 1darray
        case 5: case 6: case 8: case 9: return 3;  // 3d, cube, 2darray, 2dmsarray
        case 10: return 4;                   // cubearray
        default: return 4;
        }
    }

    void build(const Program& p) {
        prog = &p;
        State st;
        std::vector<Frame> frames;
        std::vector<int> guards;
        for (size_t i = 0; i < p.code.size(); ++i) {
            const Instruction& ins = p.code[i];
            if (ins.decl) continue;
            const int I = int(i);
            const uint32_t o = ins.opcode;
            const char* nm = opcodeName(o);
            auto note = [&](std::vector<std::string>& v, const std::string& s) {
                if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
            };
            // Source operand k, component c. decode() takes operands up to the instruction's length
            // but never checks how many the opcode needs, so malformed bytecode can arrive "complete"
            // with too few (a discard with no condition). A missing operand reads as an unresolved
            // input and is noted as unhandled, which makes textureDiscard answer Unknown -- never an
            // out-of-range index.
            auto src = [&](size_t k, int c) {
                if (k < ins.ops.size()) return read(ins.ops[k], c, st, I);
                note(unhandled, std::string("missing operand of ") + (nm ? nm : "?"));
                return leaf(NodeKind::Other, 0x300 + o, uint32_t(k), I);
            };
            switch (o) {
            case kNop: case kRet: case kRetc: case kBreak: case kBreakc: case kContinue: case kContinuec:
            case kLabel: case kSync:
                continue;
            case kCall: case kCallc: case kInterfaceCall:
                note(unhandled, std::string("subroutine ") + nm);
                continue;
            case kIf: {
                const int c = src(0, 0);
                Frame f; f.kind = 0; f.cond = c; f.before = st;
                frames.push_back(std::move(f));
                guards.push_back(c);
                continue;
            }
            case kElse:
                if (!frames.empty() && frames.back().kind == 0) {
                    frames.back().thenState = st;
                    frames.back().inElse = true;
                    st = frames.back().before;
                }
                continue;
            case kEndif:
                if (!frames.empty() && frames.back().kind == 0) {
                    Frame f = std::move(frames.back());
                    frames.pop_back();
                    if (!guards.empty()) guards.pop_back();
                    st = f.inElse ? mergeStates(*this, f.thenState, st, f.cond, false)
                                  : mergeStates(*this, st, f.before, f.cond, false);
                }
                continue;
            case kLoop: {
                hasLoop = true;
                Frame f; f.kind = 1; f.before = st;
                frames.push_back(std::move(f));
                continue;
            }
            case kEndloop:
                if (!frames.empty() && frames.back().kind == 1) {
                    Frame f = std::move(frames.back());
                    frames.pop_back();
                    st = mergeStates(*this, st, f.before, -1, true);
                }
                continue;
            case kSwitch: {
                hasSwitch = true;
                const int c = src(0, 0);
                Frame f; f.kind = 2; f.cond = c; f.before = st;
                frames.push_back(std::move(f));
                continue;
            }
            case kCase: case kDefault:
                if (!frames.empty() && frames.back().kind == 2) {
                    frames.back().cases.push_back(st);
                    st = frames.back().before;
                }
                continue;
            case kEndswitch:
                if (!frames.empty() && frames.back().kind == 2) {
                    Frame f = std::move(frames.back());
                    frames.pop_back();
                    State m = st;
                    for (const State& c : f.cases) m = mergeStates(*this, m, c, f.cond, false);
                    st = std::move(m);
                }
                continue;
            case kDiscard: {
                DiscardSink d;
                d.instr = I;
                d.cond = src(0, 0);
                d.testNonZero = ins.testNonZero;
                d.guards = guards;
                discards.push_back(std::move(d));
                continue;
            }
            default: break;
            }
            if (ins.ops.empty()) { note(approximated, nm ? nm : "?"); continue; }

            // ---- data instructions ----
            // An instruction reads every source component before it writes any: in
            // `mad r0.xy, r0.xxxx, ...` the y takes the OLD r0.x. So results wait here until all
            // of them are made.
            struct Result { const Operand* dst; int comp; int node; };
            std::vector<Result> results;
            auto writeResults = [&] { for (const Result& w : results) write(*w.dst, w.comp, w.node, st); };
            const bool isSamp = (o >= kSample && o <= kSampleB) || o == kGather4 || o == kGather4C ||
                                o == kGather4Po || o == kGather4PoC || o == kLd || o == kLdMs;
            if (isSamp) {
                const size_t resIdx = (o == kGather4Po || o == kGather4PoC) ? 3 : 2;
                if (ins.ops.size() <= resIdx) { note(approximated, nm); continue; }
                const Operand& res = ins.ops[resIdx];
                const uint32_t slot = res.reg();
                uint32_t dim = 3;
                if (const ResourceDecl* rd = p.resource(slot)) dim = rd->dim;
                if (ins.resourceDim > 0) dim = uint32_t(ins.resourceDim);
                std::vector<int> coords;
                const int nc = coordCount(dim);
                for (int c = 0; c < nc; ++c) coords.push_back(read(ins.ops[1], c, st, I));
                // offsets (gather4_po), lod / bias / derivatives / compare / sample index: every operand past the sampler
                for (size_t k = 1; k < ins.ops.size(); ++k) {
                    if (k == 1 || k == 0 || k == resIdx) continue;
                    const Operand& x = ins.ops[k];
                    if (x.type == kOpSampler || x.type == kOpResource) continue;
                    const int n4 = x.numComponents == 4 ? 4 : 1;
                    for (int c = 0; c < n4; ++c) coords.push_back(read(x, c, st, I));
                }
                const Operand& d = ins.ops[0];
                if (res.type != kOpResource || res.dims != 1 || res.isRelative()) {
                    note(unhandled, "unresolved resource index");
                    for (int c : dstComps(d))
                        write(d, c, leaf(NodeKind::Other, kOpResource, uint32_t(c), I), st);
                    continue;
                }
                for (int c : dstComps(d)) {
                    Node t; t.kind = NodeKind::Tex; t.a = slot; t.b = srcComp(res, c); t.coords = coords; t.instr = I;
                    t.coordCount = uint8_t(nc);
                    int n = add(std::move(t));
                    if (ins.saturate) n = op(kMov, {n}, true, I);
                    write(d, c, n, st);
                }
                continue;
            }
            if (o == kResinfo || o == kSampleInfo || o == kSamplePos || o == kBufinfo || o == kLod) {
                const Operand& d = ins.ops[0];
                for (int c : dstComps(d)) write(d, c, leaf(NodeKind::Other, 0x100 + o, uint32_t(c), I), st);
                continue;
            }
            if (o == kDp2 || o == kDp3 || o == kDp4) {
                const int n = o == kDp2 ? 2 : o == kDp3 ? 3 : 4;
                std::vector<int> kids;
                for (int k = 1; k <= 2; ++k)
                    for (int c = 0; c < n; ++c) kids.push_back(src(size_t(k), c));
                const int node = op(o, kids, ins.saturate, I);
                for (int c : dstComps(ins.ops[0])) write(ins.ops[0], c, node, st);
                continue;
            }
            if (o == kSincos || o == kUdiv || o == kImul || o == kUmul || o == kUaddc || o == kUsubb || o == kSwapc) {
                // two destinations, sources after them
                const size_t firstSrc = 2;
                for (size_t dd = 0; dd < 2 && dd < ins.ops.size(); ++dd) {
                    const Operand& d = ins.ops[dd];
                    if (d.type == kOpNull) continue;
                    for (int c : dstComps(d)) {
                        std::vector<int> kids;
                        for (size_t k = firstSrc; k < ins.ops.size(); ++k) kids.push_back(read(ins.ops[k], c, st, I));
                        results.push_back({&d, c, op(o | (uint32_t(dd) << 16), kids, ins.saturate, I)});
                    }
                }
                writeResults();
                continue;
            }
            if (o >= 163 && o <= 189) {  // UAV / raw / structured loads, stores and atomics
                note(unhandled, std::string("memory op ") + nm);
                const Operand& d = ins.ops[0];
                if (d.type == kOpTemp || d.type == kOpOutput)
                    for (int c : dstComps(d)) write(d, c, leaf(NodeKind::Other, 0x200 + o, uint32_t(c), I), st);
                continue;
            }
            // component-wise (every remaining arithmetic / logic / conversion opcode)
            const Operand& d = ins.ops[0];
            const bool componentWise = o <= kXor || (o >= kDerivRtxCoarse && o <= kDerivRtyFine) || o == kRcp ||
                                       (o >= kF32tof16 && o <= 141) || (o >= 203 && o <= 205);
            if (!componentWise) note(approximated, nm ? nm : "?");
            for (int c : dstComps(d)) {
                std::vector<int> kids;
                for (size_t k = 1; k < ins.ops.size(); ++k) {
                    if (componentWise) kids.push_back(read(ins.ops[k], c, st, I));
                    else for (int cc = 0; cc < 4; ++cc) kids.push_back(read(ins.ops[k], cc, st, I));
                }
                int node;
                if (o == kMov && !ins.saturate && kids.size() == 1) node = kids[0];  // copy propagation
                else {
                    node = op(o, kids, ins.saturate, I);
                    nodes[size_t(node)].approximate = !componentWise;
                }
                results.push_back({&d, c, node});
            }
            writeResults();
        }
        for (auto& kv : st.outs) outputs[kv.first] = kv.second;
    }

    void leavesRec(int n, std::vector<int>& out, bool intoCoords, std::vector<char>& seen) const {
        if (n < 0 || seen[size_t(n)]) return;
        seen[size_t(n)] = 1;
        const Node& x = nodes[size_t(n)];
        if (x.kind != NodeKind::Op && x.kind != NodeKind::Phi) {
            out.push_back(n);
            if (x.kind == NodeKind::Tex && intoCoords) for (int k : x.coords) leavesRec(k, out, intoCoords, seen);
            if (x.kind == NodeKind::IdxTemp || x.kind == NodeKind::Icb || x.kind == NodeKind::CB)
                for (int k : x.kids) leavesRec(k, out, intoCoords, seen);
            return;
        }
        for (int k : x.kids) leavesRec(k, out, intoCoords, seen);
    }
    void opsRec(int n, std::set<uint32_t>& out, std::vector<char>& seen) const {
        if (n < 0 || seen[size_t(n)]) return;
        seen[size_t(n)] = 1;
        const Node& x = nodes[size_t(n)];
        if (x.kind == NodeKind::Op) out.insert(x.op);
        for (int k : x.kids) opsRec(k, out, seen);
    }

    std::optional<Curve> computeCurve(int n) {
        const Node& x = nodes[size_t(n)];
        if (x.kind == NodeKind::Tex || x.kind == NodeKind::CB || x.kind == NodeKind::In) {
            Curve c; c.leaf = n; c.stages.push_back({1, 0, false});
            return c;
        }
        if (x.kind != NodeKind::Op) return std::nullopt;
        // find the single non-constant kid
        int var = -1;
        std::vector<std::optional<double>> k(x.kids.size());
        for (size_t i = 0; i < x.kids.size(); ++i) {
            k[i] = constant(x.kids[i]);
            if (!k[i]) { if (var >= 0 && x.kids[i] != x.kids[size_t(var)]) return std::nullopt; if (var < 0) var = int(i); }
        }
        if (var < 0) return std::nullopt;
        const std::optional<Curve>& in = curve(x.kids[size_t(var)]);
        if (!in) return std::nullopt;
        double m, b;
        int nVar = 0;
        for (size_t i = 0; i < x.kids.size(); ++i) if (x.kids[i] == x.kids[size_t(var)]) ++nVar;
        switch (x.op) {
        case kMov: m = 1; b = 0; break;
        case kPseudoNeg: m = -1; b = 0; break;
        case kAdd:
            if (nVar == 2) { m = 2; b = 0; }  // add(a, a)
            else { m = 1; b = *k[var == 0 ? 1 : 0]; }
            break;
        case kMul:
            if (nVar != 1) return std::nullopt;
            m = *k[var == 0 ? 1 : 0]; b = 0;
            break;
        case kMad:
            if (nVar != 1 || var == 2) return std::nullopt;
            m = *k[var == 0 ? 1 : 0]; b = *k[2];
            break;
        default: return std::nullopt;
        }
        Curve c = *in;
        CurveStage& last = c.stages.back();
        if (last.sat) c.stages.push_back({m, b, false});
        else { last.b = last.b * m + b; last.m *= m; }
        if (x.sat) c.stages.back().sat = true;
        // collapse a leading identity stage
        if (c.stages.size() > 1 && !c.stages[0].sat && std::fabs(c.stages[0].m - 1) < 1e-9 && std::fabs(c.stages[0].b) < 1e-9)
            c.stages.erase(c.stages.begin());
        return c;
    }

    void expandRec(int n, std::vector<Term>& out, size_t budget, int depth, const std::function<bool(int)>& keep) const {
        auto atomic = [&](bool capped) { Term t; t.factors.push_back(n); t.capped = capped; out.push_back(std::move(t)); };
        if (n < 0) return;
        const Node& x = nodes[size_t(n)];
        if (depth > 48) { atomic(true); return; }
        if (keep && keep(n)) { atomic(false); return; }
        if (x.kind == NodeKind::Phi) {
            expandRec(x.kids[1], out, budget, depth + 1, keep);
            expandRec(x.kids[2], out, budget, depth + 1, keep);
            return;
        }
        if (x.kind != NodeKind::Op) { atomic(false); return; }
        auto product = [&](const std::vector<Term>& a, const std::vector<Term>& b, std::vector<Term>& r) {
            if (a.size() * b.size() > budget) return false;
            for (const Term& p : a)
                for (const Term& q : b) {
                    Term t; t.sign = p.sign * q.sign; t.capped = p.capped || q.capped;
                    t.factors = p.factors;
                    t.factors.insert(t.factors.end(), q.factors.begin(), q.factors.end());
                    r.push_back(std::move(t));
                }
            return true;
        };
        switch (x.op) {
        case kMov: expandRec(x.kids[0], out, budget, depth + 1, keep); return;
        case kPseudoNeg: {
            std::vector<Term> t;
            expandRec(x.kids[0], t, budget, depth + 1, keep);
            for (Term& q : t) { q.sign = -q.sign; out.push_back(std::move(q)); }
            return;
        }
        case kAdd:
            expandRec(x.kids[0], out, budget, depth + 1, keep);
            expandRec(x.kids[1], out, budget, depth + 1, keep);
            return;
        case kMul: case kMad: {
            std::vector<Term> a, b, r;
            expandRec(x.kids[0], a, budget, depth + 1, keep);
            expandRec(x.kids[1], b, budget, depth + 1, keep);
            if (!product(a, b, r)) { atomic(true); return; }
            out.insert(out.end(), r.begin(), r.end());
            if (x.op == kMad) expandRec(x.kids[2], out, budget, depth + 1, keep);
            return;
        }
        case kDp2: case kDp3: case kDp4: {
            const size_t h = x.kids.size() / 2;
            std::vector<Term> all;
            for (size_t i = 0; i < h; ++i) {
                std::vector<Term> a, b;
                expandRec(x.kids[i], a, budget, depth + 1, keep);
                expandRec(x.kids[h + i], b, budget, depth + 1, keep);
                if (!product(a, b, all) || all.size() > budget) { atomic(true); return; }
            }
            out.insert(out.end(), all.begin(), all.end());
            return;
        }
        default: atomic(false); return;
        }
    }
};

// ---- normalised listing (twin hash) -------------------------------------------

/// The PS listing with registers renamed so that two shaders that differ only in
/// register allocation, cbuffer layout or texture slot numbering print the same:
///   * temps renumbered by first use;
///   * cb operands as (uniform name, vec4 element within it, component) through the
///     bgfx uniform table (byte offsets);
///   * t# / s# as `role(slot)` from the caller (AMAT binding: material texture index
///     or engine-global role -- NOT the MODL token names, so it is computable from the
///     AMAT alone);
///   * v# as their ISGN semantic + index, o# as OSGN semantic + index;
///   * opcodes, modifiers, masks/swizzles and literal bits kept; declarations reduced
///     to a sorted set.
inline std::string normalizedListing(const Program& p, const std::vector<BgfxUniform>& uniforms,
                                     const std::function<std::string(uint32_t)>& role) {
    std::map<uint32_t, uint32_t> tempMap;
    auto uniformAt = [&](uint32_t byteOff) -> const BgfxUniform* {
        for (const auto& u : uniforms)
            if (u.type != 0 && int(byteOff) >= u.reg && int(byteOff) < u.reg + u.count * 16) return &u;
        return nullptr;
    };
    auto sem = [&](const std::vector<SigElement>& sig, uint32_t reg) {
        std::string s;
        for (const auto& e : sig)
            if (e.reg == reg) {
                if (!s.empty()) s += "|";
                s += e.semantic + std::to_string(e.semanticIndex) + "." + componentMaskString(e.mask);
            }
        return s.empty() ? "?" + std::to_string(reg) : s;
    };
    std::function<std::string(const Operand&)> opnd = [&](const Operand& o) -> std::string {
        std::string s;
        auto sw = [&]() {
            std::string r;
            if (o.numComponents != 4) return r;
            if (o.selMode == 0) return "." + componentMaskString(o.mask);
            r = ".";
            const int n = o.selMode == 2 ? 1 : 4;
            for (int c = 0; c < n; ++c) r.push_back("xyzw"[o.swz[size_t(c)]]);
            return r;
        };
        auto relStr = [&](int k) { return o.rel[size_t(k)] >= 0 ? "[" + opnd(o.relative[size_t(o.rel[size_t(k)])]) + "+" + std::to_string(o.idx[size_t(k)]) + "]" : std::string(); };
        switch (o.type) {
        case kOpTemp: {
            auto it = tempMap.find(o.reg());
            if (it == tempMap.end()) it = tempMap.emplace(o.reg(), uint32_t(tempMap.size())).first;
            s = "r" + std::to_string(it->second) + sw();
            break;
        }
        case kOpInput: s = "in(" + sem(p.isgn, o.reg()) + ")" + sw() + relStr(0); break;
        case kOpOutput: s = "out(" + sem(p.osgn, o.reg()) + ")" + sw(); break;
        case kOpResource: s = "tex(" + role(o.reg()) + ")" + sw(); break;
        case kOpSampler: s = "smp(" + role(o.reg()) + ")"; break;
        case kOpConstantBuffer: {
            const uint32_t elem = uint32_t(o.idx[1]);
            const BgfxUniform* u = uniformAt(elem * 16);
            if (u) s = "U(" + u->name + ")[" + std::to_string(elem - uint32_t(u->reg / 16)) + "]";
            else s = "cb" + std::to_string(o.idx[0]) + "[" + std::to_string(elem) + "]";
            s += relStr(1) + sw();
            break;
        }
        case kOpImm32: {
            char b[48];
            s = "l(";
            for (int c = 0; c < (o.numComponents == 4 ? 4 : 1); ++c) { std::snprintf(b, sizeof b, "%s%08x", c ? "," : "", o.imm[size_t(c)]); s += b; }
            s += ")";
            break;
        }
        default: s = operandString(o); break;
        }
        if (o.modifier == 1) s = "-" + s;
        else if (o.modifier == 2) s = "|" + s + "|";
        else if (o.modifier == 3) s = "-|" + s + "|";
        return s;
    };
    std::set<std::string> decls;
    std::string body;
    for (const Instruction& ins : p.code) {
        if (ins.decl) {
            std::string d = opcodeName(ins.opcode) ? opcodeName(ins.opcode) : "?";
            // The cases below read ops[0]; a malformed declaration may carry none.
            switch (ins.ops.empty() ? 0u : ins.opcode) {
            case kDclResource: d += " " + std::to_string((ins.token >> 11) & 0x1f) + " " + role(ins.ops[0].reg()); break;
            case kDclSampler: d += " " + role(ins.ops[0].reg()) + " " + std::to_string((ins.token >> 11) & 0xf); break;
            case kDclInputPs: case kDclInputPsSiv: case kDclInputPsSgv: case kDclInput: case kDclInputSiv: case kDclInputSgv:
                d += " " + std::to_string((ins.token >> 11) & 0xf) + " " + sem(p.isgn, ins.ops[0].reg()) + "." +
                     componentMaskString(ins.ops[0].mask);
                break;
            case kDclOutput: case kDclOutputSiv: case kDclOutputSgv:
                d += " " + sem(p.osgn, ins.ops[0].reg()) + "." + componentMaskString(ins.ops[0].mask);
                break;
            case kDclConstantBuffer: case kDclTemps: case kDclGlobalFlags: continue;  // layout, not behaviour
            default:
                for (uint32_t w : ins.payload) d += " " + std::to_string(w);
                break;
            }
            decls.insert(d);
            continue;
        }
        body += mnemonic(ins);
        for (size_t i = 0; i < ins.ops.size(); ++i) body += (i ? ", " : " ") + opnd(ins.ops[i]);
        for (uint32_t e : ins.extended) body += " ext" + std::to_string(e);
        body += "\n";
    }
    std::string s;
    for (const auto& d : decls) s += d + "\n";
    return s + body;
}

}  // namespace castlemist::dxbc
