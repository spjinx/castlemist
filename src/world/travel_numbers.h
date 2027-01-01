/// @file
/// @brief Every number of the moves in travel.cpp: the glider's and the ten mounts'.
///
/// A mount's speeds, turning, gravity and jump height are not here: they come from the archive
/// (MountPackage), and so does what a modifier does. Here is what the game's own small programs
/// (content type 158) ask for: which modifier, how strong a push, how long, how much energy.
/// Each group names its program. Seconds, inches, inches a second, energy of 0..100.
/// "Guess" marks what the archive does not say. docs/research/gw2-movement-numbers.md, chapter 4,
/// has the same table with the reasons.

#pragma once

namespace castlemist::world::travel {

constexpr float kFull = 100.0f;          ///< a full bar: griffon asks for 95 and beetle for 100 of it
constexpr float kNormalJumpWait = 0.1f;  ///< every mount's plain jump
constexpr float kDefaultRefill = 10.0f;  ///< guess, for a mount without a number (the turtle)

/// The folder "Gliding" (type 150).
namespace glide {
constexpr float kLevel = 294.0f, kForward = 390.0f, kBack = 80.0f, kSink = 110.0f;
constexpr float kToForward = 2.0f, kToBack = 1.5f, kToLevel = 1.0f;   ///< likely: share of what is missing, a second
constexpr float kCatch = 4.0f;       ///< guess: the same for the fall, when it opens
constexpr float kTurn = 120.0f;      ///< guess: degrees a second
constexpr float kAside = 40.0f;      ///< guess: as far as two keys turn a walker
}  // namespace glide

namespace raptor {                   // L3J6E.sJ6W/
constexpr char kRises[] = "L3J6E.9ex6i", kFalls[] = "L3J6E.zloOF";
constexpr float kCost = 20, kUp = 500, kAhead = 1000, kAheadFast = 0.4f, kFast = 600;
constexpr float kPush[3] = {50, 0, 20}, kDrain = 30, kFirst = 0.4f, kSecond = 0.6f;
}  // namespace raptor

namespace springer {                 // EbrNG.bdUM4, EbrNG.jjHcm
constexpr char kCharges[] = "EbrNG.lmdmf", kFlies[] = "EbrNG.3ZZl1";
constexpr float kDrain = 200, kUp = 800, kUpEach = 9.3f, kAhead = 300, kLongest = 3;
}  // namespace springer

namespace skimmer {                  // 6Hmw8.diK2d, 6Hmw8.txjR6, 6Hmw8.IQfdS
constexpr char kHovers[] = "6Hmw8.H6Xhv", kUnder[] = "6Hmw8.Y6IDh", kPlunges[] = "6Hmw8.46Arz", kDives[] = "6Hmw8.lQv+Y",
               kSlows[] = "6Hmw8.tQ359", kDown[] = "6Hmw8.erCNH", kUp[] = "6Hmw8.1kb5o", kBreaches[] = "6Hmw8.dnOor", kBursts[] = "6Hmw8.eDSla";
constexpr float kDrain = 45, kPlunge = 1, kDive = 0.6f, kSlow = 0.5f, kNear = 200, kOut = 40, kBurst = 2, kLeave = 0.5f;
constexpr float kHoverEase = 5, kHoverMost = 400;   ///< guess: how quickly it changes its height
}  // namespace skimmer

namespace jackal {                   // +ILhx./Eg5J
constexpr char kBlinks[] = "+ILhx.80CmU", kHangs[] = "+ILhx.tQpa4";
constexpr float kCost = 33, kBlink = 0.24f, kWait = 0.15f, kHang = 0.2f, kAfter = 0.2f;
}  // namespace jackal

namespace griffon {                  // nYWex.njaWs, nYWex.d2hnT, nYWex.t+dG6, nYWex.zfdsF
constexpr char kWings[] = "nYWex.xx3ns", kFlaps[] = "nYWex.3Zatb", kSwoops[] = "nYWex.8tAvw", kPlunges[] = "nYWex.Ja4JF";
constexpr float kRefillAir = 35, kRefillDive = 75;
constexpr float kFlapNeeds = 95, kNeedsInAir = 75, kBefore = 0.166f, kUntilFlap = 0.2f;
constexpr float kFlapUpBelow = 30, kFlapDownBelow = 50, kFlapAhead = 150, kFlapFast = 800;
constexpr float kSwoopFast = 1000, kSwoopEach = 3, kSwoopFor = 0.8f;
constexpr float kFast = 1200;                                          ///< from here on the weaker of the next two
constexpr float kPushEach[2] = {2, 1}, kAt[2] = {800, 1200}, kWithin = 500, kLess[2] = {0.7f, 0.5f};
constexpr float kSteepAt = 70, kSteepWithin = 30, kSteepLess = 0.5f, kNoseUpFor = 0.6f;
constexpr float kOpensAfter = 0.4f;                                    ///< guess: falling this long it spreads its wings by itself
constexpr float kSwoopEnds = 10;                                       ///< likely: with the nose less far down it is over
}  // namespace griffon

namespace beetle {                   // Tgce8.TmnQu, Tgce8.kehSg
constexpr char kBoosts[] = "Tgce8.sfgIG", kBoosting[] = "Tgce8.yq3CB", kBurns[] = "Tgce8.yfwRF", kDrifts[] = "Tgce8.6dhfn", kStraightens[] = "Tgce8.t7+2F";
constexpr float kCost = 100, kDrain = 200, kBurn = 0.6f, kBoost = 2;
constexpr float kDriftFrom = 1000, kDriftUntil = 800, kDriftFirst = 1.2f, kDriftSecond = 2, kSlips = 100;
constexpr float kStraighten = 2;                                       ///< guess: the program ends it by something not read
}  // namespace beetle

namespace warclaw {                  // C3dJ5.bFBLF, C3dJ5.PvkKQ and its open-world twin
constexpr char kDodges[] = "C3dJ5.2/5jl", kLands[] = "C3dJ5.+Vtrg";
constexpr float kCost = 33, kPounceUp = 600, kPounceFast = 900, kPounceAdd = 1200, kPause = 0.5f;
constexpr float kDodgeUp = 400, kDodgeSpeed = 1450, kDodge = 0.24f, kLand = 0.36f;
}  // namespace warclaw

namespace skyscale {                 // soUQE.jDobV, soUQE.MQrO7, soUQE.do6gO, soUQE.2hMve, soUQE.eXfeT, soUQE.Fo/Vq, soUQE.idgSR
constexpr char kFlies[] = "soUQE.23Jw4", kRises[] = "soUQE.YRGZN", kSinks[] = "soUQE.IOtkV", kDashes[] = "soUQE.UCD8V", kClings[] = "soUQE.70G8m",
               kLeaps[] = "soUQE.yqPsF";
constexpr char kAtWall[] = "soUQE.IdaIz";                              ///< changes nothing but what the claws show
constexpr float kWait = 0.2f, kHold = 0.2f, kUp = 650, kOff = 0.5f;
constexpr float kRise = 40, kSink = -50, kLeft = 0.1f;
constexpr float kHeight = 1350, kFade = 450, kFadeTo = 0.2f;          ///< likely (70 %): how the four numbers of its limit are meant
constexpr float kDashCost = 50, kDash = 0.8f;
constexpr float kRefillGround[2] = {10, 75}, kRefillAir[2] = {5, 0};
constexpr float kLeapCost = 50, kCharge = 0.5f, kChargeRate[2] = {-100, 135}, kLeapAngle = 110, kLeap = 1600, kLeapFor = 0.5f;
constexpr float kLetGoAngle = 160, kLetGo = 300, kLetGoFor = 0.4f;
}  // namespace skyscale

namespace turtle {                   // tbPUM.LlF7+
constexpr char kHops[] = "tbPUM.ySMxD", kLands[] = "tbPUM.16uuD", kWet[] = "tbPUM.mpe+0", kWetHops[] = "tbPUM./zzNJ";
constexpr char kThrusts[] = "tbPUM.ABB7X";   ///< changes nothing but what its jets show
constexpr float kNeeds = 10, kHeight = 200, kWait = 0.16f, kPush = 20, kDrain = 40, kLand = 0.2f, kPushWet = 13;
constexpr float kDeep = 65, kShallow = 50;   ///< inches of water it splashes at, getting in and out: the view shakes
}  // namespace turtle

namespace skiff {                    // UvQS8.0TNNw, nmBDa, Vj0aT, eP0ol
constexpr const char* kGears[3] = {"UvQS8.L8WX/", "UvQS8.p/ZN+", "UvQS8.DywY+"};
constexpr char kBoosts[] = "UvQS8.7C/fg";
constexpr char kSails[] = "UvQS8.l2rB4", kBacks[] = "UvQS8.0m88E";   ///< change no number: which clips it plays, and its wake
constexpr float kGoes = 10;             ///< ours: inches a second from which it goes
constexpr float kCost = 100, kBoost = 5;
constexpr float kFloats = 42;        ///< inches: the depth its gravity curve holds it at
constexpr float kAshore = 10;           ///< ours: on the ground in less water than this it is over
constexpr float kNeeds = 30;         ///< guess: water this deep to call it
}  // namespace skiff

}  // namespace castlemist::world::travel
