/// @file
/// @brief castlemist/extract/pose_edit.h: the three turns of a joint, the reach of a limb, and
///        the edits undo takes back.

#include "castlemist/extract/pose_edit.h"

#include <utility>

#include "pose_math.h"

namespace castlemist::extract {

using namespace pose_math;
using castlemist::granny::PoseXform;

namespace {

constexpr float kTwistShare = 0.4f;   // of a wrist's turn; measured on 5,000 poses of three races
constexpr size_t kSteps = 200;

bool same(const PoseState& a, const PoseState& b) {
    if (a.turn.size() != b.turn.size()) return false;
    for (size_t i = 0; i < a.turn.size(); ++i)
        if (differs(a.turn[i], b.turn[i]) > 3e-7f || length(a.offset[i] - b.offset[i]) > 1e-4f) return false;
    return true;
}

/// @p shape of a joint @p from, for its partner @p to.
M3 mirrored_shape(const M3& shape, const PoseJoint& from, const PoseJoint& to) {
    M3 inv;
    if (!inverse(from.rest.lin, inv)) return shape;
    M3 s = mul(shape.data(), inv.data());   // the stretch, in the model's axes
    for (const size_t i : {1, 2, 3, 6}) s[i] = -s[i];
    return mul(s.data(), to.rest.lin);
}

} // namespace

// ---- three numbers ----------------------------------------------------------------------

PoseTurn turn_of(const PoseJoint& j, PoseQuat q) {
    q = unit(q);
    const V3 v{q.x, q.y, q.z};
    const float x = dot(v, j.axes[0]), y = dot(v, j.axes[1]), z = dot(v, j.axes[2]), w = q.w;
    const float n = std::sqrt(w * w + z * z);
    const float c = n > 1e-6f ? w / n : 1, s = n > 1e-6f ? z / n : 0;
    // The bone swings to where it points, and turns around itself there.
    const float sx = x * c - y * s, sy = y * c + x * s, l = std::sqrt(sx * sx + sy * sy);
    const float angle = l > 1e-7f ? 2 * std::atan2(l, n) / l : 2.0f;
    return {sx * angle / kDegree, sy * angle / kDegree, 2 * std::atan2(s, c) / kDegree};
}

PoseQuat quat_of(const PoseJoint& j, PoseTurn t) {
    const V3 swing = j.axes[0] * t.bend + j.axes[1] * t.side;
    const float l = length(swing);
    const Q s = l > 1e-6f ? about(swing * (1 / l), l * kDegree) : Q{};
    return unit(s * about(j.axes[2], t.turn * kDegree));
}

// ---- the pose ---------------------------------------------------------------------------

PoseEditor::PoseEditor(std::shared_ptr<const PoseRig> rig, const RigPose& start) : rig_(std::move(rig)) { start_from(start); }

void PoseEditor::start_from(const RigPose& pose) {
    if (!rig_) return;
    const size_t n = rig_->joints.size();
    const RigPose given = pose.size() == n ? pose : rest_pose(*rig_);
    now_.turn.assign(n, {});
    now_.offset.assign(n, {});
    shape_.assign(n, {});
    facing_.assign(n, {});
    for (const int i : rig_->order) {
        const size_t k = static_cast<size_t>(i);
        const PoseJoint& j = rig_->joints[k];
        const Q up = j.parent >= 0 ? facing_[static_cast<size_t>(j.parent)] : Q{};
        const V3 from = j.parent >= 0 ? at(given[static_cast<size_t>(j.parent)]) : V3{};
        M3 inv;
        Q d = up;   // a bone without a turn of its own goes with the one above
        if (Q found; inverse(j.rest.lin, inv) && turn_in(mul(given[k].lin, inv.data()), found)) d = found;
        facing_[k] = d;
        now_.turn[k] = unit(conj(up) * d);
        now_.offset[k] = turned(conj(up), at(given[k]) - from);
        shape_[k] = mul(matrix(conj(d)).data(), given[k].lin);
    }
    start_ = now_;
    start_shape_ = shape_;
    undo_.clear();
    redo_.clear();
    solve();
}

void PoseEditor::solve() {
    const size_t n = rig_->joints.size();
    world_.resize(n);
    facing_.resize(n);
    for (const int i : rig_->order) {
        const size_t k = static_cast<size_t>(i);
        const PoseJoint& j = rig_->joints[k];
        const Q up = j.parent >= 0 ? facing_[static_cast<size_t>(j.parent)] : Q{};
        const V3 from = j.parent >= 0 ? at(world_[static_cast<size_t>(j.parent)]) : V3{};
        Q t = now_.turn[k];
        if (j.twist_of >= 0) {
            const size_t w = static_cast<size_t>(j.twist_of);
            const PoseJoint& wrist = rig_->joints[w];
            const float by = turn_of(wrist, now_.turn[w]).turn - turn_of(wrist, start_.turn[w]).turn;
            if (std::fabs(by) > 1e-3f) {
                V3 arm = unit(wrist.offset);
                if (dot(arm, wrist.axes[2]) < 0) arm = -arm;
                t = about(arm, by * kDegree * kTwistShare) * t;
            }
        }
        facing_[k] = unit(up * t);
        const M3 lin = mul(matrix(facing_[k]).data(), shape_[k].data());
        std::copy(lin.begin(), lin.end(), world_[k].lin);
        const V3 p = from + turned(up, now_.offset[k]);
        world_[k].pos[0] = p.x;
        world_[k].pos[1] = p.y;
        world_[k].pos[2] = p.z;
    }
}

void PoseEditor::range(int joint, int axis, float& low, float& high) const {
    low = -180;
    high = 180;
    if (!limits_ || !on() || joint < 0 || static_cast<size_t>(joint) >= rig_->joints.size() || axis < 0 || axis > 2) return;
    const PoseJoint& j = rig_->joints[static_cast<size_t>(joint)];
    const PoseTurn s = turn_of(j, start_.turn[static_cast<size_t>(joint)]);
    const float began = axis == 0 ? s.bend : axis == 1 ? s.side : s.turn;
    // A clip may go further than most do: what it shows stays allowed.
    low = std::min(j.low[axis], began);
    high = std::max(j.high[axis], began);
}

PoseTurn PoseEditor::within(int joint, PoseTurn t) const {
    float* const v[3] = {&t.bend, &t.side, &t.turn};
    for (int a = 0; a < 3; ++a) {
        float lo, hi;
        range(joint, a, lo, hi);
        *v[a] = std::isfinite(*v[a]) ? std::clamp(*v[a], lo, hi) : 0.0f;
    }
    return t;
}

void PoseEditor::set_relative(int joint, PoseQuat q) {
    const size_t k = static_cast<size_t>(joint);
    q = unit(q);
    if (limits_ && rig_->joints[k].handle) {
        const PoseTurn t = turn_of(rig_->joints[k], q), w = within(joint, t);
        if (std::fabs(w.bend - t.bend) + std::fabs(w.side - t.side) + std::fabs(w.turn - t.turn) > 1e-3f) q = quat_of(rig_->joints[k], w);
    }
    now_.turn[k] = q;
}

PoseTurn PoseEditor::turn(int joint) const {
    if (!on() || joint < 0 || static_cast<size_t>(joint) >= now_.turn.size()) return {};
    return turn_of(rig_->joints[static_cast<size_t>(joint)], now_.turn[static_cast<size_t>(joint)]);
}

bool PoseEditor::set_turn(int joint, PoseTurn t) {
    if (!on() || joint < 0 || static_cast<size_t>(joint) >= now_.turn.size()) return false;
    now_.turn[static_cast<size_t>(joint)] = quat_of(rig_->joints[static_cast<size_t>(joint)], within(joint, t));
    solve();
    return true;
}

PoseVec PoseEditor::axis(int joint, int a) const {
    if (!on() || joint < 0 || static_cast<size_t>(joint) >= now_.turn.size() || a < 0 || a > 2) return {0, 0, 1};
    const PoseJoint& j = rig_->joints[static_cast<size_t>(joint)];
    // The bone's own line goes with the bone; the other two stay with what it hangs on.
    if (a == 2) return turned(facing_[static_cast<size_t>(joint)], j.axes[2]);
    return j.parent >= 0 ? turned(facing_[static_cast<size_t>(j.parent)], j.axes[a]) : j.axes[a];
}

// ---- reaching ---------------------------------------------------------------------------

void PoseEditor::face(int joint, PoseQuat world_turn) {
    const int up = rig_->joints[static_cast<size_t>(joint)].parent;
    set_relative(joint, conj(up >= 0 ? facing_[static_cast<size_t>(up)] : Q{}) * world_turn);
    solve();
}

void PoseEditor::aim(int joint, PoseVec from, PoseVec to, float share) {
    const V3 here = at(world_[static_cast<size_t>(joint)]);
    face(joint, between(from - here, to - here, share) * facing_[static_cast<size_t>(joint)]);
}

// The middle joint is bent until the end is as far from the top as the place is; then the top
// is turned until it points there. Where the limb's plane lies stays as it was.
void PoseEditor::reach(int top, int middle, int end, PoseVec to) {
    const auto place = [&](int i) { return at(world_[static_cast<size_t>(i)]); };
    const size_t m = static_cast<size_t>(middle);
    const PoseJoint& hinge = rig_->joints[m];
    const PoseTurn was = turn(middle), began = turn_of(hinge, start_.turn[m]);
    const Q frame = hinge.parent >= 0 ? facing_[static_cast<size_t>(hinge.parent)] : Q{};
    const V3 upper = turned(conj(frame), place(middle) - place(top)), lower = turned(conj(facing_[m]), place(end) - place(middle));
    const auto away = [&](float bend) { return length(upper + turned(quat_of(hinge, {bend, was.side, was.turn}), lower)); };
    const float want = length(to - place(top));
    // Never the wrong way, limits or not: without them a slider still can.
    const float low = std::min(hinge.low[0], began.bend), high = std::max(hinge.high[0], began.bend);
    float straight = low, most = -1;
    for (int i = 0; i <= 60; ++i) {
        const float x = low + (high - low) * static_cast<float>(i) / 60;
        if (const float d = away(x); d > most) most = d, straight = x;
    }
    float l = straight, h = high;
    for (int i = 0; i < 24; ++i) {
        const float x = (l + h) / 2;
        (away(x) > want ? l : h) = x;
    }
    now_.turn[m] = quat_of(hinge, {want >= most ? straight : (l + h) / 2, was.side, was.turn});
    solve();
    for (int i = 0; i < 3; ++i) aim(top, place(end), to, 1.0f);
}

void PoseEditor::pull_chain(const std::vector<int>& chain, int end, PoseVec to) {
    const bool one = chain.size() == 1;
    for (int round = 0; round < (one ? 2 : 16); ++round) {
        for (const int j : chain) aim(j, at(world_[static_cast<size_t>(end)]), to, one ? 1.0f : 0.35f);
        if (length(at(world_[static_cast<size_t>(end)]) - to) < rig_->height * 1e-3f) break;
    }
}

std::vector<int> PoseEditor::chain_to(int joint) const {
    const PoseJoint& j = rig_->joints[static_cast<size_t>(joint)];
    std::vector<int> out;
    PoseRole role = PoseRole::Other;
    for (int up = j.parent; up >= 0; up = rig_->joints[static_cast<size_t>(up)].parent) {
        const PoseJoint& p = rig_->joints[static_cast<size_t>(up)];
        if (!p.handle) continue;
        if (p.role == PoseRole::Body || p.role == PoseRole::Hips || (!out.empty() && p.role != role)) break;
        role = p.role;
        out.push_back(up);
        // A tail, a neck, a wing goes as one; elsewhere only the bone the joint sits on.
        if (role != j.role && !(j.role == PoseRole::Head && role == PoseRole::Neck)) break;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

int PoseEditor::body() const {
    for (const PoseRole r : {PoseRole::Body, PoseRole::Hips})
        if (const int i = rig_->first(r); i >= 0) return i;
    return rig_->order.empty() ? -1 : rig_->order.front();
}

std::vector<int> PoseEditor::feet() const {
    float ground = -1e30f;
    for (const PoseJoint& j : rig_->joints)
        if (j.handle) ground = std::max(ground, j.rest.pos[2]);
    std::vector<int> out;
    for (const int i : rig_->order) {
        const PoseJoint& j = rig_->joints[static_cast<size_t>(i)];
        const bool low = ground - j.rest.pos[2] < rig_->height * 0.2f;
        const bool leg_end = j.role == PoseRole::Leg && (j.next < 0 || rig_->joints[static_cast<size_t>(j.next)].role != PoseRole::Leg) &&
                             chain_to(i).size() > 1;
        if (j.role == PoseRole::Ankle || (low && (j.role == PoseRole::Wrist || leg_end))) out.push_back(i);
    }
    return out;
}

/// A whole arm or leg by its end. False when @p joint is not one.
bool PoseEditor::pull_limb(int joint, PoseVec to) {
    const PoseJoint& j = rig_->joints[static_cast<size_t>(joint)];
    const bool arm = j.role == PoseRole::Wrist;
    if (!arm && j.role != PoseRole::Ankle) return false;
    int middle = -1, top = -1;
    for (int k = j.parent; k >= 0 && top < 0; k = rig_->joints[static_cast<size_t>(k)].parent) {
        const PoseRole r = rig_->joints[static_cast<size_t>(k)].role;
        if (middle < 0 && r == (arm ? PoseRole::Elbow : PoseRole::Knee)) middle = k;
        if (middle >= 0 && r == (arm ? PoseRole::Shoulder : PoseRole::Hip)) top = k;
    }
    if (top < 0) return false;
    const Q foot = facing_[static_cast<size_t>(joint)];
    reach(top, middle, joint, to);
    if (!arm) face(joint, foot);   // a foot stays flat; a hand goes with the arm
    return true;
}

bool PoseEditor::move_body(PoseVec by) {
    const int b = on() && finite(by) ? body() : -1;
    if (b < 0) return false;
    struct Stand {
        int joint;
        V3 place;
        Q facing;
    };
    std::vector<Stand> stands;
    if (feet_stay_)
        for (const int i : feet()) stands.push_back({i, at(world_[static_cast<size_t>(i)]), facing_[static_cast<size_t>(i)]});
    const int up = rig_->joints[static_cast<size_t>(b)].parent;
    V3& offset = now_.offset[static_cast<size_t>(b)];
    offset = offset + (up >= 0 ? turned(conj(facing_[static_cast<size_t>(up)]), by) : by);
    solve();
    for (const Stand& s : stands) {
        if (!pull_limb(s.joint, s.place)) pull_chain(chain_to(s.joint), s.joint, s.place);
        face(s.joint, s.facing);
    }
    return true;
}

float PoseEditor::feet_gap() const {
    if (!on()) return 0;
    float rest = -1e30f, now = -1e30f;
    for (size_t i = 0; i < rig_->joints.size(); ++i) {
        const PoseRole r = rig_->joints[i].role;
        if (r != PoseRole::Knee && r != PoseRole::Ankle && r != PoseRole::Toes && r != PoseRole::Leg) continue;
        rest = std::max(rest, rig_->joints[i].rest.pos[2]);
        now = std::max(now, world_[i].pos[2]);
    }
    return rest > -1e29f ? (rest - now) / rig_->height : 0.0f;
}

void PoseEditor::stand(float gap) {
    if (!on() || !std::isfinite(gap)) return;
    const bool stay = std::exchange(feet_stay_, false);
    move_body({0, 0, (feet_gap() - gap) * rig_->height});
    feet_stay_ = stay;
}

bool PoseEditor::pull(int joint, PoseVec to) {
    if (!on() || joint < 0 || static_cast<size_t>(joint) >= rig_->joints.size() || !finite(to)) return false;
    const PoseRole r = rig_->joints[static_cast<size_t>(joint)].role;
    const std::vector<int> chain = chain_to(joint);
    const bool trunk = chain.empty() && (r == PoseRole::Hip || r == PoseRole::Spine || r == PoseRole::Collar);
    if (joint == body() || r == PoseRole::Body || r == PoseRole::Hips || trunk) return move_body(to - at(world_[static_cast<size_t>(joint)]));
    if (pull_limb(joint, to)) return true;
    if (chain.empty()) return false;
    pull_chain(chain, joint, to);
    return true;
}

// ---- whole changes ----------------------------------------------------------------------

bool PoseEditor::reset(int joint) {
    if (!on() || joint < 0 || static_cast<size_t>(joint) >= now_.turn.size()) return false;
    const size_t k = static_cast<size_t>(joint);
    now_.turn[k] = start_.turn[k];
    now_.offset[k] = start_.offset[k];
    shape_[k] = start_shape_[k];
    solve();
    return true;
}

bool PoseEditor::reset_all() {
    if (!on()) return false;
    now_ = start_;
    shape_ = start_shape_;
    solve();
    return true;
}

bool PoseEditor::copy_side(PoseSide from) {
    if (!on() || from == PoseSide::Middle) return false;
    bool any = false;
    for (size_t i = 0; i < rig_->joints.size(); ++i) {
        const PoseJoint& j = rig_->joints[i];
        if (j.side != from || j.partner < 0) continue;
        const size_t p = static_cast<size_t>(j.partner);
        const PoseJoint& o = rig_->joints[p];
        now_.turn[p] = mirrored(now_.turn[i]);
        now_.offset[p] = o.offset + mirrored(now_.offset[i] - j.offset);
        shape_[p] = mirrored_shape(shape_[i], j, o);
        any = true;
    }
    if (any) solve();
    return any;
}

bool PoseEditor::flip() {
    if (!on()) return false;
    const PoseState was = now_;
    const auto shape = shape_;
    for (size_t i = 0; i < rig_->joints.size(); ++i) {
        const PoseJoint& j = rig_->joints[i];
        if (j.partner < 0 && j.side != PoseSide::Middle) continue;   // nothing there to swap with
        const size_t from = j.partner >= 0 ? static_cast<size_t>(j.partner) : i;
        const PoseJoint& o = rig_->joints[from];
        now_.turn[i] = mirrored(was.turn[from]);
        now_.offset[i] = j.offset + mirrored(was.offset[from] - o.offset);
        shape_[i] = mirrored_shape(shape[from], o, j);
    }
    solve();
    return true;
}

bool PoseEditor::set_hand(PoseSide side, const HandTurns& hand) {
    if (!on()) return false;
    bool any = false;
    for (size_t i = 0; i < rig_->joints.size(); ++i) {
        const PoseJoint& j = rig_->joints[i];
        if (j.finger < 0 || j.side != side) continue;
        now_.turn[i] = quat_of(j, hand.of[static_cast<size_t>(j.finger)][static_cast<size_t>(std::clamp(j.number - 1, 0, 2))]);
        any = true;
    }
    if (any) solve();
    return any;
}

HandTurns PoseEditor::hand(PoseSide side) const {
    HandTurns out;
    if (!on()) return out;
    for (size_t i = 0; i < rig_->joints.size(); ++i) {
        const PoseJoint& j = rig_->joints[i];
        if (j.finger < 0 || j.side != side || j.number > 3) continue;
        out.of[static_cast<size_t>(j.finger)][static_cast<size_t>(std::clamp(j.number - 1, 0, 2))] = turn(static_cast<int>(i));
    }
    return out;
}

// ---- undo -------------------------------------------------------------------------------

void PoseEditor::begin_step() {
    if (!on()) return;
    if (undo_.empty() || !same(undo_.back().state, now_)) undo_.push_back({now_, shape_});
    if (undo_.size() > kSteps) undo_.erase(undo_.begin());
    redo_.clear();
}

bool PoseEditor::can_undo() const {
    return on() && std::any_of(undo_.begin(), undo_.end(), [&](const Step& s) { return !same(s.state, now_); });
}

bool PoseEditor::undo() {
    while (on() && !undo_.empty()) {
        Step s = std::move(undo_.back());
        undo_.pop_back();
        if (same(s.state, now_)) continue;   // a click that changed nothing
        redo_.push_back({std::move(now_), std::move(shape_)});
        now_ = std::move(s.state);
        shape_ = std::move(s.shape);
        solve();
        return true;
    }
    return false;
}

bool PoseEditor::redo() {
    if (!on() || redo_.empty()) return false;
    undo_.push_back({std::move(now_), std::move(shape_)});
    now_ = std::move(redo_.back().state);
    shape_ = std::move(redo_.back().shape);
    redo_.pop_back();
    solve();
    return true;
}

bool PoseEditor::changed() const { return on() && !same(now_, start_); }

bool PoseEditor::set_state(PoseState s, std::vector<std::array<float, 9>> shape) {
    if (!on() || s.turn.size() != now_.turn.size() || s.offset.size() != now_.offset.size()) return false;
    for (const V3& v : s.offset)
        if (!finite(v)) return false;
    for (Q& q : s.turn) q = unit(q);
    now_ = std::move(s);
    if (shape.size() == shape_.size()) shape_ = std::move(shape);
    solve();
    return true;
}

} // namespace castlemist::extract
