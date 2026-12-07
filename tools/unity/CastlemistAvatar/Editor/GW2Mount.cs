// castlemist avatar: a rideable GW2 mount (2026-11-06). Castlemist > Avatar > Add GW2 Warclaw to Selected
// Avatar, with an avatar (VRCAvatarDescriptor) selected in the scene. Needs VRCFury.
//
// Inputs (AV2024 paths, see the project-musa-warclaw memory):
//   the mount prefab   gw2dat_cli model-export --dyes (+ castlemist_vrchat --mode model), built by the
//                      mount import: Generic, the GW2 frame turned upright on the prefab root
//   the rider clips    the race's mounted "um*" clips (character-vrchat --extra-clips), Humanoid
//
// Height: an avatar cannot lift its player, so the ride stands you on the glider's floor (GoGoLoco's
// trick: a VRCStation whose box collider is made solid) held SeatDesktop / SeatVR metres above the
// ground a downward VRCRaycast finds. The warclaw's paws stay on that ground (its height follows the
// ray's hit), and you sit on its saddle: on desktop the rider clip seats the body at GW2's MountA; in
// VR your own hips are tracked, so the floor is lower by about a standing hip height.
//
// "GW2 Warclaw" under the avatar root (world metres):
//   Ground Ray Base  the rider's feet, or (riding on the ground) PawStep - RayUp above Ground (Y constraint)
//   Ground Ray   VRCRaycast down from RayUp above its base, RayLength long, worlds only -> Ground
//   Ground       the hit point (snaps to the ray's end on a miss, so you drop off ledges)
//     Seat       VRCStation + BoxCollider, local Y animated to the seat height, solid only while riding
//   Paw Rays     (at the ground's height + PawStep) three VRCRaycasts under the front, back and right paws -> Paw Hit F / B / R (they stop
//                while airborne, so the hits ride along at their take-off offset)
//   Warclaw      VRC Position Constraint, Y only: the mean of Paw Hit F and B
//     Tilt       VRC Aim Constraint at Paw Hit F (pitch to the slope)
//       Roll     VRC Aim Constraint, right side at Paw Hit R (roll), Tilt's up
//         <prefab>  the mount, off until mounted
//
// Synced (11 bits): GW2Mount/Ride (Bool, menu toggle), GW2Mount/Ability (Int: 1 Dash, 2 Pounce, 3 Chain
// Pull, menu buttons), GW2Mount/Stealth (Bool), GW2Mount/Air (Bool, on the air floor). Built in: IsLocal,
// VRMode, VelocityMagnitude, VelocityX, VelocityZ, AngularY, VelocityY, Grounded.
//
// FX "GW2 Warclaw FX":
//   GW2 Warclaw         Off -> Mount (ummmount) -> Ride (VelocityX/Z: idle + turn on the spot by AngularY,
//                       walk / run / sprint, sideways as forward, back walk)
//                       Ride -> Dash (ummevade f) | Pounce (umaengage) | Chain Pull (umrthrow, umatug,
//                       umapull) -> Ride; Ride off -> Dismount (ummunmount w: GW2's dive into the ground) -> Off;
//                       Mount rises out of the ground undissolving, Dismount dissolves (castlemist dissolve)
//   GW2 Warclaw Lean    additive: GW2's lean poses over "zeroadd", by speed then smoothed turn rate
//   GW2 Warclaw Look Maths / Look  GW2Mount/LookX / LookY = the look receivers' left - right / up - down (a
//                       Direct tree); additive: the neck turned toward the nearest player's head, over "zeroadd"
//   ... Turn Smoothing  GW2Mount/Turn = AngularY smoothed + sign-flipped (in FX and in the rider's controller)
//   ... Speed Smoothing GW2Mount/Speed = VelocityMagnitude smoothed (the speed just before a stop)
//   GW2 Warclaw Seat    local only: the floor solid at the desktop or VR height while riding
//   GW2 Warclaw Stealth others don't see the mount; you see it thinned (alpha cutoff raised)
//   GW2 Warclaw Jump    the paw rays run riding on the ground and stop airborne (the warclaw rides along)
//   GW2 Warclaw Feline Reflexes  wearer: falling, an air floor under the feet to jump off (2 mid-air
//                       jumps: GW2's triple jump), reset on landing
//   GW2 Warclaw Attach  desktop: the avatar's armature (parent constraint on "Rider Anchor") moves from its
//                       rest pose onto GW2's MountA while riding and through the dismount, so the rider
//                       stays on the warclaw's back through every lunge; in VR it stays at rest
// VRCHeadChop on the root: the warclaw's neck and head vanish from the wearer's own first-person view.
// Action "GW2 Warclaw Rider": the same states with the rider's clips, merged into the Action layer and
// blended in on Mount / out after Dismount (VRCPlayableLayerControl), so the GW2 locomotion is back when
// she is off. Riding hands the feet to the animation. (A GW2 emote while riding blends Action out at its
// end, dropping the riding pose until the next mount.)
#if CASTLEMIST_VRC_AVATARS && CASTLEMIST_VRCFURY
using System.Collections.Generic;
using System.IO;
using System.Linq;
using com.vrcfury.api;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using VRC.SDK3.Avatars.Components;
using VRC.SDK3.Avatars.ScriptableObjects;
using VRC.SDK3.Dynamics.Constraint.Components;
using VRC.Dynamics;
using C = UnityEditor.Animations.AnimatorConditionMode;

namespace Castlemist.Avatar
{
    public static class GW2Mount
    {
        public const string RootName = "GW2 Warclaw";
        public const string MountPrefab = "Assets/CastlemistMounts/Musa/3106876/Heavenly Thunder Nian Warclaw.prefab";
        public const string MountFbx = "Assets/CastlemistMounts/Musa/3106876/3106876.fbx";
        public const string RiderFbx = "Assets/CastlemistMounts/Musa/Rider/Musa Rider Clips.fbx";
        const string OutDir = "Assets/CastlemistAvatar/Generated/GW2 Warclaw";

        const string PRide = "GW2Mount/Ride", PAbility = "GW2Mount/Ability", PStealth = "GW2Mount/Stealth", PAir = "GW2Mount/Air";
        const string GroundParam = "GW2Mount/Ground";
        // Follow + attack (2026-11-08, user: "the whole follower pet thing" like tora_v2.2's tiger, and the warclaw
        // attacking where a raycast points on a gesture). Follow (menu toggle, synced): not ridden, the warclaw trails
        // the wearer on a slack PhysBone chain ("Follow" under the top object, FollowSide m to the side by default --
        // the Follow Side radial moves it -- FollowBack m long), facing the way the chain swings. Attack: a Pounce shot
        // (see PCommand) while following, the aim ray (the index finger in VR, the head on desktop; worlds and players,
        // AimRange m) on something: the hit is frozen in the world, the warclaw pounces onto it (GW2's engage) and keeps
        // at it while the shot is held, then runs back. Everyone runs the ray from the wearer's synced pose, gesture and
        // armed command: no extra bits per shot.
        const string PFollow = "GW2Mount/Follow", AimParam = "GW2Mount/Aim";
        const float FollowSide = -1.6f, FollowBack = 2.2f, FollowFront = 0.4f, AimRange = 25f, AimStart = 0.5f;
        const float AttackGlide = 0.6f, ReturnGlide = 1.5f;   // the lunge there; the RUN back (user: 0.8 s "snaps back")
        const string PReturning = "GW2Mount/Returning";      // FX only: the Placement layer's glides home, so the ride machine runs
        // Commands (user, 2026-11-08: "called by radial then point, aim then shoot, for all"): the radial's Command
        // submenu ARMS one (PCommand, synced: Chain Pull / Pounce / Go There / Drive); then the right hand (the LEFT
        // while riding, the right keeps her weapons) aims with Fingerpoint -- the reticle shows the wearer the aim's
        // hit -- and FIRES with HandGun (the thumb up: the index stays pointing, so the shot lands where the reticle
        // was). Nothing armed, no gesture does anything. Drive is the exception: Fingerpoint held drives, no shot.
        const string PCommand = "GW2Mount/Command";
        const int CmdChain = 1, CmdPounce = 2, CmdGo = 3, CmdDrive = 4;
        const int PointGesture = 3;          // aim (the reticle); Drive held
        // Stay, pets and gestures (2026-11-08, user: "make it crazy"). Menu "Stay": following, the warclaw lies down
        // (GW2's "roost") where it is -- "Stay Spot", frozen in the world -- and waits; Stay off brings it to heel
        // (a StayGlide s run back to the follow tip). It still fights from there: a Pounce shot = pounce at the aim and
        // back to the spot, a Chain Pull shot = GW2's chain pull, turned to face the aim. Riding, the LEFT hand's shots
        // do the same (the right keeps her weapons). Idle it runs GW2's fidget cycle (PFidget counts round),
        // crouches (ummalert) while another player's head / body is within NearRadius, and does its Nian stretch when
        // someone's hand is on its head (VRC contacts: everyone's client runs the same ones off the synced poses).
        const string PStay = "GW2Mount/Stay", PPet = "GW2Mount/Pet", PNear = "GW2Mount/Near", PFidget = "GW2Mount/Fidget";
        const int GunGesture = 6;            // fire
        // "Go there": the Go There command runs it to the shot; with Stay on it stands guard there (its Stay Spot set
        // to the target, PGuard: stand, not lie), else it runs straight back to heel (user, 2026-11-08: "until I say
        // stay he should run back to me"). PGuard is FX-only, set by the Placement layer (every client runs it).
        const string PGuard = "GW2Mount/Guard"; const float SendGlide = 1.5f;
        // Driving (user, 2026-11-08: steer it around with the hand): the Drive command armed, Fingerpoint held, the
        // warclaw RUNS to the aim's hit (frozen as it sets off), and on arriving sets off again for wherever the
        // finger points now -- so it chases the pointer at its running speed, never glued to it (user: "follows it
        // directly instead of running to it"); the pointer still, it stands. Released, with Stay on the stay spot
        // freezes where it stopped and it stands guard, else it runs back to heel.
        // Every run (returns, heel, go there, drive; the pounce lunge at LeapSpeed) covers the ground at a set speed
        // (user: fixed-time glides "shoot back really quickly" from far away): the rig glides from "Run From" (a copy
        // of its start, frozen) to "Goal" (the destination); a VRCRaycast from "Run Face" (at Run From, RunEye m up,
        // aimed at "Goal Eye", a trigger sphere RunEye m above the Goal) gives the distance in metres (a proximity
        // contact only read to ~3 m, 2026-11-08), an AAP layer turns it into the glide's playback speed (RunSpeed /
        // distance), each run state's speed parameter. A short "pre" state sets Goal and freezes Run From so the
        // speed is right when the run starts. Our colliders sit on PlayerLocal (VRChat puts every avatar object there
        // anyway): the aim ray hits worlds only, so it never lands on the warclaw's own seat or the goal sphere.
        const float RunSpeed = 5.5f, LeapSpeed = 12f, RunMin = 0.3f, RunStop = 0.5f, RunPre = 0.5f, RunEye = 0.5f, RunRayMax = 40f;
        // a miss (the ray starts inside the goal sphere: a run of ~0 m, every drive leg with the pointer still) reads RunRayMax:
        // past RunMiss m that counts as "already there" (no real run is that long) and the glide snaps through
        const float RunMiss = 35f;
        const string PRunRay = "GW2Mount/Run", PRunSpeed = "GW2Mount/RunSpeed";
        const string PDist = PRunRay + "_Distance";
        const int PlayerLocalLayer = 10;
        // the reticle (wearer only): the aim's hit dropped onto the ground below it ("Mark Ray": from MarkUp m above the
        // hit, MarkDrop m down -- a shot at a wall marks the floor it stands on, where the warclaw will go), drawn as a
        // flat disc ReticleSize m across (the warclaw's stop zone), one quad per command in its colour
        const string ReticleShader = "Castlemist/GW2 Reticle";
        const float MarkUp = 0.3f, MarkDrop = 12f, ReticleSize = 1.6f;   // 1.6 m: NeoRalsei's "Aim" sprite's size (realNeo scene)
        // the disc: NeoRalsei's HitMarker draws the Cartoon Skill pack's "Aim_01" ground ring (user, 2026-11-08: "how it draws
        // the raycast"); the same texture here when the pack is in the project, else a ring drawn at build
        const string AimTextureGuid = "2db8a4aeec4477640ad809381e98043b";
        // and the beam from the finger to the hit while aiming (Neo's laser): the chain strip on the GW2 Beam shader
        const string BeamShader = "Castlemist/GW2 Beam"; const float BeamWidth = 0.4f;   // x the chain strip's 7 cm
        static readonly Color[] CmdColors = { new Color(1, 0.5f, 0.12f), new Color(1, 0.25f, 0.2f), new Color(0.35f, 1, 0.45f), new Color(0.35f, 0.8f, 1) };   // chain, pounce, go, drive
        // where it follows (user, 2026-11-08: "a left right toggle for following or an adjustable follow position"): the
        // Settings radial "Follow Side" slides the follow chain's root from FollowSideMax m left (0) to right (1)
        const string PFollowSide = "GW2Mount/FollowSide"; const float FollowSideMax = 2f;
        // 2026-11-09 (user: "the follow should go around me in a circle; in the middle it looks like he's eating my
        // head"): the radial walks the follow tip's rest around the wearer on a circle of FollowRadius m -- 0 at the
        // left, 0.5 dead behind, 1 at the right -- so the middle is as far off as the sides. The carrier sits where the
        // slack chain (FollowBack m, hanging straight back) puts its tip on that circle; FollowDefault = left-behind.
        const float FollowRadius = 2.6f, FollowDefault = 0.29f;
        static Vector3 FollowCarrier(float side)
        {
            float th = (side - 0.5f) * Mathf.PI;
            return new Vector3(FollowRadius * Mathf.Sin(th), 0, FollowBack - FollowRadius * Mathf.Cos(th));
        }
        // the VR seat floor can be switched off (Settings "VR Floor"; local, saved): in FBT the floor's box under the
        // avatar's feet stood ABOVE the player's capsule once they playspace-moved up, and shoved them back down (user,
        // 2026-11-08: "the hip registers under the warclaw so I can't playspace up"); off, they playspace onto the saddle
        const string PFloor = "GW2Mount/Floor";
        // Settings "Mount FX" (synced, saved, default on): off, every particle emitter and trail on the mount is switched off
        // -- 65 systems and their 70 anchor constraints are most of what the warclaw costs a viewer per frame (2026-11-09)
        const string PFx = "GW2Mount/FX";
        const float StayGlide = 1.5f, MountUpGlide = 0.5f, LeaveGlide = 0.5f;
        const int StillCount = 4;              // idle loops (2 s each: "Still 1..n", the idle once each) standing still before a fidget
        const float PetRadius = 0.45f, NearRadius = 2.5f;
        // Look-at (2026-11-09, user: "a separate look / player detector that has him look at players when they get
        // near him"): four proximity receivers round its head on the Rig (others' Head contacts only), LookOff m to
        // the left / right / above / below it, each LookRange m across. For a player's head at yaw a, pitch b from the
        // warclaw's head, left minus right ~ (2 LookOff / LookRange) sin a and up minus down ~ the same of b, whatever
        // the distance (to first order); nobody near or dead ahead reads 0. "Look Maths" (a Direct tree: the sum of
        // its children, unnormalised -- AAP maths) makes GW2Mount/LookX / LookY of them, and the additive "Look" layer
        // turns the neck chain (LookBones, the angle shared down it) up to LookYaw / LookPitch deg, poses over
        // "zeroadd" as the lean. No clip of GW2's turns the head, so the poses are made here from zeroadd's rotations.
        const float LookOff = 0.5f, LookRange = 4f, LookYaw = 80f, LookPitch = 35f;
        const string PLookL = "GW2Mount/LookL", PLookR = "GW2Mount/LookR", PLookU = "GW2Mount/LookU", PLookD = "GW2Mount/LookD";
        const string PLookX = "GW2Mount/LookX", PLookY = "GW2Mount/LookY", POne = "GW2Mount/One";
        static readonly string[] LookBones = { "bone:Neck01", "bone:Neck02", "bone:Neck03", "bone:Head" };
        static readonly string[] Fidgets = { "ummfidgeta", "ummfidgetb", "ummfidgetd", "ummfidgetf", "ummfidgete", "ummidlelong", "ummfidgeth", "NianFidget", "ummfidgetg" };
        const string StayClip = "roost", AlertClip = "ummalert|once", PetClip = "NianFidget|pet";
        // between pounces while the point is held: a tail swipe (user, 2026-11-08). The model has no swipe clip; its
        // fidget "d" is the biggest tail sweep (1.8 m, measured) and reads as one at SwipeSpeed
        const string SwipeClip = "ummfidgetd|swipe"; const float SwipeSpeed = 1.8f;
        const float ChainOut = 0.15f, ChainFling = 0.3f;   // s into the throw the chain appears; s it takes to reach the aim / come home
        // GW2's jump (standing / forward), fall (the apex loop, then the steady one) and landing (standing / into a
        // walk / into a run), 2026-11-08. They carry the jump arc in the body (the COG ~1.2 m up while airborne, down
        // again over the landing's first half; the root bone never moves): free (following) that IS the hop; riding,
        // the player's own jump lifts the rig, so the "|ride" copies have the arc taken out again (Nian pulled down
        // by the sampled saddle rise). Starts and stops: GW2's idle<->run / idle<->walk-back transitions.
        static readonly string[] AirClips = { "ummjumpb", "ummjumpb  f", "ummfallb04", "ummfallb  f04", "ummfallb08", "ummfallb  f08", "ummlandb   s", "ummlandwlk", "ummlandb  fs" };
        const float Go = 0.5f, Halt = 0.15f;   // m/s: moving off / come to a stop   // "|once": not looping; "|<x>": its own copy
        // 2026-11-09 (user: "don't make him instantly run when I start moving"): GW2 has no idle->walk clip, so every
        // start played the idle->run lunge (umtidlerunf) whatever her speed. Moving off under RunStart m/s (a walk, a
        // part-pushed VR stick; desktop's walk is 2, its run 4) cross-fades straight into the gait tree in WalkIn s,
        // and stopping from under it (PSpeed: VelocityMagnitude smoothed, so it still reads the speed of a moment
        // before -- the raw one is already 0 when the stop fires) cross-fades back without the run->idle skid.
        const float RunStart = 2.75f, WalkIn = 0.3f, SpeedRange = 10f; const string PSpeed = "GW2Mount/Speed";
        // Its voice (2026-11-08): skin 560's sound script 3106892 (gw2dat_cli model-export --sounds --sound-script
        // 3106892), the files in SoundDir. Two AudioSources only (user: audio sources are costly): Warclaw/Voice
        // (its throat) and Warclaw/Foley (chain, swoosh, thuds), each cue a VRCAnimatorPlayAudio on the clip's state
        // (one of the sound's variants at random, as GW2 rolls them), DelayInSeconds = the cue's second.
        public const string SoundDir = "Assets/CastlemistMounts/Musa/3106876/Sounds";
        static readonly (string sound, int[] files)[] Voice =
        {
            ("roar", new[] { 3106884, 3106885, 3106886 }), ("mounted", new[] { 3106887, 3106888, 3106889 }),
            ("yawn", new[] { 3106880, 3106881, 3106882, 3106883 }), ("bark", new[] { 3106879 }), ("barkalt", new[] { 3106890, 3106891 }),
            ("lick", new[] { 3106877, 3106878 }), ("attack", new[] { 1821028, 1821029, 1821030 }), ("sniff", new[] { 14733 }),
            ("swoosh", new[] { 52784, 52785, 52786, 52787 }), ("chain", new[] { 1632571, 1632572, 1632573, 1632574, 1632575 }),
            ("thud", new[] { 1007428, 1007429, 1007430, 1007431, 1007432 }),
        };
        static readonly string[] FoleySounds = { "thud", "swoosh", "chain" };
        // (clip key as the ride machine names its state, sound, seconds into the clip)
        static readonly (string clip, string sound, float at)[] Cues =
        {
            ("ummmount", "mounted", 0.3f), ("ummunmount w", "barkalt", 0f),
            ("umaengage", "roar", 0f), ("ummevade  f", "mounted", 0f),
            ("umrthrow", "attack", 0f), ("umrthrow", "swoosh", 0.1f), ("umatug", "chain", 0f),
            ("umapull", "chain", 0f), ("umapull", "mounted", 0.3f),
            ("umadig", "sniff", 0.3f), ("umadig", "sniff", 1.6f),
            ("ummfidgeta", "yawn", 0.5f), ("ummfidgetd", "yawn", 0.5f), ("ummfidgete", "yawn", 1f), ("ummidlelong", "yawn", 8f),
            ("ummfidgeth", "yawn", 1f), ("NianFidget", "yawn", 2f), ("ummfidgetg", "yawn", 3f),
            ("ummalert|once", "bark", 0.1f),
            ("NianFidget|pet", "lick", 0.3f), ("NianFidget|pet", "yawn", 3f),
            ("ummjumpb", "mounted", 0f), ("ummjumpb|ride", "mounted", 0f),
            ("ummlandb   s", "thud", 0.05f), ("ummlandb   s|ride", "thud", 0.05f),
        };

        /// A placement of the rig: the root's position source weights (hips / follow tip / attack target / stay spot),
        /// its facing's (follow tip / attack face / stay spot / stay face) and what is frozen in the world.
        class Pl
        {
            // position sources: hips / follow tip / attack target / stay spot; facing: tip / attack face / stay spot / stay face /
            // return face (from the target, home-ward: retTip or retSpot picks which home) / heel face (from the spot to the tip);
            // frozen in the world: the attack target, the stay spot, the rig itself (chain pull: it holds its ground)
            // runFrom / fRun: the rig on "Run From" (the frozen start of a run), facing "Run Face" (from there at the Goal);
            // rfFreeze: Run From frozen (else it tracks the rig's own position source); gTip / gSpot / gTarget: the Goal
            // off: dismissed -- the rig, the aim group, the follow chain, the seat and the air floor are switched OFF (nothing
            // ticks for anyone: no raycasts, constraints or PhysBones, 2026-11-09); ride: the seat / air floor group is on
            public float t, hips, tip, target, stay, runFrom, fTip, fTarget, fStay, fStayT, fReturn, fHeel, fRun, retTip, retSpot, freeze, stayFreeze, rigFreeze, spotTarget, rfFreeze, gTip, gSpot, gTarget, goalOn, off, ride;
            public Pl At(float at) { var c = (Pl)MemberwiseClone(); c.t = at; return c; }
        }
        static readonly Pl PlOff = new Pl { off = 1 }, PlNone = new Pl { ride = 1 }, PlHips = new Pl { hips = 1, ride = 1 },
            PlTip = new Pl { tip = 1, fTip = 1 }, PlTarget = new Pl { target = 1, fTarget = 1, freeze = 1 },
            PlTipFacing = new Pl { tip = 1, fTarget = 1, freeze = 1, rigFreeze = 1 },
            PlReturnA = new Pl { target = 1, fReturn = 1, retTip = 1, freeze = 1 }, PlReturnB = new Pl { tip = 1, fReturn = 1, retTip = 1, freeze = 1 },
            PlStay = new Pl { stay = 1, fStay = 1, stayFreeze = 1 }, PlStayTarget = new Pl { target = 1, fStayT = 1, freeze = 1, stayFreeze = 1 },
            PlStayFacing = new Pl { stay = 1, fStayT = 1, freeze = 1, stayFreeze = 1 },
            PlStayReturnA = new Pl { target = 1, fReturn = 1, retSpot = 1, freeze = 1, stayFreeze = 1 }, PlStayReturnB = new Pl { stay = 1, fReturn = 1, retSpot = 1, freeze = 1, stayFreeze = 1 },
            PlHeelA = new Pl { stay = 1, fHeel = 1, stayFreeze = 1 }, PlHeelB = new Pl { tip = 1, fHeel = 1, stayFreeze = 1 },
            // sent: at the frozen target, then the stay spot moved onto it (unfrozen a moment) and frozen there
            PlSent = new Pl { target = 1, fTarget = 1, freeze = 1 }, PlSentFromStay = new Pl { target = 1, fStayT = 1, freeze = 1 },
            PlSentSettle = new Pl { target = 1, fStay = 1, freeze = 1, spotTarget = 1 }, PlSentHold = new Pl { stay = 1, fStay = 1, freeze = 1, stayFreeze = 1, spotTarget = 1 },
            // driving: Aim = on Run From (frozen where it stands) while the target takes the live hit; Run = Run From ->
            // the target, frozen; Arrived = on the target, Run From catching up onto it (for the next leg)
            PlDriveAim = new Pl { runFrom = 1, fRun = 1, rfFreeze = 1, gTarget = 1, goalOn = 1 },
            PlDriveRunA = new Pl { runFrom = 1, fRun = 1, freeze = 1 }, PlDriveRunB = new Pl { target = 1, fRun = 1, freeze = 1 },
            PlDriveArrived = new Pl { target = 1, fRun = 1, freeze = 1, gTarget = 1 },
            // riding, a shot fired: the target frozen on it for the ability (the chain flies to it)
            PlRideFire = new Pl { freeze = 1, ride = 1 }, PlHipsFire = new Pl { hips = 1, freeze = 1, ride = 1 };
        // The saddle seat (VR, 2026-11-08): the only way VRChat carries a VR player -- view and all -- is a station.
        // Menu toggle "Saddle" (PSaddle) shows it while riding; click the saddle to sit, jump to get off. Avatar stations
        // exit on any walking input, so the menu joystick "Steer" (PDriveX / PDriveY) drives instead: it puts the seat
        // DriveStep m ahead of the rider (turned DriveTurn degrees) every frame and VRChat, keeping the rider at the
        // seat, carries them on (the station-offset trick GoGoLoco's fly moves by; speed scales with the frame rate).
        // The seat's height is the ground's (the ground ray) + SeatDesktop, MountA's height above the paws.
        const string PSaddle = "GW2Mount/Saddle", PDriveX = "GW2Mount/SteerX", PDriveY = "GW2Mount/SteerY";
        // the passenger's seat (user, 2026-11-08: others "couldn't see or sit on" it; it must not shake them, only ease them
        // up and down as the warclaw's angle changes, and keep them upright): the station is offered whenever the warclaw
        // is out (ridden or following; Saddle on by default), it sits on "Saddle Lag", a PhysBone bone with no gravity
        // that trails Drive with SaddlePull per frame (stretch allowed: it lags up and down too), position only -- its
        // rotation is Drive's, the rig's yaw, never the body's tilt or roll
        const float SaddlePull = 0.12f, SaddleLagDrop = 0.3f;
        const float DriveStep = 0.07f, DriveBack = 0.03f, DriveTurn = 2f;
        const string SeatParam = "GW2Mount/Seat";     // the seat ray (from the feet): _Distance to the ground below
        // The seat floor is GoGoLoco's fly floor: a station's thin box ON the avatar (it moves with the player, so a
        // player standing still on it stays up -- a floor fixed in the world held them only while moving, 2026-11-08),
        // Default layer, ImmobilizeForVehicle. Its height under the feet comes from the seat ray: below the seat it
        // sits SeatLift above the feet (lifting them a little every frame), at the seat (to SeatDrop above it) level
        // with them, higher up off (they fall to it).
        const float SeatLift = 0.05f, SeatDrop = 0.1f, SeatPlane = 0.02f;
        // v3 (2026-11-08, VR video: a 6 s climb through the warclaw, then a bob): far below, the floor pushes from
        // SeatPush above the feet; within SeatBand of the seat it sits SeatHover under the feet and never corrects
        // (GoGoLoco's hover: no feedback, no bob); past the band above, off (a fall).
        const float SeatPush = 0.4f, SeatBand = 0.15f, SeatHover = 0.04f;
        // VR ramp floor (2026-11-08, user: full-size warclaw, real saddle height, no playspace, no station): VRChat
        // never pushes a player up, but a player WALKS up a slope -- GoGoLoco's fly climbs on its floor tilted 32 deg.
        // So the floor riding under the feet tilts toward the way they walk: below the seat up (RampUp, to RampNear
        // above it, then easing off), flat at the seat, down to RampDown just above it (downhill), off past RampOff
        // (they fall back onto it). Walking on, it climbs onto the saddle and follows the ground's slopes.
        const float RampUp = 35f, RampDown = 15f, RampNear = 0.3f, RampEase = 0.15f, RampOff = 0.25f, RampSpeed = 0.5f;
        public const float SeatDesktop = 1.97f;  // m: GW2's MountA above the warclaw's paws
        public const float SeatVR = 1.07f;       // m: MountA less a standing hip height (tracked hips)
        const float RayUp = 0.3f, RayLength = 5f;
        // Feline Reflexes (GW2's warclaw mid-air jump): VRChat doesn't tell an avatar about a jump pressed in
        // the air, so at the top of each fall an "air floor" (the glider's floor trick) is pinned under the
        // feet; jumping off it is a real, detectable take-off. AirJumps extra jumps (a triple jump), then a
        // normal fall. Landing = the ground ray's hit within LandSlack of the seat.
        const int AirJumps = 2;
        const float AirFloorSize = 6f, AirStartBelow = 0.2f;
        // after a bounce the floor stays off AirCooldown s before the next fall may pin one (VelocityY dithers as
        // the player leaves the floor: a floor pinned again at once came up inside them and flung them, 2026-11-07)
        const float AirCooldown = 0.4f;
        // The floor holds still for AirHold s (a sinking or sideways-following floor flickered VRChat's grounded
        // state, so jumps registered ~15% of the time, and shoved the player out in random directions when it
        // moved into them, 2026-11-07); no jump by then: it vanishes, the fall goes on, no more floors till landing
        const float AirHold = 0.45f;
        const float FallSpeed = -0.5f, JumpSpeed = 1f;   // VelocityY (m/s): falling / took off again
        const float LandSlack = 0.25f, AirMinHeight = 0.6f; // m above the seat: landed / high enough for a floor
        const float SeatSize = 3f, SeatThick = 0.1f;
        const float SeatRise = 0.5f;           // s the seat floor takes to lift the rider from the ground to the saddle
        // paw grounding (FinalIK's grounder can't ship: VRChat strips scripts): rays under the front, back
        // and right paws (GW2's LeftHand/LeftFoot/RightHand action points, idle pose) set the warclaw's
        // height (front/back mean), pitch and roll. Airborne they stop, so the hits keep their take-off
        // offset below the rider and the warclaw rides along instead of dropping onto the ground below.
        const float PawFront = 0.8f, PawBack = -0.8f, PawSide = 0.45f, PawReach = 1f;
        // The paw rays start PawStep above the ground the centre ray found (not at the rider): a ledge or wall
        // taller than a step holds the ray's origin inside it, so it isn't taken for ground (in VRChat they
        // started ~2.3 m up and stood the warclaw on wall tops, 2026-11-07)
        const float PawStep = 0.5f;
        // first person: the warclaw's neck down from here shrinks to nothing in the wearer's own view (VRCHeadChop;
        // mirrors and others see it whole) -- seated, the camera was inside its mane
        const string HeadChopBone = "bone:Neck02";
        // AngularY is degrees/s (VRChat; the emulator's range is +-400, negative = turning left)
        const float TurnSlow = 45f, TurnFast = 120f, LeanFull = 90f;
        // The turn/lean trees read PTurn, not AngularY: AngularY smoothed (it jumps frame to frame) and
        // sign-flipped (TurnSign: in-game the raw sign turned the head the wrong way, 2026-11-07), clamped
        // to +-TurnRange. A local animated parameter (each controller smooths its own copy).
        const string PTurn = "GW2Mount/Turn", PTurnKeep = "GW2Mount/TurnKeep", PTurnTake = "GW2Mount/TurnTake";
        const float TurnSign = -1f, TurnRange = 200f, TurnSmooth = 0.08f;   // per frame: ~0.2 s to settle
        const float BackWalk = 1.5f, BackRun = 4f;
        // summon / dismiss (castlemist's dissolve on GW2's clips): the warclaw rises SummonDepth m out of the
        // ground over SummonRise s while undissolving over SummonFade s; on dismount it plays GW2's dive into
        // the ground ("ummunmount w") and dissolves from DismissFadeAt to DismissFadeEnd s
        const float SummonDepth = 2f, SummonRise = 0.5f, SummonFade = 0.7f, DismissFadeAt = 0.25f, DismissFadeEnd = 1.0f;
        const float RiderLetGo = 0.3f;         // s: the rider leaves the saddle as the warclaw dives
        const string DissolveNoise = "Assets/Castlemist/Shaders/CastlemistDissolveNoise.png";
        static readonly (string mount, string rider) MountClip = ("ummmount", "ummmount");
        static readonly (string mount, string rider) DismountClip = ("ummunmount w", "ummunmount_w");
        // VelocityMagnitude (m/s) each gait sits at in the speed trees
        static readonly (string mount, string rider, float speed)[] Gaits =
        {
            ("ummidle", "ummidle", 0f), ("ummwalk   f", "ummwalk_f", 1.5f), ("ummrun    f", "ummrun_f", 3.5f), ("ummsprint f", "ummsprint_f", 6f),
        };
        // GW2's lean cycles, per gait above (walk, run, sprint): the warclaw's are additive poses over its
        // "zeroadd" (an additive layer); the rider's are whole cycles of the gait leaning (null: none).
        static readonly (string mountL, string mountR, string riderL, string riderR)[] Leans =
        {
            ("ummleanwlkla", "ummleanwlkra", null, null),
            ("ummleanrunla", "ummleanrunra", "ummleanrunl", "ummleanrunr"),
            ("ummleansptla", "ummleansptra", "ummleansptl", "ummleansptr"),
        };
        // turning on the spot (slow, fast) and walking backwards
        static readonly (string mount, string rider)[] TurnL = { ("ummturn   l04", "ummturn_l04"), ("ummturn   l08", "ummturn_l08") };
        static readonly (string mount, string rider)[] TurnR = { ("ummturn   r04", "ummturn_r04"), ("ummturn   r08", "ummturn_r08") };
        static readonly (string mount, string rider) WalkBack = ("ummwalk   b", "ummwalk_b");
        // one-shots: (state, ability value, mount clips, the rider's seated pose meanwhile). The rider stays
        // seated and the saddle carries her: the race's same-named rider clips are not the warclaw's (its
        // umaengage is GW2's engage, which leaps off; the chain clips stand her ~1.5 m above MountA).
        static readonly (string state, int value, string[] mount, string rider)[] Abilities =
        {
            ("Dash", 1, new[] { "ummevade  f" }, "ummrun_f"),
            ("Pounce", 2, new[] { "umaengage" }, "ummrun_f"),
            ("Chain Pull", 3, new[] { "umrthrow", "umatug", "umapull" }, "ummidle"),
            ("Dig", 4, new[] { "umadig" }, "ummidle"),
        };
        static readonly string[] Locomotion = { "VelocityMagnitude", "VelocityX", "VelocityZ", "AngularY" };
        static Dictionary<string, float> mountLength = new Dictionary<string, float>();

        [MenuItem("Castlemist/Avatar/Add GW2 Warclaw to Selected Avatar")]
        static void AddToSelected()
        {
            var avatar = Selection.activeGameObject ? Selection.activeGameObject.GetComponentInParent<VRCAvatarDescriptor>(true) : null;
            if (avatar == null) { EditorUtility.DisplayDialog("GW2 Warclaw", "Select an avatar (VRC Avatar Descriptor) in the scene.", "OK"); return; }
            Debug.Log(Build(avatar));
        }

        public static string Build(VRCAvatarDescriptor avatar)
        {
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(MountPrefab);
            if (prefab == null) return "GW2 Warclaw: no " + MountPrefab;
            LoopRiderGaits();
            Dictionary<string, AnimationClip> mclips = Clips(MountFbx), rclips = Clips(RiderFbx);
            mountLength = mclips.ToDictionary(kv => kv.Key, kv => kv.Value.length);
            if (mclips.Count == 0 || rclips.Count == 0) return "GW2 Warclaw: mount or rider clips missing";
            // (2026-11-09: a build that ran while the mount FBX was still reimporting copied clips without a single bone
            // curve -- the warclaw stood frozen; refuse to build from such clips)
            if (mclips.TryGetValue(Gaits[0].mount, out var probe) && AnimationUtility.GetCurveBindings(probe).Count(b => b.type == typeof(Transform)) < 500)
                return "GW2 Warclaw: the mount clips carry (almost) no bone curves -- is " + MountFbx + " imported as Humanoid (it must be Generic) or still importing? Not built";
            var notes = new List<string>();

            Transform av = avatar.transform;
            Transform old = av.Find(RootName);
            if (old != null) Undo.DestroyObjectImmediate(old.gameObject);
            var root = new GameObject(RootName).transform;
            Undo.RegisterCreatedObjectUndo(root.gameObject, "GW2 Warclaw");
            root.SetParent(av, false);
            Vector3 s = av.lossyScale;
            root.localScale = new Vector3(1 / s.x, 1 / s.y, 1 / s.z);
            // Constraint depth (2026-11-08, user: 93): the top object is unconstrained (the VRCFury host, at the
            // player: Seat, Air Pin / Floor, the Follow chain and the Aim group live here); "Rig" below it carries
            // the placement constraints and everything that goes where the warclaw goes. Nothing the Rig's own
            // constraints read (Attack Target, Stay Spot, the aim ray) sits under it: that was a dependency cycle,
            // and the SDK counted the whole avatar as one chain. 14 constraints (the desktop rider attach kept).
            Transform rig = Child(root, "Rig");
            // VR: VRChat's avatar root trails the head (it catches up in steps), so a rig under it sat beside the
            // rider and lurched with every head move (2026-11-08). Riding in VR the whole rig follows the tracked hips
            // across the ground (X, Z; its height stays the paw rays'); the "GW2 Warclaw VR Follow" layer weighs it in.
            var anim = avatar.GetComponent<Animator>();
            Transform hipsBone = anim != null && anim.isHuman ? anim.GetBoneTransform(HumanBodyBones.Hips) : null;
            if (hipsBone == null) notes.Add("no humanoid hips: no VR follow");
            // (NOT the hips' yaw: VR hips are estimated from the head, so a mount turning with them spun under the
            // rider with every head turn -- motion sickness, 2026-11-08. Riding it turns with the root.)

            // the follower chain: outside the rig (the rig goes where its tip is); slack PhysBone, no gravity
            Transform oldChain = av.Find(RootName + " Follow");
            if (oldChain != null) Undo.DestroyObjectImmediate(oldChain.gameObject);
            // "Follow" is the animated carrier (the Follow Side radial slides its x); the PhysBone's root is its child
            // "Follow Root" -- a PhysBone restores its root's local pose every frame, so animating the root itself did
            // nothing (measured 2026-11-08)
            Transform carrier = Child(root, "Follow");
            carrier.localPosition = FollowCarrier(FollowDefault);
            Transform chain = Child(carrier, "Follow Root");
            Transform fMid = Child(chain, "Follow Mid"); fMid.localPosition = new Vector3(0, 0, -FollowBack / 2);
            Transform fTip = Child(fMid, "Follow Tip"); fTip.localPosition = new Vector3(0, 0, -FollowBack / 2);
            var pb = chain.gameObject.AddComponent<VRC.SDK3.Dynamics.PhysBone.Components.VRCPhysBone>();
            pb.rootTransform = chain; pb.integrationType = VRC.Dynamics.VRCPhysBoneBase.IntegrationType.Simplified;
            pb.pull = 0.03f; pb.spring = 0.1f; pb.stiffness = 0; pb.gravity = 0; pb.immobile = 0;
            pb.allowCollision = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
            pb.allowGrabbing = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
            pb.allowPosing = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
            pb.maxStretch = 0; pb.limitType = VRC.Dynamics.VRCPhysBoneBase.LimitType.None;
            // the attack's facing: at the tip, looking at the attack target (yaw only is taken)
            Transform attackFace = Child(fTip, "Attack Face");   // at the tip (its child), looking at the attack target

            // the attack target (frozen on the aim hit while attacking) and the stay spot (on the follow tip; frozen in
            // the world while staying) with its facing toward the aim: children of the root, as the root's own
            // constraint sources -- frozen they are world poses, so no cycle (Attack Target worked so, 2026-11-08)
            Transform aimG = Child(root, "Aim");
            Transform attackTarget = Child(aimG, "Attack Target");
            Transform staySpot = Child(aimG, "Stay Spot");
            var ssc = staySpot.gameObject.AddComponent<VRCParentConstraint>();
            ssc.Sources.Add(new VRCConstraintSource { SourceTransform = fTip, Weight = 1 });
            ssc.Sources.Add(new VRCConstraintSource { SourceTransform = attackTarget, Weight = 0 });   // "go there": the spot set to the aim
            ssc.IsActive = true; ssc.Locked = true;
            Transform stayFace = Child(staySpot, "Stay Face");
            var sfa = stayFace.gameObject.AddComponent<VRCAimConstraint>();
            sfa.Sources.Add(new VRCConstraintSource { SourceTransform = attackTarget, Weight = 1 });
            sfa.AimAxis = Vector3.forward; sfa.UpAxis = Vector3.up; sfa.WorldUp = VRCConstraintBase.WorldUpType.SceneUp;
            sfa.IsActive = true; sfa.Locked = true;

            var place = rig.gameObject.AddComponent<VRCPositionConstraint>();
            // A rigid PhysBone follower of a bone: a PhysBone bone is no constraint, so a constraint reading it doesn't
            // depend on the bone's own constraints (the rider attach: armature <- Rider Anchor <- saddle under the rig).
            // Reading the hips and the aim pivots through such proxies cuts the rig <-> rider dependency cycle, which
            // VRChat otherwise solves partly a frame late (user, 2026-11-08: the FX moved before the body did).
            // PhysBones are solved before constraints, so in VR (tracked bones) the proxy is current.
            Transform Rigid(Transform bone, string n)
            {
                foreach (Transform c in bone.Cast<Transform>().ToArray()) if (c.name == n) Undo.DestroyObjectImmediate(c.gameObject);
                Transform r = Child(bone, n); Transform proxy = Child(r, n + " Proxy"); proxy.localPosition = new Vector3(0, 0, 0.01f);
                var rpb = r.gameObject.AddComponent<VRC.SDK3.Dynamics.PhysBone.Components.VRCPhysBone>();
                rpb.rootTransform = r; rpb.integrationType = VRC.Dynamics.VRCPhysBoneBase.IntegrationType.Simplified;
                rpb.pull = 1; rpb.spring = 0; rpb.stiffness = 1; rpb.gravity = 0; rpb.immobile = 1; rpb.maxStretch = 0;
                rpb.limitType = VRC.Dynamics.VRCPhysBoneBase.LimitType.None;
                rpb.allowCollision = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
                rpb.allowGrabbing = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
                rpb.allowPosing = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
                return proxy;
            }
            place.Sources.Add(new VRCConstraintSource { SourceTransform = hipsBone != null ? Rigid(hipsBone, RootName + " Hips") : av, Weight = 1 });
            place.Sources.Add(new VRCConstraintSource { SourceTransform = fTip, Weight = 0 });
            place.Sources.Add(new VRCConstraintSource { SourceTransform = attackTarget, Weight = 0 });
            place.Sources.Add(new VRCConstraintSource { SourceTransform = staySpot, Weight = 0 });
            place.AffectsPositionX = true; place.AffectsPositionY = false; place.AffectsPositionZ = true;
            place.PositionAtRest = Vector3.zero; place.PositionOffset = Vector3.zero;
            place.GlobalWeight = 0; place.IsActive = true; place.Locked = true;
            // running home it faces the way it runs: Return Face (at the frozen target) aims at the follow tip or the stay
            // spot (its two aim sources, weighted by the clips); Heel Face (at the stay spot) aims at the tip
            Transform returnFace = Child(attackTarget, "Return Face");
            var rfa = returnFace.gameObject.AddComponent<VRCAimConstraint>();
            rfa.Sources.Add(new VRCConstraintSource { SourceTransform = fTip, Weight = 1 });
            rfa.Sources.Add(new VRCConstraintSource { SourceTransform = staySpot, Weight = 0 });
            rfa.AimAxis = Vector3.forward; rfa.UpAxis = Vector3.up; rfa.WorldUp = VRCConstraintBase.WorldUpType.SceneUp; rfa.IsActive = true; rfa.Locked = true;
            Transform heelFace = Child(staySpot, "Heel Face");
            var hfa = heelFace.gameObject.AddComponent<VRCAimConstraint>();
            hfa.Sources.Add(new VRCConstraintSource { SourceTransform = fTip, Weight = 1 });
            hfa.AimAxis = Vector3.forward; hfa.UpAxis = Vector3.up; hfa.WorldUp = VRCConstraintBase.WorldUpType.SceneUp; hfa.IsActive = true; hfa.Locked = true;

            var face = rig.gameObject.AddComponent<VRCRotationConstraint>();
            face.Sources.Add(new VRCConstraintSource { SourceTransform = fTip, Weight = 1 });
            face.Sources.Add(new VRCConstraintSource { SourceTransform = attackFace, Weight = 0 });
            face.Sources.Add(new VRCConstraintSource { SourceTransform = staySpot, Weight = 0 });
            face.Sources.Add(new VRCConstraintSource { SourceTransform = stayFace, Weight = 0 });
            face.Sources.Add(new VRCConstraintSource { SourceTransform = returnFace, Weight = 0 });
            face.Sources.Add(new VRCConstraintSource { SourceTransform = heelFace, Weight = 0 });
            face.AffectsRotationX = false; face.AffectsRotationY = true; face.AffectsRotationZ = false;
            face.RotationAtRest = Vector3.zero; face.GlobalWeight = 0; face.IsActive = true; face.Locked = true;

            // the aim: a ray from the right hand (VR: along the hand to the fingers) or the head (desktop: ahead),
            // AimStart m out (clear of the wearer's own capsule); its hit, and the attack target frozen on it
            Transform headB = anim != null && anim.isHuman ? anim.GetBoneTransform(HumanBodyBones.Head) : null;
            Transform aimHand = null, aimHandL = null, aimHead = null;
            // VR: along the index finger itself (user, 2026-11-08) -- a pivot on the proximal bone, pointing proximal ->
            // distal, so finger tracking steers it; the hand -> finger line when the finger bones are missing. The
            // right hand aims free, the left riding (user: the right keeps her weapons).
            Transform AimPivot(HumanBodyBones handBone, HumanBodyBones prox, HumanBodyBones inter, HumanBodyBones dist)
            {
                Transform hb = anim.GetBoneTransform(handBone); if (hb == null) return null;
                Transform fb = anim.GetBoneTransform(prox);
                Transform tipB = anim.GetBoneTransform(dist) ?? anim.GetBoneTransform(inter);
                Transform aimBone = fb != null && tipB != null ? fb : hb;
                Vector3 aimDir = fb != null && tipB != null ? tipB.position - fb.position : fb != null ? fb.position - hb.position : av.forward;
                foreach (var bone in new[] { hb, fb }.Where(b => b != null))
                    foreach (Transform c in bone.Cast<Transform>().ToArray()) if (c.name == RootName + " Aim") Undo.DestroyObjectImmediate(c.gameObject);
                var t = new GameObject(RootName + " Aim").transform; t.SetParent(aimBone, false);
                t.rotation = Quaternion.LookRotation(aimDir.normalized, av.up);
                return Rigid(t, "Rigid");
            }
            if (anim != null && anim.isHuman && headB != null)
            {
                aimHand = AimPivot(HumanBodyBones.RightHand, HumanBodyBones.RightIndexProximal, HumanBodyBones.RightIndexIntermediate, HumanBodyBones.RightIndexDistal);
                aimHandL = AimPivot(HumanBodyBones.LeftHand, HumanBodyBones.LeftIndexProximal, HumanBodyBones.LeftIndexIntermediate, HumanBodyBones.LeftIndexDistal);
                foreach (Transform c in headB.Cast<Transform>().ToArray()) if (c.name == RootName + " Aim") Undo.DestroyObjectImmediate(c.gameObject);
                aimHead = new GameObject(RootName + " Aim").transform; aimHead.SetParent(headB, false);
                aimHead.rotation = Quaternion.LookRotation(av.forward, av.up);
                aimHead = Rigid(aimHead, "Rigid");
            }
            if (aimHand == null) notes.Add("no humanoid hand/head: no attack aim");
            Transform aimRay = Child(aimG, "Aim Ray");
            Transform aimHit = Child(aimG, "Aim Hit");
            // the runs' anchors: "Run From" tracks the rig's own anchor (tip / spot / target) and is frozen for a run (its
            // start); "Goal" is set to the run's destination; the proximity contact between them is the run's distance
            // (the AAP layer makes the glide speed of it). "Run Face" (at Run From) looks at the Goal: the way it runs.
            Transform runFrom = Child(aimG, "Run From");
            var rfc = runFrom.gameObject.AddComponent<VRCParentConstraint>();
            rfc.Sources.Add(new VRCConstraintSource { SourceTransform = fTip, Weight = 1 });
            rfc.Sources.Add(new VRCConstraintSource { SourceTransform = staySpot, Weight = 0 });
            rfc.Sources.Add(new VRCConstraintSource { SourceTransform = attackTarget, Weight = 0 });
            rfc.IsActive = true; rfc.Locked = true;
            Transform goal = Child(aimG, "Goal");
            var gc = goal.gameObject.AddComponent<VRCParentConstraint>();
            gc.Sources.Add(new VRCConstraintSource { SourceTransform = fTip, Weight = 1 });
            gc.Sources.Add(new VRCConstraintSource { SourceTransform = staySpot, Weight = 0 });
            gc.Sources.Add(new VRCConstraintSource { SourceTransform = attackTarget, Weight = 0 });
            gc.IsActive = true; gc.Locked = true;
            // Run Face (RunEye up, so the ray clears the ground) aims at Goal Eye; its ray measures the run
            Transform runFace = Child(runFrom, "Run Face"); runFace.localPosition = new Vector3(0, RunEye, 0);
            // (a SOLID sphere: VRCRaycast ignores triggers, measured 2026-11-08; on only during a run, so it can't shove anyone)
            Transform goalEye = Child(goal, "Goal Eye"); goalEye.localPosition = new Vector3(0, RunEye, 0);
            var gsc = goalEye.gameObject.AddComponent<SphereCollider>(); gsc.radius = 0.2f; gsc.isTrigger = false; gsc.enabled = false;
            var rfa2 = runFace.gameObject.AddComponent<VRCAimConstraint>();
            rfa2.Sources.Add(new VRCConstraintSource { SourceTransform = goalEye, Weight = 1 });
            rfa2.AimAxis = Vector3.forward; rfa2.UpAxis = Vector3.up; rfa2.WorldUp = VRCConstraintBase.WorldUpType.SceneUp; rfa2.IsActive = true; rfa2.Locked = true;
            {
                var rr = runFace.gameObject.AddComponent<VRCRaycast>();
                rr.RaycastDirection = Vector3.forward; rr.Distance = RunRayMax; rr.ApplyTransformScale = false;
                // HitPlayers: in-game (and in the emulator) every avatar object sits on PlayerLocal, which only the players
                // mode hits -- and only SOLID colliders; worlds are left out so a wall behind never stands in for the goal
                rr.RaycastCollisionMode = VRCRaycast.CollisionMode.HitPlayers;
                rr.ResultTransform = Child(runFace, "Run Hit"); rr.ApplyRotation = false;
                rr.BehaviorOnMiss = VRCRaycast.MissBehavior.SnapToEnd;
                rr.Parameter = PRunRay;
            }
            place.Sources.Add(new VRCConstraintSource { SourceTransform = runFrom, Weight = 0 });      // source4: a run's start
            face.Sources.Add(new VRCConstraintSource { SourceTransform = runFace, Weight = 0 });       // source6: a run's facing
            if (aimHand != null)
            {
                var arc = aimRay.gameObject.AddComponent<VRCParentConstraint>();
                arc.Sources.Add(new VRCConstraintSource { SourceTransform = aimHead, Weight = 1 });
                arc.Sources.Add(new VRCConstraintSource { SourceTransform = aimHand, Weight = 0 });
                arc.Sources.Add(new VRCConstraintSource { SourceTransform = aimHandL != null ? aimHandL : aimHand, Weight = 0 });   // source2: the left hand (riding)
                arc.IsActive = true; arc.Locked = true;
                // the reticle: the hit dropped onto the ground ("Aim Mark"), a flat disc per command (its colour), off until aimed
                Transform markRay = Child(aimHit, "Mark Ray"); markRay.localPosition = new Vector3(0, MarkUp, 0);
                var mrc = markRay.gameObject.AddComponent<VRCRaycast>();
                mrc.RaycastDirection = Vector3.down; mrc.Distance = MarkDrop; mrc.ApplyTransformScale = false;
                mrc.RaycastCollisionMode = VRCRaycast.CollisionMode.HitWorlds;
                Transform mark = Child(aimG, "Aim Mark");
                mrc.ResultTransform = mark; mrc.ApplyRotation = false; mrc.BehaviorOnMiss = VRCRaycast.MissBehavior.SnapToEnd;
                for (int i = 0; i < CmdColors.Length; i++)
                {
                    Transform q = Child(mark, "Reticle " + (i + 1));
                    q.localEulerAngles = new Vector3(90, 0, 0); q.localPosition = new Vector3(0, 0.02f, 0); q.localScale = Vector3.one * ReticleSize;
                    var rmf = q.gameObject.AddComponent<MeshFilter>(); rmf.sharedMesh = Resources.GetBuiltinResource<Mesh>("Quad.fbx");
                    var rmr = q.gameObject.AddComponent<MeshRenderer>(); rmr.sharedMaterial = ReticleMaterial(i, notes);
                    rmr.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off; rmr.receiveShadows = false; rmr.lightProbeUsage = UnityEngine.Rendering.LightProbeUsage.Off;
                    q.gameObject.SetActive(false);
                }
                Transform rayStart = Child(aimRay, "Aim Start"); rayStart.localPosition = new Vector3(0, 0, AimStart);
                // the beam: the chain strip from the ray's start along the ray to "Beam Reach" (on the hit), off until aimed
                Transform beam = Child(aimRay, "Beam"); beam.localPosition = new Vector3(0, 0, AimStart); beam.localScale = new Vector3(BeamWidth, BeamWidth, 1);
                Transform beamReach = Child(beam, "Beam Reach");
                var brc = beamReach.gameObject.AddComponent<VRCPositionConstraint>();
                brc.Sources.Add(new VRCConstraintSource { SourceTransform = aimHit, Weight = 1 }); brc.IsActive = true; brc.Locked = true;
                var bsmr = beam.gameObject.AddComponent<SkinnedMeshRenderer>();
                bsmr.sharedMesh = ChainMesh(); bsmr.bones = new[] { beam, beamReach }; bsmr.rootBone = beam;
                bsmr.localBounds = new Bounds(new Vector3(0, 0, AimRange / 2), new Vector3(2, 2, AimRange + 2)); bsmr.updateWhenOffscreen = false;
                bsmr.sharedMaterial = BeamMaterial(notes); bsmr.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off; bsmr.receiveShadows = false;
                bsmr.lightProbeUsage = UnityEngine.Rendering.LightProbeUsage.Off;
                beam.gameObject.SetActive(false);
                var arr = rayStart.gameObject.AddComponent<VRCRaycast>();
                arr.RaycastDirection = Vector3.forward; arr.Distance = AimRange; arr.ApplyTransformScale = false;
                arr.RaycastCollisionMode = VRCRaycast.CollisionMode.HitWorlds;   // not players: in-game our own seat box is a "player" collider
                arr.ResultTransform = aimHit; arr.ApplyRotation = false;
                arr.BehaviorOnMiss = VRCRaycast.MissBehavior.DoNothing;
                arr.Parameter = AimParam;
                var atc = attackTarget.gameObject.AddComponent<VRCParentConstraint>();
                atc.Sources.Add(new VRCConstraintSource { SourceTransform = aimHit, Weight = 1 });
                atc.IsActive = true; atc.Locked = true;
                var afa = attackFace.gameObject.AddComponent<VRCAimConstraint>();
                afa.Sources.Add(new VRCConstraintSource { SourceTransform = attackTarget, Weight = 1 });
                afa.AimAxis = Vector3.forward; afa.UpAxis = Vector3.up; afa.WorldUp = VRCConstraintBase.WorldUpType.SceneUp;
                afa.IsActive = true; afa.Locked = true;
            }

            Transform ground = Child(rig, "Ground");
            // the centre ray starts RayUp above "Ground Ray Base": the rider (at rest), or -- riding on the
            // ground, GlobalWeight 1 from the Jump layer -- PawStep above the last ground it found, so a ledge
            // or wall top under the rider isn't taken for ground (it lifted the seat onto them, 2026-11-07).
            // Airborne it is the rider's again (the landing and Feline Reflexes tests measure from there).
            Transform rayBase = Child(rig, "Ground Ray Base");
            var rbc = rayBase.gameObject.AddComponent<VRCPositionConstraint>();
            rbc.Sources.Add(new VRCConstraintSource { SourceTransform = ground, Weight = 1 });
            rbc.AffectsPositionX = false; rbc.AffectsPositionY = true; rbc.AffectsPositionZ = false;
            rbc.PositionAtRest = Vector3.zero; rbc.PositionOffset = new Vector3(0, PawStep - RayUp, 0);
            rbc.GlobalWeight = 0; rbc.IsActive = true; rbc.Locked = true;
            Transform ray = Child(rayBase, "Ground Ray");
            ray.localPosition = new Vector3(0, RayUp, 0);
            var rc = ray.gameObject.AddComponent<VRCRaycast>();
            rc.RaycastDirection = Vector3.down; rc.Distance = RayLength; rc.ApplyTransformScale = false;
            rc.RaycastCollisionMode = VRCRaycast.CollisionMode.HitWorlds;
            rc.ResultTransform = ground; rc.ApplyRotation = false;
            rc.BehaviorOnMiss = VRCRaycast.MissBehavior.SnapToEnd;
            rc.Parameter = GroundParam;

            // the saddle station's height: off the ground ray's base (ground + PawStep - RayUp while riding on the ground)
            Transform driveHeight = Child(rayBase, "Drive Height");
            driveHeight.localPosition = new Vector3(0, SeatDesktop - (PawStep - RayUp), 0);
            Transform drive = Child(driveHeight, "Drive");
            Transform saddleSpring = Child(drive, "Saddle Spring");
            Transform saddleLag = Child(saddleSpring, "Saddle Lag"); saddleLag.localPosition = new Vector3(0, -SaddleLagDrop, 0);
            var spb = saddleSpring.gameObject.AddComponent<VRC.SDK3.Dynamics.PhysBone.Components.VRCPhysBone>();
            spb.rootTransform = saddleSpring; spb.integrationType = VRC.Dynamics.VRCPhysBoneBase.IntegrationType.Simplified;
            spb.pull = SaddlePull; spb.spring = 0; spb.stiffness = 0; spb.gravity = 0; spb.immobile = 0;
            spb.maxStretch = 1; spb.maxSquish = 0.9f; spb.stretchMotion = 1; spb.limitType = VRC.Dynamics.VRCPhysBoneBase.LimitType.None;
            spb.allowCollision = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
            spb.allowGrabbing = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
            spb.allowPosing = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
            Transform saddle = Child(drive, "Saddle Station");
            var spc = saddle.gameObject.AddComponent<VRCPositionConstraint>();
            spc.Sources.Add(new VRCConstraintSource { SourceTransform = saddleLag, Weight = 1 });
            spc.PositionAtRest = Vector3.zero; spc.PositionOffset = new Vector3(0, SaddleLagDrop, 0); spc.IsActive = true; spc.Locked = true;
            saddle.gameObject.layer = PlayerLocalLayer;
            var sbox = saddle.gameObject.AddComponent<BoxCollider>();
            sbox.size = new Vector3(0.9f, 0.7f, 1.2f); sbox.center = new Vector3(0, 0.2f, 0);
            sbox.isTrigger = true; sbox.enabled = true;             // the click area: MUST be on at upload (VRChat docs: a station whose box is off at upload never works); FX turns it off unless Saddle
            var sst = saddle.gameObject.AddComponent<VRCStation>();
            sst.PlayerMobility = VRC.SDKBase.VRCStation.Mobility.Immobilize; sst.seated = true; sst.canUseStationFromStation = false;
            sst.stationEnterPlayerLocation = Child(saddle, "Enter");
            Transform sexit = Child(saddle, "Exit"); sexit.localPosition = new Vector3(1.2f, 0, 0);   // off to the right
            sst.stationExitPlayerLocation = sexit;

            Transform seat = Child(root, "Seat"); seat.gameObject.layer = PlayerLocalLayer;
            var box = seat.gameObject.AddComponent<BoxCollider>();
            box.size = new Vector3(SeatSize, SeatPlane, SeatSize); box.center = new Vector3(0, -SeatPlane / 2, 0);
            box.isTrigger = true; box.enabled = false;
            var st = seat.gameObject.AddComponent<VRCStation>();
            st.PlayerMobility = VRC.SDKBase.VRCStation.Mobility.ImmobilizeForVehicle;
            st.seated = true; st.canUseStationFromStation = false;
            // (a child of the top object: centred on the player with no constraint; the seat ray likewise)
            // the seat ray: from just above the feet straight down (the seat floor's height)
            Transform seatRay = Child(root, "Seat Ray");
            seatRay.localPosition = new Vector3(0, RayUp, 0);
            var src2 = seatRay.gameObject.AddComponent<VRCRaycast>();
            src2.RaycastDirection = Vector3.down; src2.Distance = RayLength; src2.ApplyTransformScale = false;
            src2.RaycastCollisionMode = VRCRaycast.CollisionMode.HitWorlds;
            src2.ResultTransform = Child(root, "Seat Hit"); src2.ApplyRotation = false;
            src2.BehaviorOnMiss = VRCRaycast.MissBehavior.SnapToEnd;
            src2.Parameter = SeatParam;
            st.stationEnterPlayerLocation = Child(seat, "Enter"); st.stationExitPlayerLocation = Child(seat, "Exit");

            // paw rays (on while riding and grounded: GW2 Warclaw Jump) -> Paw Hit F/B/R, children of the
            // root, so a stopped ray's hit moves with the rider at its last offset. A miss leaves it there.
            Transform pawRays = Child(rayBase, "Paw Rays");     // height: the ground's (the base less its own lift)
            pawRays.localPosition = new Vector3(0, -(PawStep - RayUp), 0);
            Transform PawRay(string n, float x, float z)
            {
                Transform hit = Child(rig, "Paw Hit " + n);
                hit.localPosition = new Vector3(x, -SeatDesktop, z);
                Transform r = Child(pawRays, "Paw Ray " + n);
                r.localPosition = new Vector3(x, PawStep, z);
                var prc = r.gameObject.AddComponent<VRCRaycast>();
                prc.RaycastDirection = Vector3.down; prc.Distance = PawStep + PawReach; prc.ApplyTransformScale = false;
                prc.RaycastCollisionMode = VRCRaycast.CollisionMode.HitWorlds;
                prc.ResultTransform = hit; prc.ApplyRotation = false;
                prc.BehaviorOnMiss = VRCRaycast.MissBehavior.DoNothing;
                return hit;
            }
            Transform pawF = PawRay("F", 0, PawFront), pawB = PawRay("B", 0, PawBack), pawR = PawRay("R", PawSide, 0);

            // Feline Reflexes' air floor: Air Pin (frozen in the world on each fall) / Air Sink / Air Floor (solid
            // for AirHold s at the top of each fall with jumps left; still in the world)
            Transform airPin = Child(root, "Air Pin");
            var apc = airPin.gameObject.AddComponent<VRCParentConstraint>();
            apc.Sources.Add(new VRCConstraintSource { SourceTransform = av, Weight = 1 });
            apc.IsActive = true; apc.Locked = true;
            Transform airSink = Child(airPin, "Air Sink");
            Transform airFloor = Child(root, "Air Floor");
            airFloor.localPosition = new Vector3(0, -SeatHover, 0); airFloor.gameObject.layer = PlayerLocalLayer;
            // the floor sits on Air Sink: with the pin frozen it holds still in the world where the fall began
            // (2026-11-09, user: "the collider doesn't disappear after a jump, it runs in the air and never drops" --
            // the floor was a child of the player-following object, so it rode along under the feet and caught her at
            // every apex; a floor that moves with the feet IS a floor she can never fall off)
            var afc = airFloor.gameObject.AddComponent<VRCPositionConstraint>();
            afc.Sources.Add(new VRCConstraintSource { SourceTransform = airSink, Weight = 1 });
            afc.IsActive = true; afc.Locked = true;
            var abox = airFloor.gameObject.AddComponent<BoxCollider>();
            abox.size = new Vector3(AirFloorSize, SeatPlane, AirFloorSize); abox.center = new Vector3(0, -SeatPlane / 2, 0);
            abox.isTrigger = true; abox.enabled = false;
            var ast = airFloor.gameObject.AddComponent<VRCStation>();
            ast.PlayerMobility = VRC.SDKBase.VRCStation.Mobility.ImmobilizeForVehicle;
            ast.seated = true; ast.canUseStationFromStation = false;
            ast.stationEnterPlayerLocation = Child(airFloor, "Enter"); ast.stationExitPlayerLocation = Child(airFloor, "Exit");
            pawRays.gameObject.SetActive(false);

            // Warclaw: height = the front/back hits' mean; Tilt pitches it to aim at the front hit; Roll turns
            // its right side to the right hit, keeping Tilt's up
            Transform holder = Child(rig, "Warclaw");
            var pc = holder.gameObject.AddComponent<VRCPositionConstraint>();
            pc.Sources.Add(new VRCConstraintSource { SourceTransform = pawF, Weight = 0.5f });
            pc.Sources.Add(new VRCConstraintSource { SourceTransform = pawB, Weight = 0.5f });
            pc.AffectsPositionX = false; pc.AffectsPositionY = true; pc.AffectsPositionZ = false;
            pc.IsActive = true; pc.Locked = true;
            Transform tilt = Child(holder, "Tilt");
            var pitch = tilt.gameObject.AddComponent<VRCAimConstraint>();
            pitch.Sources.Add(new VRCConstraintSource { SourceTransform = pawF, Weight = 1 });
            pitch.AimAxis = Vector3.forward; pitch.UpAxis = Vector3.up; pitch.WorldUp = VRCConstraintBase.WorldUpType.SceneUp;
            pitch.IsActive = true; pitch.Locked = true;
            Transform rollT = Child(tilt, "Roll");
            var roll = rollT.gameObject.AddComponent<VRCAimConstraint>();
            roll.Sources.Add(new VRCConstraintSource { SourceTransform = pawR, Weight = 1 });
            roll.AimAxis = Vector3.right; roll.UpAxis = Vector3.up; roll.WorldUp = VRCConstraintBase.WorldUpType.ObjectRotationUp;
            roll.WorldUpTransform = tilt; roll.WorldUpVector = Vector3.up;
            roll.IsActive = true; roll.Locked = true;
            var mount = (GameObject)PrefabUtility.InstantiatePrefab(prefab, rollT);
            mount.name = "Nian";
            mount.transform.localPosition = Vector3.zero;   // rotation and scale stay the prefab's (upright, metres)
            Transform neck = mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == HeadChopBone);
            if (neck != null)
            {
                var chop = rig.gameObject.AddComponent<VRCHeadChop>();
                chop.targetBones = new[] { new VRCHeadChop.HeadChopBone { transform = neck, scaleFactor = 0, applyCondition = VRCHeadChop.HeadChopBone.ApplyCondition.NonVrOnly } };
            }
            else notes.Add("no " + HeadChopBone + ": the mane stays in the first-person view");
            // touch (every client runs the same contacts off the synced poses): anyone's head / body / hand within
            // NearRadius of its chest = alert; another player's hand on its head = petted. Both under the Warclaw
            // holder: gone with it when dismissed. (The bones are in inches: the pet zone is a metre-scaled follower.)
            VRC.SDK3.Dynamics.Contact.Components.VRCContactReceiver Touch(Transform on, string n, float radius, Vector3 at, string param, params string[] tags)
            {
                var rc = Child(on, n).gameObject.AddComponent<VRC.SDK3.Dynamics.Contact.Components.VRCContactReceiver>();
                rc.shapeType = VRC.Dynamics.ContactBase.ShapeType.Sphere; rc.radius = radius; rc.position = at;
                rc.collisionTags = new List<string>(tags); rc.allowSelf = false; rc.allowOthers = true; rc.localOnly = false;
                rc.receiverType = VRC.Dynamics.ContactReceiver.ReceiverType.Proximity; rc.parameter = param;
                return rc;
            }
            Touch(holder, "Near", NearRadius, new Vector3(0, 1, 0), PNear, "Head", "Torso", "Hand");
            Transform headBone = mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == "bone:Head") ?? neck;
            if (headBone != null)
            {
                // on the head bone itself (the bones are in inches: the zone is scaled back to metres), no constraint
                Transform petT = Child(headBone, "Pet Zone");
                var ls = headBone.lossyScale; petT.localScale = new Vector3(1 / ls.x, 1 / ls.y, 1 / ls.z);
                Touch(petT, "Pet", PetRadius, Vector3.zero, PPet, "Hand", "Finger");
            }
            // the look receivers (see LookOff): on the Rig (level; the Warclaw holder tilts with the ground) at the
            // head's height and reach; the neck bones' up / right axes in their own frames, for the look poses
            var lookBones = new List<(string path, Vector3 up, Vector3 right)>();
            Transform lookHead = mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == LookBones[LookBones.Length - 1]) ?? headBone;
            if (lookHead != null)
            {
                Transform look = Child(rig, "Look");
                Vector3 headAt = rig.InverseTransformPoint(lookHead.position); headAt.x = 0; look.localPosition = headAt;
                foreach (var (n, dir, prm) in new[] { ("Look L", Vector3.left, PLookL), ("Look R", Vector3.right, PLookR), ("Look U", Vector3.up, PLookU), ("Look D", Vector3.down, PLookD) })
                    Touch(look, n, LookRange, dir * LookOff, prm, "Head");
                foreach (var n in LookBones)
                {
                    var b = mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == n); if (b == null) continue;
                    var inv = Quaternion.Inverse(b.rotation);
                    lookBones.Add((AnimationUtility.CalculateTransformPath(b, mount.transform), inv * rig.up, inv * rig.right));
                }
                if (lookBones.Count == 0) notes.Add("no neck bones: no look-at");
            }
            else notes.Add("no head bone: no look-at");
            // Chain Pull's chain (user, 2026-11-08): a skinned strip from GW2's ChainAttach point to "Chain End" (home
            // at the attach; flung onto the aim: the Chain Pull clips animate its weights). "Chain" (at the attach,
            // scaled back to metres) aims at the end; "Chain Reach" (its child, position-constrained to the end) is
            // the strip's far bone, so in Chain space the strip spans exactly the distance and the shader tiles links.
            Transform chainAttach = mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == "actionpoint:ChainAttach");
            string chainPath = null;
            if (chainAttach != null)
            {
                Transform chainT = Child(chainAttach, "Chain");
                var cls = chainAttach.lossyScale; chainT.localScale = new Vector3(1 / cls.x, 1 / cls.y, 1 / cls.z);
                Transform chainEnd = Child(aimG, "Chain End");
                var cec = chainEnd.gameObject.AddComponent<VRCParentConstraint>();
                cec.Sources.Add(new VRCConstraintSource { SourceTransform = chainAttach, Weight = 1 });      // home (the bone, not Chain: no cycle)
                cec.Sources.Add(new VRCConstraintSource { SourceTransform = attackTarget, Weight = 0 });     // flung
                cec.IsActive = true; cec.Locked = true;
                var ca = chainT.gameObject.AddComponent<VRCAimConstraint>();
                ca.Sources.Add(new VRCConstraintSource { SourceTransform = chainEnd, Weight = 1 });
                ca.AimAxis = Vector3.forward; ca.UpAxis = Vector3.up; ca.WorldUp = VRCConstraintBase.WorldUpType.SceneUp;
                ca.IsActive = true; ca.Locked = true;
                Transform reach = Child(chainT, "Chain Reach");
                var rpc = reach.gameObject.AddComponent<VRCPositionConstraint>();
                rpc.Sources.Add(new VRCConstraintSource { SourceTransform = chainEnd, Weight = 1 }); rpc.IsActive = true; rpc.Locked = true;
                var smr = chainT.gameObject.AddComponent<SkinnedMeshRenderer>();
                smr.sharedMesh = ChainMesh(); smr.bones = new[] { chainT, reach }; smr.rootBone = chainT;
                smr.localBounds = new Bounds(new Vector3(0, 0, AimRange / 2), new Vector3(2, 2, AimRange + 2)); smr.updateWhenOffscreen = false;
                smr.sharedMaterial = ChainMaterial(notes); smr.enabled = false;
                smr.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off; smr.receiveShadows = false;
                chainPath = AnimationUtility.CalculateTransformPath(chainT, root);
            }
            else notes.Add("no actionpoint:ChainAttach: no chain");
            // its voice: two AudioSources (throat / foley), played by VRCAnimatorPlayAudio on the clips' states
            foreach (var n in new[] { "Voice", "Foley" })
            {
                var au = Child(holder, n).gameObject.AddComponent<AudioSource>();
                au.playOnAwake = false; au.loop = false; au.spatialBlend = 1; au.dopplerLevel = 0;
                au.minDistance = 2; au.maxDistance = 30; au.rolloffMode = AudioRolloffMode.Logarithmic; au.volume = 0.8f;
            }
            var voiceClips = new Dictionary<string, AudioClip[]>();
            foreach (var (sound, files) in Voice)
            {
                var cl = files.Select(f => AssetDatabase.LoadAssetAtPath<AudioClip>(SoundDir + "/" + f + ".mp3")).Where(c => c != null).ToArray();
                if (cl.Length == 0) notes.Add("no sound files for " + sound); else voiceClips[sound] = cl;
            }
            // Mat_709206's 20 "Glo" systems are GW2 Distort heat shimmer (docs/research/gw2-mount-shaders.md section 7).
            // In VRChat (user video, 2026-11-08) our GrabPass port shows as red-orange ghost images of the rider and
            // the mount, and as squares on the ground; GW2's shimmer is barely visible. Off until the shader is right.
            // (removed outright, 2026-11-08: switched off they came back -- the clips key the emitters' activity -- as orange
            // blocks across the ground and the body)
            foreach (var pr in mount.GetComponentsInChildren<ParticleSystemRenderer>(true))
                if (pr.sharedMaterial != null && pr.sharedMaterial.name.StartsWith("Mat_709206")) Undo.DestroyObjectImmediate(pr.gameObject);
            // Unity constraints -> VRChat constraints (2026-11-08: the SDK counts Unity's as ONE serial chain -- the FX
            // importer's 85 per-emitter PositionConstraints on this prefab were the whole "constraint depth 93")
            ConvertUnityConstraints(mount, avatar, notes);
            // particle budgets (2026-11-09, the SDK counted 130k max particles over 65 systems): each system's maxParticles
            // is what its own emission can ever have alive (rate x lifetime + bursts, x1.5), never more than it was
            int capped = 0;
            foreach (var ps in mount.GetComponentsInChildren<ParticleSystem>(true))
            {
                var mainM = ps.main; var em = ps.emission;
                float life = mainM.startLifetime.constantMax;
                float rate = em.enabled ? em.rateOverTime.constantMax + em.rateOverDistance.constantMax * 8 : 0;
                float bursts = 0; for (int i = 0; em.enabled && i < em.burstCount; i++) { var b = em.GetBurst(i); bursts += b.maxCount * Mathf.Max(1, b.cycleCount <= 0 ? 4 : b.cycleCount); }
                int need = Mathf.Clamp(Mathf.CeilToInt((rate * Mathf.Max(life, 0.1f) + bursts) * 1.5f), 8, mainM.maxParticles);
                if (need < mainM.maxParticles) { mainM.maxParticles = need; capped++; }
            }
            if (capped > 0) notes.Add(capped + " particle systems' max particles trimmed to their emission");

            // The rider on the mount's back (desktop, and the editor preview): the avatar's armature follows "Rider
            // Anchor" (under the top object, at the player), which sits at the armature's own rest pose (no effect)
            // or, while riding, on GW2's MountA point -- so she moves with every lunge, pull and dash of the warclaw,
            // as the rider's root does in GW2. (This closes a constraint cycle with the VR hips follow -- rig -> hips
            // -> armature -> saddle -> rig -- which VRChat solves a frame late; measured 2026-11-08, it is NOT what
            // drives the SDK's constraint depth, so it stays.)
            bool attach = Attach(avatar, root, mount, mclips, notes);
            // the air clips' baked jump arc (the SADDLE's rise over the idle's: the rider sits there), for the "|ride"
            // copies to take out. Height curves go on Nian, never on Roll / Tilt: their aim constraints measure from
            // their own position, so moving Roll 0.74 m down tilted the body 59 deg toward the paw target (2026-11-08).
            var airComp = new Dictionary<string, AnimationCurve>();
            {
                Transform cog = mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == "bone:Saddle")
                             ?? mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == "bone:COG");
                bool wasOn = holder.gameObject.activeSelf; holder.gameObject.SetActive(true);
                if (cog != null && mclips.TryGetValue("ummidle", out var idleC))
                {
                    idleC.SampleAnimation(mount, 0);
                    float baseY = cog.position.y, scale = rollT.lossyScale.y > 0 ? rollT.lossyScale.y : 1;
                    foreach (var n in AirClips)
                    {
                        if (!mclips.TryGetValue(n, out var c)) continue;
                        var cv = new AnimationCurve();
                        for (float t = 0; t < c.length + 1f / 60; t += 1f / 30)
                        {
                            float at = Mathf.Min(t, c.length);
                            c.SampleAnimation(mount, at);
                            cv.AddKey(at, -(cog.position.y - baseY) / scale);
                        }
                        airComp[n] = cv;
                    }
                    idleC.SampleAnimation(mount, 0);
                }
                else notes.Add("no bone:Saddle / ummidle: the riding jump keeps GW2's baked arc");
                holder.gameObject.SetActive(wasOn);
            }
            holder.gameObject.SetActive(false);
            string mountPath = "Rig/Warclaw/Tilt/Roll/Nian";
            string[] renderers = mount.GetComponentsInChildren<Renderer>(true).Where(r => !(r is ParticleSystemRenderer) && r.name != "Chain")   // the chain's clips show it
                .Select(r => mountPath + "/" + AnimationUtility.CalculateTransformPath(r.transform, mount.transform)).ToArray();

            Directory.CreateDirectory(OutDir);
            AssetDatabase.Refresh();
            string[] bodies = mount.GetComponentsInChildren<SkinnedMeshRenderer>(true)
                .Select(r => mountPath + "/" + AnimationUtility.CalculateTransformPath(r.transform, mount.transform)).ToArray();
            PrepareDissolve(mount, notes);
            // the emitter / trail objects (for the Mount FX toggle): the particle systems' and trails' own GameObjects
            string[] fxObjects = mount.GetComponentsInChildren<ParticleSystem>(true).Select(p => p.gameObject).Concat(mount.GetComponentsInChildren<TrailRenderer>(true).Select(t => t.gameObject))
                .Where(g => g != mount).Distinct().Select(g => mountPath + "/" + AnimationUtility.CalculateTransformPath(g.transform, mount.transform)).ToArray();
            AnimatorController fx = BuildFx(mclips, mountPath, renderers, bodies, attach, voiceClips, airComp, chainPath, fxObjects, lookBones.ToArray(), notes);
            AnimatorController rider = BuildRider(rclips, notes);
            VRCExpressionParameters prms = BuildParams();
            VRCExpressionsMenu menu = BuildMenu();

            foreach (var mb in root.GetComponents<MonoBehaviour>())
                if (mb != null && mb.GetType().Name == "VRCFury") Object.DestroyImmediate(mb);
            var fury = FuryComponents.CreateFullController(root.gameObject);
            fury.AddController(fx);
            fury.AddController(rider, VRCAvatarDescriptor.AnimLayerType.Action);
            fury.AddParams(prms);
            fury.AddMenu(menu, "GW2 Mount");
            fury.AddGlobalParam("GW2Mount/*");

            AssetDatabase.SaveAssets();
            EditorUtility.SetDirty(avatar.gameObject);
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(avatar.gameObject.scene);
            return "GW2 Warclaw on " + avatar.name + ": seat " + SeatDesktop + " m (desktop) / " + SeatVR + " m (VR), 14 synced bits, menu \"GW2 Mount\"" +
                   (notes.Count > 0 ? "; " + string.Join("; ", notes) : "");
        }

        // ---------------------------------------------------------------- clips

        /// The rider's gait clips loop (the race's clips import as once-through).
        static void LoopRiderGaits()
        {
            var mi = AssetImporter.GetAtPath(RiderFbx) as ModelImporter;
            if (mi == null) return;
            var clips = mi.clipAnimations; if (clips == null || clips.Length == 0) clips = mi.defaultClipAnimations;
            var gaits = new HashSet<string>(Gaits.Select(g => g.rider)
                .Concat(Leans.SelectMany(l => new[] { l.riderL, l.riderR }).Where(n => n != null))
                .Concat(TurnL.Concat(TurnR).Select(t => t.rider)).Append(WalkBack.rider));
            bool changed = false;
            foreach (var c in clips)
            {
                bool loop = gaits.Contains(c.name.Substring(c.name.LastIndexOf('|') + 1));
                if (c.loopTime != loop) { c.loopTime = loop; changed = true; }
                if (!c.lockRootHeightY || !c.lockRootRotation) { c.lockRootHeightY = c.lockRootRotation = true; c.keepOriginalPositionY = true; c.keepOriginalOrientation = true; changed = true; }
            }
            if (changed || mi.clipAnimations.Length == 0) { mi.clipAnimations = clips; mi.SaveAndReimport(); }
        }

        static Dictionary<string, AnimationClip> Clips(string fbx) =>
            AssetDatabase.LoadAllAssetsAtPath(fbx).OfType<AnimationClip>().Where(c => !c.name.StartsWith("__preview__"))
                .GroupBy(c => c.name.Substring(c.name.LastIndexOf('|') + 1).Trim()).ToDictionary(g => g.Key, g => g.First());

        static AnimationClip Get(Dictionary<string, AnimationClip> clips, string name, List<string> notes)
        {
            if (clips.TryGetValue(name.Trim(), out var c)) return c;
            notes.Add("missing clip " + name.Trim());
            return null;
        }

        /// The mount's clip with every path under @p prefix (the FX layer animates from the VRCFury object);
        /// its loop setting kept. Saved into @p asset.
        // GW2's clips carry a translation key on EVERY bone EVERY frame (jitter below a millimetre: 95 % of all keys,
        // 2026-11-09 -- ummidlelong had 277k position keys to 13k rotation keys; the importer's reduction leaves them);
        // a curve whose whole range is under the tolerance becomes two keys. Units are the bones' (inches).
        const float FlatPos = 0.03f, FlatScale = 0.002f;
        static AnimationCurve Flatten(AnimationCurve cv, float tol)
        {
            if (cv.length <= 2) return cv;
            float lo = float.MaxValue, hi = float.MinValue;
            foreach (var k in cv.keys) { lo = Mathf.Min(lo, k.value); hi = Mathf.Max(hi, k.value); }
            if (hi - lo > tol) return cv;
            float v = (lo + hi) / 2, end = cv.keys[cv.length - 1].time;
            return new AnimationCurve(new Keyframe(0, v, 0, 0), new Keyframe(end, v, 0, 0));
        }
        static AnimationClip Rebase(AnimationClip src, string prefix, string asset)
        {
            var c = new AnimationClip { name = src.name.Substring(src.name.LastIndexOf('|') + 1).Trim(), frameRate = src.frameRate };
            foreach (var b in AnimationUtility.GetCurveBindings(src))
            {
                var nb = b; nb.path = string.IsNullOrEmpty(b.path) ? prefix : prefix + "/" + b.path;
                var cv = AnimationUtility.GetEditorCurve(src, b);
                if (b.propertyName.StartsWith("m_LocalPosition")) cv = Flatten(cv, FlatPos);
                else if (b.propertyName.StartsWith("m_LocalScale")) cv = Flatten(cv, FlatScale);
                AnimationUtility.SetEditorCurve(c, nb, cv);
            }
            var set = AnimationUtility.GetAnimationClipSettings(src);
            AnimationUtility.SetAnimationClipSettings(c, set);
            AssetDatabase.AddObjectToAsset(c, asset);
            return c;
        }

        // ------------------------------------------------------------------- FX

        static AnimatorController BuildFx(Dictionary<string, AnimationClip> mclips, string mountPath, string[] renderers, string[] bodies, bool attach,
                                          Dictionary<string, AudioClip[]> voiceClips, Dictionary<string, AnimationCurve> airComp, string chainPath, string[] fxObjects,
                                          (string path, Vector3 up, Vector3 right)[] lookBones, List<string> notes)
        {
            string path = OutDir + "/GW2 Warclaw FX.controller";
            var ac = Fresh(path);
            foreach (var p in new[] { PRide, PStealth, "IsLocal" }) ac.AddParameter(p, AnimatorControllerParameterType.Bool);
            foreach (var p in new[] { PAbility, "VRMode" }) ac.AddParameter(p, AnimatorControllerParameterType.Int);
            foreach (var p in Locomotion) ac.AddParameter(p, AnimatorControllerParameterType.Float);
            ac.AddParameter("VelocityY", AnimatorControllerParameterType.Float);
            ac.AddParameter("Grounded", AnimatorControllerParameterType.Bool);
            ac.AddParameter(PAir, AnimatorControllerParameterType.Bool);
            ac.AddParameter(GroundParam + "_Hit", AnimatorControllerParameterType.Bool);
            ac.AddParameter(GroundParam + "_Distance", AnimatorControllerParameterType.Float);
            ac.AddParameter(SeatParam + "_Hit", AnimatorControllerParameterType.Bool);
            ac.AddParameter(SeatParam + "_Distance", AnimatorControllerParameterType.Float);
            ac.AddParameter(PSaddle, AnimatorControllerParameterType.Bool);
            ac.AddParameter(PDriveX, AnimatorControllerParameterType.Float);
            ac.AddParameter(PDriveY, AnimatorControllerParameterType.Float);
            ac.AddParameter("InStation", AnimatorControllerParameterType.Bool);
            ac.AddParameter(PFollow, AnimatorControllerParameterType.Bool);
            ac.AddParameter(AimParam + "_Hit", AnimatorControllerParameterType.Bool);
            ac.AddParameter("GestureRight", AnimatorControllerParameterType.Int);
            ac.AddParameter("GestureLeft", AnimatorControllerParameterType.Int);
            ac.AddParameter(PStay, AnimatorControllerParameterType.Bool);
            ac.AddParameter(PPet, AnimatorControllerParameterType.Float);
            ac.AddParameter(PNear, AnimatorControllerParameterType.Float);
            foreach (var p in new[] { PLookL, PLookR, PLookU, PLookD, PLookX, PLookY }) ac.AddParameter(p, AnimatorControllerParameterType.Float);
            ac.AddParameter(new AnimatorControllerParameter { name = POne, type = AnimatorControllerParameterType.Float, defaultFloat = 1 });
            ac.AddParameter(PFidget, AnimatorControllerParameterType.Int);
            ac.AddParameter(PReturning, AnimatorControllerParameterType.Bool);
            ac.AddParameter(PGuard, AnimatorControllerParameterType.Bool);
            ac.AddParameter(PCommand, AnimatorControllerParameterType.Int);
            ac.AddParameter(PFollowSide, AnimatorControllerParameterType.Float);
            ac.AddParameter(PFloor, AnimatorControllerParameterType.Bool);
            ac.AddParameter(PFx, AnimatorControllerParameterType.Bool);
            ac.AddParameter(PRunRay + "_Hit", AnimatorControllerParameterType.Bool);
            ac.AddParameter(new AnimatorControllerParameter { name = PDist, type = AnimatorControllerParameterType.Float, defaultFloat = RunRayMax });
            ac.AddParameter(new AnimatorControllerParameter { name = PRunSpeed, type = AnimatorControllerParameterType.Float, defaultFloat = 1 });

            var cache = new Dictionary<string, AnimationClip>();
            // "name|variant": "|once" = a non-looping copy, "|ride" = a copy with the jump arc taken out; any other variant
            // (|pet, |swipe: a state's own cues or speed) shares the base clip -- every copy is a 15-100 MB clip (2026-11-09:
            // the duplicates were a third of a 1.2 GB controller)
            AnimationClip M(string key)
            {
                if (cache.TryGetValue(key, out var c)) return c;
                int bar = key.IndexOf('|');
                string n = bar < 0 ? key : key.Substring(0, bar), variant = bar < 0 ? null : key.Substring(bar + 1);
                if (variant != null && variant != "once" && variant != "ride") return cache[key] = M(n);
                var src = Get(mclips, n, notes);
                if (!src) return cache[key] = null;
                var r = Rebase(src, mountPath, path);
                if (variant != null)
                {
                    r.name += " " + variant;
                    if (variant == "once") { var set = AnimationUtility.GetAnimationClipSettings(r); set.loopTime = false; AnimationUtility.SetAnimationClipSettings(r, set); }
                    if (variant == "ride" && airComp.TryGetValue(n, out var comp))
                        AnimationUtility.SetEditorCurve(r, EditorCurveBinding.FloatCurve("Rig/Warclaw/Tilt/Roll/Nian", typeof(Transform), "m_LocalPosition.y"), comp);
                }
                // every mount clip keeps the warclaw shown (WD off: the hidden Off state would hold otherwise)
                AnimationUtility.SetEditorCurve(r, EditorCurveBinding.FloatCurve("Rig/Warclaw", typeof(GameObject), "m_IsActive"), AnimationCurve.Constant(0, r.length, 1));
                if (chainPath != null)
                {
                    // the chain: shown and flung (home -> target) over the throw, taut through the tug, reeled in
                    // (target -> home) and hidden in the pull's last third; off and home in every other clip
                    AnimationCurve shown, flung;
                    float L = r.length;
                    if (n == "umrthrow") { shown = Step(ChainOut, 1, L); flung = Slide(ChainOut, ChainOut + ChainFling, L, 0, 1); }
                    else if (n == "umatug") { shown = AnimationCurve.Constant(0, L, 1); flung = AnimationCurve.Constant(0, L, 1); }
                    else if (n == "umapull") { float back = L * 0.6f; shown = Step(back + ChainFling, 0, L, 1); flung = Slide(back, back + ChainFling, L, 1, 0); }
                    else { shown = AnimationCurve.Constant(0, L, 0); flung = AnimationCurve.Constant(0, L, 0); }
                    AnimationUtility.SetEditorCurve(r, EditorCurveBinding.FloatCurve(chainPath, typeof(SkinnedMeshRenderer), "m_Enabled"), shown);
                    AnimationUtility.SetEditorCurve(r, EditorCurveBinding.FloatCurve("Aim/Chain End", typeof(VRCParentConstraint), "Sources.source0.Weight"), Inverse(flung, L));
                    AnimationUtility.SetEditorCurve(r, EditorCurveBinding.FloatCurve("Aim/Chain End", typeof(VRCParentConstraint), "Sources.source1.Weight"), flung);
                }
                return cache[key] = r;
            }
            // the voice: the state's cues (by its clip key) as VRCAnimatorPlayAudio on Warclaw/Voice or /Foley
            void Voiced(AnimatorState st, string key)
            {
                foreach (var q in Cues.Where(q => q.clip == key))
                {
                    if (!voiceClips.TryGetValue(q.sound, out var cl)) continue;
                    var pa = st.AddStateMachineBehaviour<VRCAnimatorPlayAudio>();
                    pa.SourcePath = "Rig/Warclaw/" + (FoleySounds.Contains(q.sound) ? "Foley" : "Voice");
                    pa.Clips = cl; pa.PlaybackOrder = VRCAnimatorPlayAudio.Order.Random;
                    pa.ClipsApplySettings = (VRC.SDKBase.VRC_AnimatorPlayAudio.ApplySettings)0;
                    pa.Volume = new Vector2(0.8f, 0.8f); pa.VolumeApplySettings = (VRC.SDKBase.VRC_AnimatorPlayAudio.ApplySettings)0;
                    pa.Pitch = new Vector2(0.95f, 1.05f); pa.PitchApplySettings = (VRC.SDKBase.VRC_AnimatorPlayAudio.ApplySettings)0;
                    pa.Loop = false; pa.LoopApplySettings = (VRC.SDKBase.VRC_AnimatorPlayAudio.ApplySettings)0;
                    pa.PlayOnEnter = true; pa.StopOnEnter = true; pa.PlayOnExit = false; pa.StopOnExit = false;
                    pa.DelayInSeconds = q.at;
                }
            }
            AnimationClip hide = Const(path, "Mount Hidden", ("Rig/Warclaw", typeof(GameObject), "m_IsActive", 0f));

            // Layer 1: the warclaw (everyone)
            var sm = ac.layers[0].stateMachine;
            var layers = ac.layers; layers[0].name = "GW2 Warclaw"; ac.layers = layers;
            BuildRideMachine(ac, sm, n => M(n), hide, true, Voiced);
            AddTurnSmoothing(ac, path);

            // summon: up out of the ground and undissolving; dismiss: GW2's dive, dissolving
            if (cache.TryGetValue(MountClip.mount, out var mc) && mc)
            {
                AnimationUtility.SetEditorCurve(mc, EditorCurveBinding.FloatCurve("Rig/Warclaw/Tilt/Roll/Nian", typeof(Transform), "m_LocalPosition.y"),
                    new AnimationCurve(new Keyframe(0, -SummonDepth, 0, SummonDepth * 2 / SummonRise), new Keyframe(SummonRise, 0, 0, 0), new Keyframe(mc.length, 0)));
                foreach (var r in bodies)
                    AnimationUtility.SetEditorCurve(mc, EditorCurveBinding.FloatCurve(r, typeof(SkinnedMeshRenderer), "material._DissolveAmount"),
                        new AnimationCurve(new Keyframe(0, 1), new Keyframe(SummonFade, 0), new Keyframe(mc.length, 0)));
            }
            if (cache.TryGetValue(DismountClip.mount, out var dm) && dm)
            {
                AnimationUtility.SetEditorCurve(dm, EditorCurveBinding.FloatCurve("Rig/Warclaw/Tilt/Roll/Nian", typeof(Transform), "m_LocalPosition.y"), AnimationCurve.Constant(0, dm.length, 0));
                foreach (var r in bodies)
                    AnimationUtility.SetEditorCurve(dm, EditorCurveBinding.FloatCurve(r, typeof(SkinnedMeshRenderer), "material._DissolveAmount"),
                        new AnimationCurve(new Keyframe(0, 0), new Keyframe(DismissFadeAt, 0), new Keyframe(DismissFadeEnd, 1), new Keyframe(dm.length, 1)));
            }

            // Layer 1b: the warclaw's lean into turns (everyone), GW2's way: additive lean poses over its
            // "zeroadd" reference, by gait speed and turn rate
            AddLayer(ac, "GW2 Warclaw Lean", out var lnSm);
            { var ls = ac.layers; ls[ls.Length - 1].blendingMode = AnimatorLayerBlendingMode.Additive; ac.layers = ls; }
            var zeroSrc = Get(mclips, "zeroadd", notes);
            if (zeroSrc)
            {
                var zero = Rebase(zeroSrc, mountPath, path);
                var lean = Tree(ac, "Lean", BlendTreeType.Simple1D, "VelocityMagnitude");
                lean.AddChild(zero, 0);
                for (int i = 0; i < Leans.Length; i++)
                {
                    float v = Gaits[i + 1].speed;
                    var g = Tree(ac, "Lean " + Gaits[i + 1].mount, BlendTreeType.Simple1D, PTurn);
                    foreach (var (n, sgn) in new[] { (Leans[i].mountL, -1f), (Leans[i].mountR, 1f) })
                    {
                        var src = Get(mclips, n, notes); if (!src) continue;
                        var lc = Rebase(src, mountPath, path);
                        AnimationUtility.SetAdditiveReferencePose(lc, zero, 0);
                        g.AddChild(lc, sgn * LeanFull);
                        if (sgn < 0) g.AddChild(zero, 0);   // 1D thresholds ascending: left, straight, right
                    }
                    lean.AddChild(g, v);
                }
                AnimationUtility.SetAdditiveReferencePose(zero, zero, 0);
                // only while ridden: the lean follows the RIDER's turn rate and speed, so following or lying down it
                // banked whenever she turned or strafed (user, 2026-11-08: "as if it's trying to bank")
                var lnOff = State(lnSm, "Off", null, new Vector3(300, 0));   // empty: an additive layer adds nothing (the zero clip cost 2,900 curves a frame)
                var lnOn = State(lnSm, "Lean", lean, new Vector3(550, 0));
                lnSm.defaultState = lnOff;
                { var x = T(lnOff, lnOn); x.duration = 0.3f; x.AddCondition(C.If, 0, PRide); }
                { var x = T(lnOn, lnOff); x.duration = 0.3f; x.AddCondition(C.IfNot, 0, PRide); }

                // Layer 1c: the look-at (see LookOff). "Look Maths": LookX = L - R, LookY = U - D (the Direct tree sums
                // its children by their weights; the One child keeps the sum from ever being nothing); "Look" (additive):
                // the neck poses by them -- yaw by LookX (right at -, left at +), pitch by LookY, each a 1D tree
                if (lookBones.Length > 0)
                {
                    AddLayer(ac, "GW2 Warclaw Look Maths", out var lmSm);
                    AnimationClip LookAt(string n, float x, float y) => Const(path, n, ("", typeof(Animator), PLookX, x), ("", typeof(Animator), PLookY, y));
                    var maths = Tree(ac, "Look Maths", BlendTreeType.Direct, PLookX);
                    maths.AddChild(LookAt("Look Zero", 0, 0)); maths.AddChild(LookAt("Look X+", 1, 0)); maths.AddChild(LookAt("Look X-", -1, 0));
                    maths.AddChild(LookAt("Look Y+", 0, 1)); maths.AddChild(LookAt("Look Y-", 0, -1));
                    { var ch = maths.children; ch[0].directBlendParameter = POne; ch[1].directBlendParameter = PLookL; ch[2].directBlendParameter = PLookR; ch[3].directBlendParameter = PLookU; ch[4].directBlendParameter = PLookD; maths.children = ch; }
                    var lmSt = State(lmSm, "Maths", maths, new Vector3(300, 0)); lmSt.writeDefaultValues = true; lmSm.defaultState = lmSt;

                    AddLayer(ac, "GW2 Warclaw Look", out var lkSm);
                    { var ls = ac.layers; ls[ls.Length - 1].blendingMode = AnimatorLayerBlendingMode.Additive; ac.layers = ls; }
                    // a pose: zeroadd's rotation of each neck bone, turned its share of the yaw about its own up and of
                    // the pitch about its own right (Unity: + about up = to the right, + about right = nose down)
                    AnimationClip Pose(float yaw, float pitchDeg)
                    {
                        var c = new AnimationClip { name = "Look " + yaw + " " + pitchDeg };
                        foreach (var (bp, up, right) in lookBones)
                        {
                            string bpath = mountPath + "/" + bp;
                            var q = ClipRot(zero, bpath, out bool ok); if (!ok) { notes.Add("no zeroadd rotation on " + bp); continue; }
                            var r = q * Quaternion.AngleAxis(yaw / lookBones.Length, up) * Quaternion.AngleAxis(-pitchDeg / lookBones.Length, right);
                            foreach (var (comp, v) in new[] { ("x", r.x), ("y", r.y), ("z", r.z), ("w", r.w) })
                                AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(bpath, typeof(Transform), "m_LocalRotation." + comp), AnimationCurve.Constant(0, 1f / 60, v));
                        }
                        AssetDatabase.AddObjectToAsset(c, path);
                        AnimationUtility.SetAdditiveReferencePose(c, zero, 0);
                        return c;
                    }
                    float sx = 2 * LookOff / LookRange, sy = sx * Mathf.Sin(LookPitch * Mathf.Deg2Rad);   // LookX / LookY at full yaw / pitch
                    var look = Tree(ac, "Look", BlendTreeType.Simple1D, PLookX);
                    foreach (var (yaw, x) in new[] { (LookYaw, -sx), (45f, -sx * Mathf.Sin(45 * Mathf.Deg2Rad)), (0f, 0f), (-45f, sx * Mathf.Sin(45 * Mathf.Deg2Rad)), (-LookYaw, sx) })
                    {
                        var col = Tree(ac, "Look " + yaw, BlendTreeType.Simple1D, PLookY);
                        col.AddChild(Pose(yaw, -LookPitch), -sy); col.AddChild(Pose(yaw, 0), 0); col.AddChild(Pose(yaw, LookPitch), sy);
                        look.AddChild(col, x);
                    }
                    var lkOff = State(lkSm, "Off", null, new Vector3(300, 0));
                    var lkOn = State(lkSm, "Look", look, new Vector3(550, 0));
                    lkSm.defaultState = lkOff;
                    { var x = T(lkOff, lkOn); x.duration = 0.3f; x.AddCondition(C.If, 0, PRide); }
                    { var x = T(lkOff, lkOn); x.duration = 0.3f; x.AddCondition(C.If, 0, PFollow); }
                    { var x = T(lkOn, lkOff); x.duration = 0.3f; x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.IfNot, 0, PFollow); }
                }
            }

            // Layer 2: the seat floor (wearer only)
            AddLayer(ac, "GW2 Warclaw Seat", out var seatSm);
            AnimationClip seatOff = Const(path, "Seat Off", ("Seat", typeof(BoxCollider), "m_Enabled", 0f), ("Seat", typeof(BoxCollider), "m_IsTrigger", 1f),
                                          ("Seat", typeof(Transform), "m_LocalPosition.y", 0f),
                                          ("Seat", typeof(Transform), "localEulerAnglesRaw.x", 0f), ("Seat", typeof(Transform), "localEulerAnglesRaw.z", 0f));
            AnimationClip SeatTilt(string n, float y, float rx, float rz) => Const(path, n, ("Seat", typeof(BoxCollider), "m_Enabled", 1f), ("Seat", typeof(BoxCollider), "m_IsTrigger", 0f),
                                                            ("Seat", typeof(Transform), "m_LocalPosition.y", y),
                                                            ("Seat", typeof(Transform), "localEulerAnglesRaw.x", rx), ("Seat", typeof(Transform), "localEulerAnglesRaw.z", rz));
            AnimationClip SeatY(string n, float y) => SeatTilt(n, y, 0, 0);
            AnimationClip level = SeatY("Seat Level", -SeatHover);
            // above the seat (a jump, a ledge): no floor, they fall freely (a floor kept under the feet there would
            // hold them up mid-jump); it comes back as they reach the seat height
            AnimationClip free = Const(path, "Seat Free", ("Seat", typeof(BoxCollider), "m_Enabled", 0f), ("Seat", typeof(BoxCollider), "m_IsTrigger", 1f),
                                       ("Seat", typeof(Transform), "m_LocalPosition.y", 0f),
                                       ("Seat", typeof(Transform), "localEulerAnglesRaw.x", 0f), ("Seat", typeof(Transform), "localEulerAnglesRaw.z", 0f));
            // the ramp: the floor tilted `deg` up toward the way the player walks (VelocityX / Z, local; still = flat).
            // +X rotation tips +Z down, +Z rotation tips +X up.
            Motion Ramp(string n, float deg)
            {
                if (deg == 0) return level;
                var t = Tree(ac, n, BlendTreeType.SimpleDirectional2D, "VelocityX", "VelocityZ");
                t.AddChild(level, Vector2.zero);
                t.AddChild(SeatTilt(n + " F", -SeatHover, -deg, 0), new Vector2(0, RampSpeed));
                t.AddChild(SeatTilt(n + " B", -SeatHover, deg, 0), new Vector2(0, -RampSpeed));
                t.AddChild(SeatTilt(n + " R", -SeatHover, 0, deg), new Vector2(RampSpeed, 0));
                t.AddChild(SeatTilt(n + " L", -SeatHover, 0, -deg), new Vector2(-RampSpeed, 0));
                return t;
            }
            Motion RampAt(string n, float h)
            {
                float target = RayUp + h;
                var t = Tree(ac, n, BlendTreeType.Simple1D, SeatParam + "_Distance");
                var up = Ramp(n + " Up", RampUp);
                t.AddChild(up, 0); t.AddChild(up, target - RampNear);
                t.AddChild(Ramp(n + " Ease", RampUp * RampEase / RampNear), target - RampEase);
                t.AddChild(level, target);
                var down = Ramp(n + " Down", -RampDown);
                t.AddChild(down, target + 0.1f); t.AddChild(down, target + RampOff);
                t.AddChild(free, target + RampOff + 0.03f);
                return t;
            }
            // the seat ray starts RayUp above the feet: at the seat when its distance is RayUp + the seat's height
            Motion SeatAt(string n, float h)
            {
                float target = RayUp + h;
                var t = Tree(ac, n, BlendTreeType.Simple1D, SeatParam + "_Distance");
                // up to the seat: always SeatHover under the feet. VRChat never pushes a player up with an avatar floor
                // (a floor above the feet did nothing: the user climbed by jumping, 2026-11-08), but one riding along
                // under the feet catches every jump at its top -- so the rider hops up onto the warclaw, a jump-height
                // at a time, and stays there without any correction (no bob). Above the seat: off, they fall back to it.
                t.AddChild(level, 0); t.AddChild(level, target + SeatBand); t.AddChild(free, target + SeatBand + 0.03f);
                return t;
            }
            var sOff = State(seatSm, "Off", seatOff, new Vector3(300, 0));
            var sDesk = State(seatSm, "Seat Desktop", SeatAt("Seat Desktop", SeatDesktop), new Vector3(550, -60));
            var sVr = State(seatSm, "Seat VR", RampAt("Seat VR", SeatVR), new Vector3(550, 60));
            seatSm.defaultState = sOff;
            foreach (var (to, vr) in new[] { (sDesk, 0), (sVr, 1) })
            {
                var t = T(sOff, to); t.AddCondition(C.If, 0, "IsLocal"); t.AddCondition(C.If, 0, PRide); t.AddCondition(C.Equals, vr, "VRMode");
                if (vr == 1) t.AddCondition(C.If, 0, PFloor);
                T(to, sOff).AddCondition(C.IfNot, 0, PRide);
            }
            { var x = T(sDesk, sVr); x.AddCondition(C.Equals, 1, "VRMode"); x.AddCondition(C.If, 0, PFloor); }
            { var x = T(sDesk, sOff); x.AddCondition(C.Equals, 1, "VRMode"); x.AddCondition(C.IfNot, 0, PFloor); }
            T(sVr, sDesk).AddCondition(C.Equals, 0, "VRMode");
            T(sVr, sOff).AddCondition(C.IfNot, 0, PFloor);   // VR Floor off: nothing under the feet (playspace up onto the saddle)
            // the seat ray finding nothing (over a drop, higher than RayLength): no floor at all -- never a floor over
            // nothing, whatever the distance reads (2026-11-09)
            var sMiss = State(seatSm, "Seat Miss", free, new Vector3(800, 0));
            foreach (var s in new[] { sDesk, sVr }) { var x = T(s, sMiss); x.duration = 0; x.AddCondition(C.IfNot, 0, SeatParam + "_Hit"); }
            { var x = T(sMiss, sDesk); x.duration = 0; x.AddCondition(C.If, 0, SeatParam + "_Hit"); x.AddCondition(C.Equals, 0, "VRMode"); }
            { var x = T(sMiss, sVr); x.duration = 0; x.AddCondition(C.If, 0, SeatParam + "_Hit"); x.AddCondition(C.Equals, 1, "VRMode"); x.AddCondition(C.If, 0, PFloor); }
            { var x = T(sMiss, sOff); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); }
            { var x = T(sMiss, sOff); x.duration = 0; x.AddCondition(C.Equals, 1, "VRMode"); x.AddCondition(C.IfNot, 0, PFloor); }

            // Layer 2b: where the rig is (everyone). Riding on desktop: on the root. Riding in VR: across the ground
            // with the tracked hips (VRChat's VR root trails the head). Following: at the follow chain's tip, turned
            // with it; Follow <-> Ride glide (it steps under her / aside). Attacking: gliding onto the frozen aim hit,
            // facing it, and back; HandGun: turned to face the aim where it stands. Staying: on the frozen stay spot,
            // attacking from and returning to it; Heel glides it back to the tip. Dismissed following: it keeps its
            // place for the dive (Leaving), then Off, where Stay is forgotten. Head chop only while riding.
            AddLayer(ac, "GW2 Warclaw Placement", out var vfSm);
            {
                float disLen = mclips.TryGetValue(DismountClip.mount, out var dcl) ? dcl.length : 1.6f;
                // a chain pull's length: the face-aim placements hold for it (the chain flies to the frozen target)
                float chainLen = 0;
                foreach (var cn in Abilities.First(a => a.state == "Chain Pull").mount) if (mclips.TryGetValue(cn.Trim(), out var ccl)) chainLen += ccl.length;
                if (chainLen <= 0) chainLen = 4f;
                AnimationClip Place(string n, float len, float chop, params Pl[] keys)
                {
                    var c = new AnimationClip { name = n };
                    void K(string pth, System.Type ty, string prop, System.Func<Pl, float> f)
                        => AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(pth, ty, prop),
                               new AnimationCurve(keys.Select(k => new Keyframe(k.t * len, f(k))).ToArray()));
                    K("Rig", typeof(VRCPositionConstraint), "GlobalWeight", k => k.hips + k.tip + k.target + k.stay + k.runFrom > 0 ? 1 : 0);
                    K("Rig", typeof(VRCPositionConstraint), "Sources.source4.Weight", k => k.runFrom);
                    K("Rig", typeof(VRCPositionConstraint), "Sources.source0.Weight", k => k.hips);
                    K("Rig", typeof(VRCPositionConstraint), "Sources.source1.Weight", k => k.tip);
                    K("Rig", typeof(VRCPositionConstraint), "Sources.source2.Weight", k => k.target);
                    K("Rig", typeof(VRCPositionConstraint), "Sources.source3.Weight", k => k.stay);
                    K("Rig", typeof(VRCRotationConstraint), "GlobalWeight", k => k.fTip + k.fTarget + k.fStay + k.fStayT + k.fReturn + k.fHeel + k.fRun > 0 ? 1 : 0);
                    K("Rig", typeof(VRCRotationConstraint), "Sources.source6.Weight", k => k.fRun);
                    K("Rig", typeof(VRCRotationConstraint), "Sources.source0.Weight", k => k.fTip);
                    K("Rig", typeof(VRCRotationConstraint), "Sources.source1.Weight", k => k.fTarget);
                    K("Rig", typeof(VRCRotationConstraint), "Sources.source2.Weight", k => k.fStay);
                    K("Rig", typeof(VRCRotationConstraint), "Sources.source3.Weight", k => k.fStayT);
                    K("Rig", typeof(VRCRotationConstraint), "Sources.source4.Weight", k => k.fReturn);
                    K("Rig", typeof(VRCRotationConstraint), "Sources.source5.Weight", k => k.fHeel);
                    K("Aim/Attack Target/Return Face", typeof(VRCAimConstraint), "Sources.source0.Weight", k => k.retTip);
                    K("Aim/Attack Target/Return Face", typeof(VRCAimConstraint), "Sources.source1.Weight", k => k.retSpot);
                    K("Rig", typeof(VRCPositionConstraint), "FreezeToWorld", k => k.rigFreeze);
                    K("Aim/Attack Target", typeof(VRCParentConstraint), "FreezeToWorld", k => k.freeze);
                    K("Aim/Stay Spot", typeof(VRCParentConstraint), "FreezeToWorld", k => k.stayFreeze);
                    K("Aim/Stay Spot", typeof(VRCParentConstraint), "Sources.source0.Weight", k => 1 - k.spotTarget);
                    K("Aim/Stay Spot", typeof(VRCParentConstraint), "Sources.source1.Weight", k => k.spotTarget);
                    // Run From tracks the rig's own anchor (tip / spot / target) unless frozen; the Goal is the run's destination
                    K("Aim/Run From", typeof(VRCParentConstraint), "FreezeToWorld", k => k.rfFreeze);
                    K("Aim/Run From", typeof(VRCParentConstraint), "Sources.source0.Weight", k => k.tip);
                    K("Aim/Run From", typeof(VRCParentConstraint), "Sources.source1.Weight", k => k.stay);
                    K("Aim/Run From", typeof(VRCParentConstraint), "Sources.source2.Weight", k => k.target);
                    K("Aim/Goal", typeof(VRCParentConstraint), "Sources.source0.Weight", k => k.gTip);
                    K("Aim/Goal", typeof(VRCParentConstraint), "Sources.source1.Weight", k => k.gSpot);
                    K("Aim/Goal", typeof(VRCParentConstraint), "Sources.source2.Weight", k => k.gTarget);
                    K("Aim/Goal/Goal Eye", typeof(SphereCollider), "m_Enabled", k => k.goalOn);
                    K("Rig", typeof(VRCHeadChop), "m_Enabled", k => chop);
                    // dismissed: the whole apparatus off; riding only: the seat floor, its ray and the air floor
                    foreach (var g in new[] { "Rig", "Aim", "Follow" }) K(g, typeof(GameObject), "m_IsActive", k => 1 - k.off);
                    foreach (var g in new[] { "Seat", "Seat Ray", "Air Pin", "Air Floor" }) K(g, typeof(GameObject), "m_IsActive", k => k.ride);
                    AssetDatabase.AddObjectToAsset(c, path);
                    return c;
                }
                AnimationClip Hold(string n, Pl p, float chop = 0, float len = 1f / 60) => Place(n, len, chop, p.At(0), p.At(1));
                // a run from one placement to another, at RunSpeed x scale: a "pre" state (RunPre s: the Goal set to the
                // destination, Run From frozen at the start, the rig still at the start) so the distance -> speed pipeline
                // has settled, then the 1 s glide played at PRunSpeed (= RunSpeed / distance). Whatever either end freezes
                // stays frozen throughout. Transitions go INTO .pre and OUT of .run.
                (AnimatorState pre, AnimatorState run) Run(string n, Pl a, Pl b, Vector3 at, float scale = 1)
                {
                    var a2 = a.At(0); var b2 = b.At(1);
                    a2.freeze = b2.freeze = Mathf.Max(a.freeze, b.freeze); a2.stayFreeze = b2.stayFreeze = Mathf.Max(a.stayFreeze, b.stayFreeze);
                    a2.rigFreeze = b2.rigFreeze = Mathf.Max(a.rigFreeze, b.rigFreeze);
                    a2.rfFreeze = b2.rfFreeze = 1; a2.goalOn = b2.goalOn = 1;
                    a2.gTip = b2.gTip = b.tip; a2.gSpot = b2.gSpot = b.stay; a2.gTarget = b2.gTarget = b.target + b.runFrom * 0;   // the destination
                    var preP = a2.At(0); preP.gTip = a2.gTip; preP.gSpot = a2.gSpot; preP.gTarget = a2.gTarget; preP.goalOn = 1;
                    var pre = State(vfSm, n + " Pre", Place("Placement " + n + " Pre", RunPre, 0, preP.At(0), preP.At(1)), at + new Vector3(0, -40));
                    var run = State(vfSm, n, Place("Placement " + n, 1f, 0, a2, b2), at);
                    run.speedParameterActive = true; run.speedParameter = PRunSpeed; run.speed = scale;
                    // off as soon as the run ray has the goal (its distance is the speed; the ray was a miss in every hold,
                    // the sphere off); a miss for the whole pre = nothing to run (the goal is inside the sphere): snaps through
                    { var x = T(pre, run); x.duration = 0; x.AddCondition(C.If, 0, PRunRay + "_Hit"); }
                    { var x = T(pre, run, true); x.duration = 0; }
                    return (pre, run);
                }
                var vOff = State(vfSm, "Off", Hold("Placement Off", PlOff), new Vector3(300, 0));
                var rDesk = State(vfSm, "Ride (desktop)", Hold("Placement Ride Desktop", PlNone, 1), new Vector3(550, -120));
                var vOn = State(vfSm, "Ride (VR)", Hold("Placement Ride VR", PlHips, 1), new Vector3(550, -40));
                var fol = State(vfSm, "Follow", Hold("Placement Follow", PlTip), new Vector3(550, 80));
                var atk = Run("Attack", PlTip, PlTarget, new Vector3(800, 80), LeapSpeed / RunSpeed);
                var hold = State(vfSm, "Attack Hold", Hold("Placement Attack Hold", PlTarget), new Vector3(1050, 80));
                var back = Run("Return", PlReturnA, PlReturnB, new Vector3(800, 200));
                var aimAt = State(vfSm, "Face Aim", Hold("Placement Face Aim", PlTipFacing, 0, chainLen), new Vector3(550, 200));
                var leave = State(vfSm, "Leaving", Hold("Placement Leaving", PlTip, 0, disLen), new Vector3(300, 200));
                var stay = State(vfSm, "Stay", Hold("Placement Stay", PlStay), new Vector3(550, 320));
                var sAtk = Run("Stay Attack", PlStay, PlStayTarget, new Vector3(800, 320), LeapSpeed / RunSpeed);
                var sHold = State(vfSm, "Stay Attack Hold", Hold("Placement Stay Attack Hold", PlStayTarget), new Vector3(1050, 320));
                var sBack = Run("Stay Return", PlStayReturnA, PlStayReturnB, new Vector3(800, 440));
                var sAim = State(vfSm, "Stay Face Aim", Hold("Placement Stay Face Aim", PlStayFacing, 0, chainLen), new Vector3(550, 440));
                var heel = Run("Heel", PlHeelA, PlHeelB, new Vector3(300, 320));
                var sLeave = State(vfSm, "Leaving Stay", Hold("Placement Leaving Stay", PlStay, 0, disLen), new Vector3(300, 440));
                var send = Run("Send", PlTip, PlSent, new Vector3(1300, 80));
                var sSend = Run("Send (from stay)", PlStay, PlSentFromStay, new Vector3(1300, 320));
                var settle = State(vfSm, "Sent Settle", Hold("Placement Sent Settle", PlSentSettle, 0, 0.1f), new Vector3(1300, 200));
                var sent = State(vfSm, "Sent", Hold("Placement Sent", PlSentHold, 0, 0.1f), new Vector3(1550, 200));
                // driving: Aim (the target takes the live hit, 2 frames) -> Run (to it, frozen) -> Arrived (Run From onto it) -> Aim ...
                var dAim = State(vfSm, "Drive Aim", Hold("Placement Drive Aim", PlDriveAim, 0, 2f / 60), new Vector3(1300, -80));
                var dRun = Run("Drive Run", PlDriveRunA, PlDriveRunB, new Vector3(1550, -80));
                var dArr = State(vfSm, "Drive Arrived", Hold("Placement Drive Arrived", PlDriveArrived, 0, 2f / 60), new Vector3(1800, -80));
                // riding, a shot: the target frozen for the ability (the Ride placement otherwise lets it follow the aim)
                var rFireD = State(vfSm, "Ride Fire (desktop)", Hold("Placement Ride Fire Desktop", PlRideFire, 1, chainLen), new Vector3(800, -120));
                var rFireV = State(vfSm, "Ride Fire (VR)", Hold("Placement Ride Fire VR", PlHipsFire, 1, chainLen), new Vector3(800, -40));
                vfSm.defaultState = vOff;
                var runs = new[] { atk, back, sAtk, sBack, heel, send, sSend, dRun };
                IEnumerable<AnimatorState> Both(params (AnimatorState pre, AnimatorState run)[] rs) => rs.SelectMany(r => new[] { r.pre, r.run });
                // dismissed or ridden from nothing: Stay forgotten, so the next Follow comes to heel, not to an old spot
                {
                    var d = vOff.AddStateMachineBehaviour<VRCAvatarParameterDriver>(); d.localOnly = true;
                    d.parameters.Add(new VRC.SDKBase.VRC_AvatarParameterDriver.Parameter { type = VRC.SDKBase.VRC_AvatarParameterDriver.ChangeType.Set, name = PStay, value = 0 });
                }
                // the ride machine runs while it glides home (the Placement layer's own flag; every client runs this layer)
                void Returning(AnimatorState st, bool v)
                {
                    var d = st.AddStateMachineBehaviour<VRCAvatarParameterDriver>();
                    d.parameters.Add(new VRC.SDKBase.VRC_AvatarParameterDriver.Parameter { type = VRC.SDKBase.VRC_AvatarParameterDriver.ChangeType.Set, name = PReturning, value = v ? 1 : 0 });
                }
                foreach (var st in Both(back, sBack, heel, send, sSend, dRun).Append(dAim).Append(dArr)) Returning(st, true);
                foreach (var st in new[] { vOff, rDesk, vOn, fol, stay, aimAt, sAim, leave, sLeave, settle, sent, rFireD, rFireV, hold, sHold }.Concat(Both(atk, sAtk))) Returning(st, false);
                // sent there: it stands guard (PGuard) at the spot, which Stay (PStay, the wearer's, synced) now holds
                void Flag(AnimatorState st, string prm, bool v, bool local)
                {
                    var d = st.AddStateMachineBehaviour<VRCAvatarParameterDriver>(); d.localOnly = local;
                    d.parameters.Add(new VRC.SDKBase.VRC_AvatarParameterDriver.Parameter { type = VRC.SDKBase.VRC_AvatarParameterDriver.ChangeType.Set, name = prm, value = v ? 1 : 0 });
                }
                Flag(sent, PStay, true, true); Flag(sent, PGuard, true, false);
                foreach (var st in new[] { vOff, rDesk, vOn, fol, heel.pre, leave }) Flag(st, PGuard, false, false);
                void ToRide(AnimatorState from, float dur)
                {
                    { var x = T(from, rDesk); x.duration = dur; x.AddCondition(C.If, 0, PRide); x.AddCondition(C.Equals, 0, "VRMode"); }
                    { var x = T(from, vOn); x.duration = dur; x.AddCondition(C.If, 0, PRide); x.AddCondition(C.Equals, 1, "VRMode"); x.AddCondition(C.IfNot, 0, "InStation"); }
                }
                ToRide(vOff, 0);
                { var x = T(vOff, fol); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.If, 0, PFollow); }
                foreach (var st in new[] { rDesk, vOn })
                {
                    { var x = T(st, vOff); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.IfNot, 0, PFollow); }
                    { var x = T(st, fol); x.duration = MountUpGlide; x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.If, 0, PFollow); }   // it steps aside
                }
                { var x = T(rDesk, vOff); x.duration = 0; x.AddCondition(C.Equals, 1, "VRMode"); }
                { var x = T(vOn, vOff); x.duration = 0; x.AddCondition(C.Equals, 0, "VRMode"); }
                { var x = T(vOn, vOff); x.duration = 0; x.AddCondition(C.If, 0, "InStation"); }
                // riding: the left hand's shot (Chain Pull / Pounce armed) freezes the target for the ability's length
                foreach (var (rideSt, fire) in new[] { (rDesk, rFireD), (vOn, rFireV) })
                {
                    foreach (var cmd in new[] { CmdChain, CmdPounce })
                    { var x = T(rideSt, fire); x.duration = 0; x.AddCondition(C.Equals, cmd, PCommand); x.AddCondition(C.Equals, GunGesture, "GestureLeft"); x.AddCondition(C.If, 0, AimParam + "_Hit"); }
                    { var x = T(fire, rideSt, true); x.duration = 0; }
                    { var x = T(fire, vOff); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); }
                }
                var following = new[] { fol, hold, aimAt }.Concat(Both(atk, back, send)).ToArray();
                var staying = new[] { stay, sHold, sAim, settle, sent }.Concat(Both(sAtk, sBack, sSend)).ToArray();
                var driving = new[] { dAim, dArr }.Concat(Both(dRun)).ToArray();
                foreach (var st in following.Concat(staying).Concat(driving).Concat(Both(heel))) ToRide(st, MountUpGlide);   // Ride: it comes under her
                foreach (var st in following.Concat(Both(heel))) { var x = T(st, leave); x.duration = LeaveGlide; x.AddCondition(C.IfNot, 0, PFollow); x.AddCondition(C.IfNot, 0, PRide); }
                foreach (var st in staying.Concat(driving)) { var x = T(st, sLeave); x.duration = LeaveGlide; x.AddCondition(C.IfNot, 0, PFollow); x.AddCondition(C.IfNot, 0, PRide); }
                foreach (var st in new[] { leave, sLeave })
                {
                    { var x = T(st, vOff, true); x.duration = 0; }
                    { var x = T(st, fol); x.duration = 0; x.AddCondition(C.If, 0, PFollow); x.AddCondition(C.IfNot, 0, PRide); }   // called back mid-dive
                    ToRide(st, 0);
                }
                // a shot: the command armed, the right hand's HandGun, the aim on something
                void Shot(AnimatorStateTransition x, int cmd) { x.AddCondition(C.Equals, cmd, PCommand); x.AddCondition(C.Equals, GunGesture, "GestureRight"); x.AddCondition(C.If, 0, AimParam + "_Hit"); }
                // attacks from a resting placement: Pounce shot -> lunge there, keep at it while the shot is held, run
                // back; Chain Pull shot -> turn to face the shot and hold its ground for the pull
                void Attacks(AnimatorState rest, (AnimatorState pre, AnimatorState run) a, AnimatorState h, (AnimatorState pre, AnimatorState run) b, AnimatorState aim)
                {
                    { var x = T(rest, a.pre); x.duration = 0; Shot(x, CmdPounce); }
                    { var x = T(a.run, h, true); x.duration = 0; }
                    { var x = T(h, b.pre); x.duration = 0; x.AddCondition(C.NotEqual, GunGesture, "GestureRight"); }
                    { var x = T(h, b.pre); x.duration = 0; x.AddCondition(C.NotEqual, CmdPounce, PCommand); }
                    { var x = T(b.run, rest, true); x.duration = 0.25f; }
                    { var x = T(rest, aim); x.duration = 0.2f; Shot(x, CmdChain); }
                    { var x = T(aim, rest, true); x.duration = 0.3f; }
                }
                Attacks(fol, atk, hold, back, aimAt);
                Attacks(stay, sAtk, sHold, sBack, sAim);
                // go there: the Go There shot, from following or from the spot. Arrived: Stay on, the spot settles onto
                // the target and it stands guard; else it runs straight back to heel
                { var x = T(fol, send.pre); x.duration = 0; Shot(x, CmdGo); }
                { var x = T(stay, sSend.pre); x.duration = 0; Shot(x, CmdGo); }
                { var x = T(send.run, settle, true); x.duration = 0; x.AddCondition(C.If, 0, PStay); }
                { var x = T(send.run, back.pre, true); x.duration = 0; x.AddCondition(C.IfNot, 0, PStay); }
                { var x = T(sSend.run, settle, true); x.duration = 0; }
                { var x = T(settle, sent, true); x.duration = 0; }
                { var x = T(sent, stay, true); x.duration = 0; }
                // driving: Drive armed, Fingerpoint held with the aim on something: leg after leg to the pointer; let go
                // (the aim lost, the command changed) on arriving: Stay on, the spot settles there and it guards; else
                // it runs back to heel
                foreach (var from in new[] { fol, stay }) { var x = T(from, dAim); x.duration = 0; x.AddCondition(C.Equals, CmdDrive, PCommand); x.AddCondition(C.Equals, PointGesture, "GestureRight"); x.AddCondition(C.If, 0, AimParam + "_Hit"); }
                { var x = T(dAim, dRun.pre, true); x.duration = 0; }
                { var x = T(dRun.run, dArr, true); x.duration = 0; }
                { var x = T(dArr, dAim, true); x.duration = 0; x.AddCondition(C.Equals, CmdDrive, PCommand); x.AddCondition(C.Equals, PointGesture, "GestureRight"); x.AddCondition(C.If, 0, AimParam + "_Hit"); }
                foreach (var stayOn in new[] { true, false })
                {
                    var to = stayOn ? settle : back.pre;
                    { var x = T(dArr, to, true); x.duration = 0; x.AddCondition(C.NotEqual, CmdDrive, PCommand); x.AddCondition(stayOn ? C.If : C.IfNot, 0, PStay); }
                    { var x = T(dArr, to, true); x.duration = 0; x.AddCondition(C.NotEqual, PointGesture, "GestureRight"); x.AddCondition(stayOn ? C.If : C.IfNot, 0, PStay); }
                    { var x = T(dArr, to, true); x.duration = 0; x.AddCondition(C.IfNot, 0, AimParam + "_Hit"); x.AddCondition(stayOn ? C.If : C.IfNot, 0, PStay); }
                }
                { var x = T(fol, stay); x.duration = 0.2f; x.AddCondition(C.If, 0, PStay); }
                { var x = T(stay, heel.pre); x.duration = 0; x.AddCondition(C.IfNot, 0, PStay); }
                { var x = T(heel.run, fol, true); x.duration = 0.25f; }
            }
            // the runs' speed: PRunSpeed = RunSpeed / the Run From -> Goal distance (the run ray's metres), the run
            // states' speed parameter -- a 1 s glide then takes distance / RunSpeed. An AAP tree (1/x, piecewise).
            AddLayer(ac, "GW2 Warclaw Run Speed", out var rsSm);
            {
                var tree = Tree(ac, "Run Speed", BlendTreeType.Simple1D, PDist);
                foreach (var d in new[] { 0f, RunMin, 0.5f, 0.8f, 1.2f, 1.8f, 2.5f, 3.5f, 4.5f, 6f, 8f, 11f, 15f, 20f, 26f, 32f, RunMiss - 1 })
                    tree.AddChild(Const(path, "Run Speed " + d, ("", typeof(Animator), PRunSpeed, RunSpeed / Mathf.Max(d, RunMin))), d);
                foreach (var d in new[] { RunMiss + 1, RunRayMax })
                    tree.AddChild(Const(path, "Run Speed miss " + d, ("", typeof(Animator), PRunSpeed, RunSpeed / RunMin)), d);
                var st = State(rsSm, "Speed", tree, new Vector3(300, 0)); st.writeDefaultValues = true;
                rsSm.defaultState = st;
            }
            // the aim ray's origin: the head on desktop; in VR the right hand, or the left while riding
            AddLayer(ac, "GW2 Warclaw Aim", out var aimSm);
            {
                AnimationClip Aim(string n, float head, float right, float left) => Const(path, n, ("Aim/Aim Ray", typeof(VRCParentConstraint), "Sources.source0.Weight", head),
                                                                       ("Aim/Aim Ray", typeof(VRCParentConstraint), "Sources.source1.Weight", right),
                                                                       ("Aim/Aim Ray", typeof(VRCParentConstraint), "Sources.source2.Weight", left));
                var aDesk = State(aimSm, "Head", Aim("Aim Head", 1, 0, 0), new Vector3(300, 0));
                var aVr = State(aimSm, "Right Hand", Aim("Aim Right Hand", 0, 1, 0), new Vector3(550, -60));
                var aVrL = State(aimSm, "Left Hand (riding)", Aim("Aim Left Hand", 0, 0, 1), new Vector3(550, 60));
                aimSm.defaultState = aDesk;
                foreach (var st in new[] { aDesk, aVr, aVrL })
                {
                    if (st != aVr) { var x = T(st, aVr); x.duration = 0; x.AddCondition(C.Equals, 1, "VRMode"); x.AddCondition(C.IfNot, 0, PRide); }
                    if (st != aVrL) { var x = T(st, aVrL); x.duration = 0; x.AddCondition(C.Equals, 1, "VRMode"); x.AddCondition(C.If, 0, PRide); }
                    if (st != aDesk) { var x = T(st, aDesk); x.duration = 0; x.AddCondition(C.Equals, 0, "VRMode"); }
                }
            }
            // the reticle (the wearer only): at the aim's hit while a command is armed and the aiming hand points or
            // fires -- the right hand free, the left riding -- tinted by the command
            AddLayer(ac, "GW2 Warclaw Reticle", out var retSm);
            {
                AnimationClip Marks(string n, int on) => Const(path, n, Enumerable.Range(0, CmdColors.Length)
                    .Select(i => ("Aim/Aim Mark/Reticle " + (i + 1), typeof(GameObject), "m_IsActive", i == on ? 1f : 0f))
                    .Append(("Aim/Aim Ray/Beam", typeof(GameObject), "m_IsActive", on >= 0 ? 1f : 0f)).ToArray());
                var retOff = State(retSm, "Off", Marks("Reticle Off", -1), new Vector3(300, 0));
                retSm.defaultState = retOff;
                var ons = new List<AnimatorState>();
                for (int i = 0; i < CmdColors.Length; i++)
                {
                    var on = State(retSm, "Aiming " + (i + 1), Marks("Reticle " + (i + 1), i), new Vector3(550, 80 * i - 120));
                    foreach (var (hand, riding) in new[] { ("GestureRight", false), ("GestureLeft", true) })
                        foreach (var g in new[] { PointGesture, GunGesture })
                        {
                            var x = T(retOff, on); x.duration = 0; x.AddCondition(C.If, 0, "IsLocal"); x.AddCondition(C.Equals, i + 1, PCommand);
                            x.AddCondition(C.If, 0, AimParam + "_Hit"); x.AddCondition(C.Equals, g, hand); x.AddCondition(riding ? C.If : C.IfNot, 0, PRide);
                        }
                    { var x = T(on, retOff); x.duration = 0; x.AddCondition(C.NotEqual, i + 1, PCommand); }
                    { var x = T(on, retOff); x.duration = 0; x.AddCondition(C.IfNot, 0, AimParam + "_Hit"); }
                    { var x = T(on, retOff); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.NotEqual, PointGesture, "GestureRight"); x.AddCondition(C.NotEqual, GunGesture, "GestureRight"); }
                    { var x = T(on, retOff); x.duration = 0; x.AddCondition(C.If, 0, PRide); x.AddCondition(C.NotEqual, PointGesture, "GestureLeft"); x.AddCondition(C.NotEqual, GunGesture, "GestureLeft"); }
                    ons.Add(on);
                }
            }
            // where it follows: the Settings radial slides the follow chain's root left (0) .. right (1) of the wearer
            AddLayer(ac, "GW2 Warclaw Follow Side", out var fsSm);
            {
                // nine points along the half circle (left .. behind .. right); the tree blends the carrier between them
                var tree = Tree(ac, "Follow Side", BlendTreeType.Simple1D, PFollowSide);
                for (int i = 0; i <= 8; i++)
                {
                    float side = i / 8f; Vector3 p = FollowCarrier(side);
                    tree.AddChild(Const(path, "Follow Side " + i, ("Follow", typeof(Transform), "m_LocalPosition.x", p.x), ("Follow", typeof(Transform), "m_LocalPosition.z", p.z)), side);
                }
                fsSm.defaultState = State(fsSm, "Side", tree, new Vector3(300, 0));
            }

            // the Mount FX toggle (everyone): every emitter / trail object on the mount on or off (after the ride machine's
            // layer, whose clips key the emitters' activity, so it wins)
            if (fxObjects.Length > 0)
            {
                AddLayer(ac, "GW2 Warclaw FX Toggle", out var fxSm);
                AnimationClip FxClip(string n, float on) => Const(path, n, fxObjects.Select(pth => (pth, typeof(GameObject), "m_IsActive", on)).ToArray());
                var fxOn = State(fxSm, "On", FxClip("Mount FX On", 1), new Vector3(300, 0));
                var fxOff = State(fxSm, "Off", FxClip("Mount FX Off", 0), new Vector3(550, 0));
                fxSm.defaultState = fxOn;
                T(fxOn, fxOff).AddCondition(C.IfNot, 0, PFx);
                T(fxOff, fxOn).AddCondition(C.If, 0, PFx);
            }
            // Layer 2c: the saddle seat's click area (everyone: anyone's view of it), while riding with Saddle on
            AddLayer(ac, "GW2 Warclaw Saddle", out var sdSm);
            {
                var sdOff = State(sdSm, "Off", Const(path, "Saddle Off", ("Rig/Ground Ray Base/Drive Height/Drive/Saddle Station", typeof(BoxCollider), "m_Enabled", 0f)), new Vector3(300, 0));
                var sdOn = State(sdSm, "On", Const(path, "Saddle On", ("Rig/Ground Ray Base/Drive Height/Drive/Saddle Station", typeof(BoxCollider), "m_Enabled", 1f)), new Vector3(550, 0));
                sdSm.defaultState = sdOff;
                // offered whenever the warclaw is out (ridden or following) with Saddle on
                foreach (var outP in new[] { PRide, PFollow }) { var a1 = T(sdOff, sdOn); a1.duration = 0; a1.AddCondition(C.If, 0, outP); a1.AddCondition(C.If, 0, PSaddle); }
                { var x = T(sdOn, sdOff); x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.IfNot, 0, PFollow); }
                T(sdOn, sdOff).AddCondition(C.IfNot, 0, PSaddle);
            }
            // Layer 2d: steering (wearer, seated): the seat's offset from the joystick, which VRChat turns into travel
            AddLayer(ac, "GW2 Warclaw Steer", out var drSm);
            {
                AnimationClip D(string n, float z, float yaw) => Const(path, n, ("Rig/Ground Ray Base/Drive Height/Drive", typeof(Transform), "m_LocalPosition.z", z),
                    ("Rig/Ground Ray Base/Drive Height/Drive", typeof(Transform), "m_LocalPosition.x", 0f), ("Rig/Ground Ray Base/Drive Height/Drive", typeof(Transform), "localEulerAnglesRaw.y", yaw));
                var still = D("Steer Still", 0, 0);
                var tree = Tree(ac, "Steer", BlendTreeType.SimpleDirectional2D, PDriveX, PDriveY);
                tree.AddChild(still, Vector2.zero);
                tree.AddChild(D("Steer Forward", DriveStep, 0), new Vector2(0, 1));
                tree.AddChild(D("Steer Back", -DriveBack, 0), new Vector2(0, -1));
                tree.AddChild(D("Steer Left", 0, -DriveTurn), new Vector2(-1, 0));
                tree.AddChild(D("Steer Right", 0, DriveTurn), new Vector2(1, 0));
                var drIdle = State(drSm, "Idle", still, new Vector3(300, 0));
                var drOn = State(drSm, "Steering", tree, new Vector3(550, 0));
                drSm.defaultState = drIdle;
                var b1 = T(drIdle, drOn); b1.duration = 0; b1.AddCondition(C.If, 0, "IsLocal"); b1.AddCondition(C.If, 0, "InStation"); b1.AddCondition(C.If, 0, PRide);
                T(drOn, drIdle).AddCondition(C.IfNot, 0, "InStation");
                T(drOn, drIdle).AddCondition(C.IfNot, 0, PRide);
            }

            // Layer 3: stealth (others: hidden; the wearer: thinned)
            AddLayer(ac, "GW2 Warclaw Stealth", out var stSm);
            var vis = renderers.Select(r => (r, typeof(SkinnedMeshRenderer), "m_Enabled", 1f)).Concat(renderers.Select(r => (r, typeof(SkinnedMeshRenderer), "material._Cutoff", 0.25f))).ToArray();
            var gone = renderers.Select(r => (r, typeof(SkinnedMeshRenderer), "m_Enabled", 0f)).ToArray();
            var thin = renderers.Select(r => (r, typeof(SkinnedMeshRenderer), "material._Cutoff", 0.8f)).ToArray();
            var tOff = State(stSm, "Visible", Const(path, "Stealth Off", vis), new Vector3(300, 0));
            var tRemote = State(stSm, "Stealth (others)", Const(path, "Stealth Others", gone), new Vector3(550, -60));
            var tLocal = State(stSm, "Stealth (wearer)", Const(path, "Stealth Wearer", thin), new Vector3(550, 60));
            stSm.defaultState = tOff;
            var a = T(tOff, tRemote); a.AddCondition(C.If, 0, PStealth); a.AddCondition(C.IfNot, 0, "IsLocal");
            var b2 = T(tOff, tLocal); b2.AddCondition(C.If, 0, PStealth); b2.AddCondition(C.If, 0, "IsLocal");
            T(tRemote, tOff).AddCondition(C.IfNot, 0, PStealth);
            T(tLocal, tOff).AddCondition(C.IfNot, 0, PStealth);

            // Layer 4: the rider on the warclaw's MountA (desktop only: in VR the tracked body is the player's)
            if (attach)
            {
                AddLayer(ac, "GW2 Warclaw Attach", out var atSm);
                AnimationClip Anchor(string n, float seated, float len) => ConstLen(path, n, len,
                    ("Rider Anchor", typeof(VRCParentConstraint), "Sources.source0.Weight", 1 - seated),
                    ("Rider Anchor", typeof(VRCParentConstraint), "Sources.source1.Weight", seated));
                float disLen = mclips.TryGetValue(DismountClip.mount, out var dc) ? dc.length : 1.6f;
                var aRest = State(atSm, "Rest", Anchor("Rider Rest", 0, 1f / 60), new Vector3(300, 0));
                var aOn = State(atSm, "Seated", Anchor("Rider Seated", 1, 1f / 60), new Vector3(550, 0));
                // the warclaw dives into the ground: the rider lets go of the saddle and drops to the ground
                var letGo = new AnimationClip { name = "Rider Getting Off" };
                AnimationUtility.SetEditorCurve(letGo, EditorCurveBinding.FloatCurve("Rider Anchor", typeof(VRCParentConstraint), "Sources.source0.Weight"), new AnimationCurve(new Keyframe(0, 0), new Keyframe(RiderLetGo, 1), new Keyframe(disLen, 1)));
                AnimationUtility.SetEditorCurve(letGo, EditorCurveBinding.FloatCurve("Rider Anchor", typeof(VRCParentConstraint), "Sources.source1.Weight"), new AnimationCurve(new Keyframe(0, 1), new Keyframe(RiderLetGo, 0), new Keyframe(disLen, 0)));
                AssetDatabase.AddObjectToAsset(letGo, path);
                var aOff = State(atSm, "Getting Off", letGo, new Vector3(550, 120));
                // mounting: she stays at rest while the warclaw rises out of the ground (SummonRise), then settles onto
                // the saddle (anchored at once, she was pulled underground with it, 2026-11-08)
                var aMount = State(atSm, "Mounting", Anchor("Rider Mounting", 0, SummonRise), new Vector3(550, -120));
                atSm.defaultState = aRest;
                var on = T(aRest, aMount); on.AddCondition(C.If, 0, PRide); on.AddCondition(C.Equals, 0, "VRMode");
                { var x = T(aMount, aOn, true); x.duration = 0.35f; }
                { var x = T(aMount, aRest); x.duration = 0.2f; x.AddCondition(C.IfNot, 0, PRide); }
                T(aOn, aOff).AddCondition(C.IfNot, 0, PRide);
                T(aOn, aRest).AddCondition(C.Equals, 1, "VRMode");
                T(aOff, aOn).AddCondition(C.If, 0, PRide);
                T(aOff, aRest, true);
            }

            // Layer 5: paw grounding and jumps (everyone; Grounded is synced). Riding on the ground the paw
            // rays run; airborne (a jump, a ledge, a slope's hop) they stop, so the hits hold their offset
            // below the rider and the warclaw goes up and down with her (no view bob, no sinking into the
            // ground the rays would find below), and land back on the rays' ground.
            AddLayer(ac, "GW2 Warclaw Jump", out var jSm);
            AnimationClip Rays(string n, float on) => Const(path, n, ("Rig/Ground Ray Base/Paw Rays", typeof(GameObject), "m_IsActive", on),
                                                            ("Rig/Ground Ray Base", typeof(VRCPositionConstraint), "GlobalWeight", on));
            var jOff = State(jSm, "Off", Rays("Paw Rays Off", 0), new Vector3(300, 0));
            var jG = State(jSm, "On Ground", Rays("Paw Rays On", 1), new Vector3(550, -60));
            var jA = State(jSm, "Airborne", Rays("Paw Rays Held", 0), new Vector3(550, 60));
            jSm.defaultState = jOff;
            { var x = T(jOff, jG); x.duration = 0; x.AddCondition(C.If, 0, PRide); x.AddCondition(C.If, 0, "Grounded"); x.AddCondition(C.IfNot, 0, PAir); }
            { var x = T(jG, jA); x.duration = 0; x.AddCondition(C.IfNot, 0, "Grounded"); }
            { var x = T(jG, jA); x.duration = 0; x.AddCondition(C.If, 0, PAir); }
            { var x = T(jA, jG); x.duration = 0; x.AddCondition(C.If, 0, "Grounded"); x.AddCondition(C.IfNot, 0, PAir); x.AddCondition(C.If, 0, PRide); }
            foreach (var st in new[] { jG, jA }) { var x = T(st, jOff); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); }
            var jF = State(jSm, "Following", Rays("Paw Rays Following", 1), new Vector3(300, 160));
            { var x = T(jOff, jF); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.If, 0, PFollow); }
            { var x = T(jF, jOff); x.duration = 0; x.AddCondition(C.IfNot, 0, PFollow); }
            { var x = T(jF, jOff); x.duration = 0; x.AddCondition(C.If, 0, PRide); }

            // Layer 6: Feline Reflexes, the warclaw's mid-air jumps (wearer only; GW2Mount/Air is synced so
            // everyone's warclaw keeps riding along while she stands on the air floor). Ready -> (falling,
            // high enough) Fall 1: the floor pinned under her, sinking -> (she jumps off it) Up 1 -> Fall 2 ...
            // -> Up AirJumps: no more floors. Landing on the seat (the ground ray) resets.
            AddLayer(ac, "GW2 Warclaw Feline Reflexes", out var fr);
            AnimationClip Floor(string n, bool on, float lenOverride = 0)
            {
                var c = new AnimationClip { name = n };
                float len = lenOverride > 0 ? lenOverride : on ? AirHold : 1f / 60;
                void K(string pth, System.Type t, string prop, float v) =>
                    AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(pth, t, prop), AnimationCurve.Constant(0, len, v));
                K("Air Pin", typeof(VRCParentConstraint), "FreezeToWorld", on ? 1 : 0);
                K("Air Floor", typeof(BoxCollider), "m_Enabled", on ? 1 : 0);
                K("Air Floor", typeof(BoxCollider), "m_IsTrigger", on ? 0 : 1);
                var y = AnimationCurve.Constant(0, len, on ? -AirStartBelow : 0);
                AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve("Air Pin/Air Sink", typeof(Transform), "m_LocalPosition.y"), y);
                AssetDatabase.AddObjectToAsset(c, path);
                return c;
            }
            void SetAir(AnimatorState st, bool v)
            {
                var d = st.AddStateMachineBehaviour<VRCAvatarParameterDriver>();
                d.localOnly = true;
                d.parameters.Add(new VRC.SDKBase.VRC_AvatarParameterDriver.Parameter { type = VRC.SDKBase.VRC_AvatarParameterDriver.ChangeType.Set, name = PAir, value = v ? 1 : 0 });
            }
            var floorOff = Floor("Air Floor Off", false); var floorOn = Floor("Air Floor On", true);
            var floorCool = Floor("Air Floor Cooldown", false, AirCooldown);
            var ready = State(fr, "Ready", floorOff, new Vector3(300, 0));
            fr.defaultState = ready; SetAir(ready, false);
            var falls = new List<AnimatorState>(); var ups = new List<AnimatorState>(); var upReady = new List<AnimatorState>();
            var spent = State(fr, "Spent", floorOff, new Vector3(550, 240));   // no jump in the window: falling on, no floors
            for (int k = 1; k <= AirJumps; k++)
            {
                var f = State(fr, "Fall " + k, floorOn, new Vector3(550 + 250 * k, -80)); SetAir(f, true); falls.Add(f);
                var u = State(fr, "Up " + k, floorCool, new Vector3(550 + 250 * k, 80)); ups.Add(u);
                var ur = State(fr, "Up " + k + " Ready", floorOff, new Vector3(550 + 250 * k, 160)); upReady.Add(ur);
                { var x = T(u, ur, true); x.exitTime = 1; x.duration = 0; }
            }
            // seat heights: on the seat the ground ray's hit is RayUp + seat below its start
            void Landed(AnimatorState from, AnimatorState to)
            {
                foreach (var (vr, seatH) in new[] { (0, SeatDesktop), (1, SeatVR) })
                {
                    var x = T(from, to); x.duration = 0;
                    x.AddCondition(C.Equals, vr, "VRMode"); x.AddCondition(C.If, 0, GroundParam + "_Hit");
                    x.AddCondition(C.Less, RayUp + seatH + LandSlack, GroundParam + "_Distance");
                }
            }
            void HighFall(AnimatorState from, AnimatorState to)
            {
                foreach (var (vr, seatH) in new[] { (0, SeatDesktop), (1, SeatVR) })
                {
                    var x = T(from, to); x.duration = 0;
                    x.AddCondition(C.Equals, vr, "VRMode"); x.AddCondition(C.Less, FallSpeed, "VelocityY");
                    x.AddCondition(C.IfNot, 0, "Grounded"); x.AddCondition(C.Greater, RayUp + seatH + AirMinHeight, GroundParam + "_Distance");
                }
                var miss = T(from, to); miss.duration = 0;      // nothing below within the ray: high enough
                miss.AddCondition(C.Less, FallSpeed, "VelocityY"); miss.AddCondition(C.IfNot, 0, "Grounded"); miss.AddCondition(C.IfNot, 0, GroundParam + "_Hit");
            }
            {
                // first fall: wearer, riding
                foreach (var (vr, seatH) in new[] { (0, SeatDesktop), (1, SeatVR) })
                {
                    var x = T(ready, falls[0]); x.duration = 0;
                    x.AddCondition(C.If, 0, "IsLocal"); x.AddCondition(C.If, 0, PRide); x.AddCondition(C.Equals, vr, "VRMode");
                    x.AddCondition(C.Less, FallSpeed, "VelocityY"); x.AddCondition(C.IfNot, 0, "Grounded");
                    x.AddCondition(C.Greater, RayUp + seatH + AirMinHeight, GroundParam + "_Distance");
                }
                var miss = T(ready, falls[0]); miss.duration = 0;
                miss.AddCondition(C.If, 0, "IsLocal"); miss.AddCondition(C.If, 0, PRide);
                miss.AddCondition(C.Less, FallSpeed, "VelocityY"); miss.AddCondition(C.IfNot, 0, "Grounded"); miss.AddCondition(C.IfNot, 0, GroundParam + "_Hit");
            }
            for (int k = 0; k < AirJumps; k++)
            {
                var jump = T(falls[k], ups[k]); jump.duration = 0; jump.AddCondition(C.Greater, JumpSpeed, "VelocityY");
                Landed(falls[k], ready);
                if (k + 1 < AirJumps) HighFall(upReady[k], falls[k + 1]);
                Landed(ups[k], ready); Landed(upReady[k], ready);
                { var lapse = T(falls[k], spent, true); lapse.exitTime = 1; lapse.duration = 0; }
            }
            Landed(spent, ready);
            foreach (var st in falls.Concat(ups).Concat(upReady).Append(spent)) { var x = T(st, ready); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); }

            AssetDatabase.SaveAssets();
            return ac;
        }

        /// Rider Rest (the armature's rest pose, under the top object at the player), Rider Seat (at MountA as it is
        /// in the idle, the avatar's orientation, parented to the Saddle bone so it follows every lunge) and Rider
        /// Anchor between them; the armature gets a parent constraint on the anchor. False when the avatar has no
        /// armature object above Hips.
        static bool Attach(VRCAvatarDescriptor avatar, Transform top, GameObject mount, Dictionary<string, AnimationClip> mclips, List<string> notes)
        {
            var an = avatar.GetComponent<Animator>();
            Transform hips = an != null && an.isHuman ? an.GetBoneTransform(HumanBodyBones.Hips) : null;
            Transform arm = hips != null ? hips.parent : null;
            if (arm == null || arm == avatar.transform) { notes.Add("no armature object above Hips: the rider is not attached"); return false; }
            foreach (var old in arm.GetComponents<VRCParentConstraint>())
                if (old.Sources.Count == 0 || old.Sources.Any(x => x.SourceTransform == null || x.SourceTransform.name == "Rider Anchor"))
                    Undo.DestroyObjectImmediate(old);

            Transform mountA = mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == "actionpoint:MountA");
            if (mountA == null) { notes.Add("the mount has no MountA: the rider is not attached"); return false; }
            GameObject holderGo = mount.transform.parent.parent.parent.gameObject;   // Warclaw (Tilt/Roll/Nian below it)
            bool was = holderGo.activeSelf;
            holderGo.SetActive(true);
            if (mclips.TryGetValue("ummidle", out var idle)) idle.SampleAnimation(mount, 0);

            Transform rest = Child(top, "Rider Rest");
            rest.SetPositionAndRotation(arm.position, arm.rotation);
            Transform saddle = mount.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == "bone:Saddle") ?? mountA;
            var seatT = new GameObject("Rider Seat").transform;
            seatT.SetParent(saddle, false);
            // the rider's root at MountA, facing as the avatar does (GW2: the rider clip's root is MountA)
            seatT.SetPositionAndRotation(mountA.position + (arm.position - avatar.transform.position), arm.rotation);
            holderGo.SetActive(was);

            Transform anchor = Child(top, "Rider Anchor");
            anchor.SetPositionAndRotation(arm.position, arm.rotation);
            var ac = anchor.gameObject.AddComponent<VRCParentConstraint>();
            ac.Sources.Add(new VRCConstraintSource { SourceTransform = rest, Weight = 1 });
            ac.Sources.Add(new VRCConstraintSource { SourceTransform = seatT, Weight = 0 });
            ac.IsActive = true; ac.Locked = true;

            var pc = Undo.AddComponent<VRCParentConstraint>(arm.gameObject);
            pc.Sources.Add(new VRCConstraintSource { SourceTransform = anchor, Weight = 1 });
            pc.IsActive = true; pc.Locked = true;
            return true;
        }

        /// The mount's Castlemist/GW2 materials get castlemist's dissolve (whole at amount 0, so nothing
        /// changes until the summon / dismiss clips animate it), edged in the warclaw's own glow colour.
        static void PrepareDissolve(GameObject mount, List<string> notes)
        {
            var noise = AssetDatabase.LoadAssetAtPath<Texture2D>(DissolveNoise);
            if (noise == null) { notes.Add("no " + DissolveNoise + ": no dissolve"); return; }
            foreach (var m in mount.GetComponentsInChildren<SkinnedMeshRenderer>(true).SelectMany(r => r.sharedMaterials).Where(m => m != null).Distinct())
            {
                if (!m.HasProperty("_UseDissolve")) { notes.Add(m.name + ": not Castlemist/GW2, no dissolve"); continue; }
                m.SetFloat("_UseDissolve", 1); m.SetTexture("_DissolveTex", noise); m.SetTextureScale("_DissolveTex", new Vector2(3, 3));
                m.SetFloat("_DissolveUV", 0); m.SetFloat("_DissolveAmount", 0); m.SetFloat("_DissolveEdge", 0.08f);
                // Sunfire Lava's glow (dye channel 4, as the fur glow), HDR
                m.SetColor("_DissolveEdgeColor", new Color(3f, 1.1f, 0.15f, 1));
                EditorUtility.SetDirty(m);
            }
        }

        // ---------------------------------------------------------------- rider

        static AnimatorController BuildRider(Dictionary<string, AnimationClip> rclips, List<string> notes)
        {
            string path = OutDir + "/GW2 Warclaw Rider.controller";
            var ac = Fresh(path);
            ac.AddParameter(PRide, AnimatorControllerParameterType.Bool);
            ac.AddParameter(PAbility, AnimatorControllerParameterType.Int);
            ac.AddParameter("GestureLeft", AnimatorControllerParameterType.Int);
            ac.AddParameter(PCommand, AnimatorControllerParameterType.Int);
            foreach (var p in Locomotion) ac.AddParameter(p, AnimatorControllerParameterType.Float);
            ac.AddParameter("VelocityY", AnimatorControllerParameterType.Float);
            ac.AddParameter("Grounded", AnimatorControllerParameterType.Bool);
            var layers = ac.layers; layers[0].name = "GW2 Warclaw Rider"; ac.layers = layers;
            BuildRideMachine(ac, ac.layers[0].stateMachine, n => Get(rclips, n, notes), null, false, null);
            AddTurnSmoothing(ac, path);

            // Desktop: seated, the head, hips and hands go to the animation too (only the feet did, and VRChat's
            // desktop body stood up on the saddle whenever she stood still); the view follows her animated head.
            // Back to tracking once the dismount has played. VR keeps its tracked body.
            ac.AddParameter("VRMode", AnimatorControllerParameterType.Int);
            AddLayer(ac, "GW2 Warclaw Rider Tracking", out var tk);
            var wait = new AnimationClip { name = "Rider Tracking Wait" };   // tracking is back once she has let go (no dive for her)
            AnimationUtility.SetEditorCurve(wait, EditorCurveBinding.FloatCurve("GW2 Warclaw Rider Wait", typeof(GameObject), "m_IsActive"), AnimationCurve.Constant(0, RiderLetGo, 0));
            AssetDatabase.AddObjectToAsset(wait, path);
            AnimationClip none = ConstLen(path, "Rider Tracking None", 1f / 60, ("GW2 Warclaw Rider Wait", typeof(GameObject), "m_IsActive", 0f));
            var tFree = State(tk, "Tracked", none, new Vector3(300, 0));
            var tSeat = State(tk, "Seated (desktop)", none, new Vector3(550, 0));
            var tOff = State(tk, "Getting Off", wait, new Vector3(550, 120));
            TrackBody(tFree, false); TrackBody(tSeat, true);
            // and the view: VRChat's desktop view stays at standing height unless a pose space is entered (as its own
            // sit / lay emotes do); once the mount clip has seated her, the view moves to her animated head
            var mc = Get(rclips, MountClip.rider, notes);
            var ps = tSeat.AddStateMachineBehaviour<VRCAnimatorTemporaryPoseSpace>();
            ps.enterPoseSpace = true; ps.fixedDelay = true; ps.delayTime = mc ? mc.length : 1f;
            var psOut = tFree.AddStateMachineBehaviour<VRCAnimatorTemporaryPoseSpace>();
            psOut.enterPoseSpace = false; psOut.fixedDelay = true; psOut.delayTime = 0;
            tk.defaultState = tFree;
            { var x = T(tFree, tSeat); x.duration = 0; x.AddCondition(C.If, 0, PRide); x.AddCondition(C.Equals, 0, "VRMode"); }
            { var x = T(tSeat, tOff); x.duration = 0; x.AddCondition(C.IfNot, 0, PRide); }
            { var x = T(tOff, tSeat); x.duration = 0; x.AddCondition(C.If, 0, PRide); }
            { var x = T(tOff, tFree, true); x.duration = 0; }
            AssetDatabase.SaveAssets();
            return ac;
        }

        /// Off -> Mount -> Ride (speed tree) <-> abilities; Ride off -> Dismount -> Off. The mount's layer
        /// hides the warclaw in Off (@p hide; its clips show it); the rider's hands the feet to the animation while riding.
        static void BuildRideMachine(AnimatorController ac, AnimatorStateMachine sm, System.Func<string, AnimationClip> clip,
                                     AnimationClip hide, bool mountLayer, System.Action<AnimatorState, string> voiced)
        {
            bool M = mountLayer;
            void Voice(AnimatorState st, string key) { if (M && voiced != null) voiced(st, key); }
            var off = State(sm, "Off", hide, new Vector3(300, 0));     // the rider's: empty, at Action weight 0
            sm.defaultState = off;
            var mountS = State(sm, "Mount", clip(M ? MountClip.mount : MountClip.rider), new Vector3(300, 120)); Voice(mountS, MountClip.mount);
            var ride = State(sm, "Ride", RideTree(ac, clip, M), new Vector3(300, 240));
            // the rider has no dismount clip (2026-11-08, user: "a 1 s exit that puts her in the ground" -- the race's
            // ummunmount_w rides the dive): she lets go and her layer blends out in RiderLetGo s while the warclaw dives
            var dis = M ? State(sm, "Dismount", clip(DismountClip.mount), new Vector3(60, 120)) : off;
            if (M) Voice(dis, DismountClip.mount);
            if (!M)
            {
                // The rider is an Action-layer takeover (VRChat's way to borrow the body, as emotes do): the
                // layer blends in on Mount and back out once the dismount has played. In Base, over the GW2
                // locomotion, its empty Off state held the last pose (WD off) and she never got up.
                Track(off, false); Track(ride, true); Track(mountS, true);
                Takeover(mountS, 1f, 0.2f);
                Takeover(off, 0f, RiderLetGo);
            }

            var t = T(off, mountS); t.AddCondition(C.If, 0, PRide);
            if (M) { var tf = T(off, mountS); tf.AddCondition(C.If, 0, PFollow); }
            // (the warclaw stays out while it follows: dismissed only with neither Ride nor Follow)
            AnimatorStateTransition Gone(AnimatorState a) { var g = T(a, dis); g.AddCondition(C.IfNot, 0, PRide); if (M) g.AddCondition(C.IfNot, 0, PFollow); return g; }
            var e = T(mountS, ride, true);
            Gone(mountS);
            if (M) T(dis, off, true);

            // the ride's hubs: Ride = standing (the tree: idle, turning on the spot), Running and Backing (the tree
            // under way) and GW2's starts and stops between them (the warclaw's transition clips; the rider keeps her
            // seated tree through them). Sideways (a strafe: the forward gaits) goes straight to Running.
            Motion Trans(string n) { if (!M) return ride.motion; var c = clip(n); return c ? (Motion)c : ride.motion; }
            var running = State(sm, "Running", ride.motion, new Vector3(300, 320));
            var backing = State(sm, "Backing", ride.motion, new Vector3(300, 400));
            var start = State(sm, "Start", Trans("umtidlerunf"), new Vector3(500, 320));
            var startBack = State(sm, "Start Back", Trans("umtidlewlkb"), new Vector3(500, 400));
            var stop = State(sm, "Stop", Trans("umtrunfidl"), new Vector3(100, 320));
            var stopBack = State(sm, "Stop Back", Trans("umtwlkbidl"), new Vector3(100, 400));
            var hubs = new[] { ride, running, backing, start, startBack, stop, stopBack };
            foreach (var h in hubs) { if (!M && h != ride) Track(h, true); Gone(h); }
            // forward: GW2's idle->run lunge at a run, a cross-fade into the gait tree at a walk (see RunStart)
            void Forward(AnimatorState from, float lunge)
            {
                { var x = T(from, start); x.duration = lunge; x.AddCondition(C.Greater, Go, "VelocityZ"); x.AddCondition(C.Greater, RunStart, "VelocityMagnitude"); }
                { var x = T(from, running); x.duration = WalkIn; x.AddCondition(C.Greater, Go, "VelocityZ"); x.AddCondition(C.Less, RunStart, "VelocityMagnitude"); }
            }
            Forward(ride, 0.1f);
            { var x = T(ride, startBack); x.duration = 0.1f; x.AddCondition(C.Less, -Go, "VelocityZ"); }
            { var x = T(ride, running); x.duration = 0.2f; x.AddCondition(C.Greater, Go, "VelocityX"); }
            { var x = T(ride, running); x.duration = 0.2f; x.AddCondition(C.Less, -Go, "VelocityX"); }
            { var x = T(start, running); x.duration = 0.2f; x.AddCondition(C.Greater, Gaits[3].speed, "VelocityMagnitude"); }   // flat out already
            { var x = T(start, ride); x.duration = 0.3f; x.AddCondition(C.Less, Halt, "VelocityMagnitude"); }
            { var x = T(start, running, true); x.duration = 0.2f; }
            { var x = T(startBack, ride); x.duration = 0.3f; x.AddCondition(C.Less, Halt, "VelocityMagnitude"); }
            { var x = T(startBack, backing, true); x.duration = 0.2f; }
            // stopping: GW2's run->idle skid from a run, a cross-fade back from a walk (PSpeed: the speed a moment ago)
            { var x = T(running, stop); x.duration = 0.1f; x.AddCondition(C.Less, Halt, "VelocityMagnitude"); x.AddCondition(C.Greater, RunStart, PSpeed); }
            { var x = T(running, ride); x.duration = WalkIn; x.AddCondition(C.Less, Halt, "VelocityMagnitude"); x.AddCondition(C.Less, RunStart, PSpeed); }
            { var x = T(running, backing); x.duration = 0.2f; x.AddCondition(C.Less, -Go, "VelocityZ"); }
            { var x = T(backing, running); x.duration = 0.2f; x.AddCondition(C.Greater, Go, "VelocityZ"); }
            { var x = T(backing, stopBack); x.duration = 0.1f; x.AddCondition(C.Less, Halt, "VelocityMagnitude"); }
            foreach (var s0 in new[] { stop, stopBack })
            {
                Forward(s0, 0.2f);
                { var x = T(s0, startBack); x.duration = 0.2f; x.AddCondition(C.Less, -Go, "VelocityZ"); }
                { var x = T(s0, ride, true); x.duration = 0.15f; }
            }
            // back from a one-shot: under way again if she is moving, standing otherwise
            void BackToHub(AnimatorState from, float exit)
            {
                { var x = T(from, running, true); x.exitTime = exit; x.duration = 0.15f; x.AddCondition(C.Greater, Go, "VelocityMagnitude"); }
                { var x = T(from, ride, true); x.exitTime = exit; x.duration = 0.15f; }
            }
            int k = 0;
            var firstOf = new Dictionary<string, AnimatorState>();
            foreach (var ab in Abilities)
            {
                AnimatorState first = null, prev = null; float prevExit = 1f;
                for (int i = 0; i < ab.mount.Length; i++)
                {
                    // the rider's state lasts as long as the warclaw's clip it pairs with
                    AnimationClip c = clip(M ? ab.mount[i] : ab.rider);
                    var sN = State(sm, ab.state + (ab.mount.Length > 1 ? " " + (i + 1) : ""), c, new Vector3(600, 120 * k + 40 * i)); Voice(sN, ab.mount[i]);
                    float exit = 1f;
                    if (!M && c != null && c.length > 0 && mountLength.TryGetValue(ab.mount[i].Trim(), out float ml)) exit = ml / c.length;
                    if (!M) Track(sN, true);
                    if (prev != null) { var tt = T(prev, sN, true); tt.exitTime = prevExit; }
                    if (first == null) first = sN;
                    prev = sN; prevExit = exit;
                }
                foreach (var h in hubs) { var go = T(h, first); go.AddCondition(C.Equals, ab.value, PAbility); }
                firstOf[ab.state] = first;
                if (M && ab.state == "Pounce")
                {
                    // the point held: pounce, tail swipe, pounce, ... (following at the aim, or ridden, by the left hand)
                    var swC = clip(SwipeClip);
                    if (swC)
                    {
                        var swipe = State(sm, "Tail Swipe", swC, new Vector3(850, 120 * k)); swipe.speed = SwipeSpeed;
                        void Held(AnimatorStateTransition x, bool riding)
                        {
                            x.AddCondition(C.Equals, CmdPounce, PCommand);
                            if (riding) { x.AddCondition(C.Equals, GunGesture, "GestureLeft"); x.AddCondition(C.If, 0, PRide); }
                            else { x.AddCondition(C.Equals, GunGesture, "GestureRight"); x.AddCondition(C.If, 0, PFollow); x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.If, 0, AimParam + "_Hit"); }
                        }
                        foreach (var riding in new[] { false, true })
                        {
                            { var x = T(prev, swipe, true); x.exitTime = prevExit; x.duration = 0.2f; Held(x, riding); }
                            { var x = T(swipe, first, true); x.exitTime = 1; x.duration = 0.15f; Held(x, riding); }
                        }
                        BackToHub(swipe, 1f);
                        Gone(swipe);
                    }
                }
                BackToHub(prev, prevExit);
                Gone(prev);
                k++;
            }

            // resting: the ride tree (idle when still) and, the warclaw's, its fidgets, Stay, petted and alert
            var resting = new List<AnimatorState> { ride };
            if (M)
            {
                // standing still (grounded, not turning): Still 1..StillCount, the idle once each (an exit time past 1
                // fires once only, so a chain counts the loops), any move back to Ride; then one of GW2's fidgets,
                // one after another (PFidget counts round) -- not under a VR rider (her tracked body doesn't move
                // with the saddle; desktop's does, as in GW2) -- or round again
                void Still(AnimatorStateTransition x, bool riding)
                {
                    x.AddCondition(C.Less, 0.1f, "VelocityMagnitude"); x.AddCondition(C.If, 0, "Grounded");
                    x.AddCondition(C.Less, 5f, PTurn); x.AddCondition(C.Greater, -5f, PTurn);
                    if (riding) { x.AddCondition(C.If, 0, PRide); x.AddCondition(C.Equals, 0, "VRMode"); } else x.AddCondition(C.IfNot, 0, PRide);
                }
                var stills = new List<AnimatorState>();
                var idleOnce = clip(Gaits[0].mount);   // looping: an exit time of 1 fires at each loop's end just the same
                for (int i = 0; i < StillCount && idleOnce; i++)
                {
                    var st = State(sm, "Still " + (i + 1), idleOnce, new Vector3(-200, -200 - 40 * i));
                    var from = i == 0 ? ride : stills[i - 1];
                    foreach (var riding in new[] { false, true })
                    {
                        var x = T(from, st, true); x.exitTime = i == 0 ? 0.95f : 1f; x.duration = 0.1f;
                        if (i == 0) Still(x, riding); else if (riding) { x.AddCondition(C.If, 0, PRide); x.AddCondition(C.Equals, 0, "VRMode"); } else x.AddCondition(C.IfNot, 0, PRide);
                    }
                    { var y = T(st, ride); y.duration = 0.2f; y.AddCondition(C.Greater, 0.3f, "VelocityMagnitude"); }
                    { var y = T(st, ride); y.duration = 0.2f; y.AddCondition(C.Greater, 10f, PTurn); }
                    { var y = T(st, ride); y.duration = 0.2f; y.AddCondition(C.Less, -10f, PTurn); }
                    { var y = T(st, ride); y.duration = 0.2f; y.AddCondition(C.IfNot, 0, "Grounded"); }
                    Gone(st); stills.Add(st);
                }
                var fidFrom = stills.Count > 0 ? stills[stills.Count - 1] : ride;
                var fids = new List<AnimatorState>();
                foreach (var n in Fidgets) { var c = clip(n); if (c) { var fs = State(sm, "Fidget " + n, c, new Vector3(-200, 120 + 40 * fids.Count)); Voice(fs, n); fids.Add(fs); } }
                for (int i = 0; i < fids.Count; i++)
                {
                    foreach (var riding in new[] { false, true })
                    {
                        var x = T(fidFrom, fids[i], true); x.exitTime = 1f; x.duration = 0.3f;
                        x.AddCondition(C.Equals, i, PFidget); Still(x, riding);
                    }
                    var d = fids[i].AddStateMachineBehaviour<VRCAvatarParameterDriver>();
                    d.parameters.Add(new VRC.SDKBase.VRC_AvatarParameterDriver.Parameter { type = VRC.SDKBase.VRC_AvatarParameterDriver.ChangeType.Set, name = PFidget, value = (i + 1) % fids.Count });
                    { var y = T(fids[i], ride, true); y.duration = 0.3f; }
                    { var y = T(fids[i], ride); y.duration = 0.2f; y.AddCondition(C.Greater, 0.3f, "VelocityMagnitude"); }
                    Gone(fids[i]);
                }
                if (stills.Count > 0) { var z = T(fidFrom, ride, true); z.exitTime = 1; z.duration = 0.1f; }   // no fidget (VR): round again
                resting.AddRange(stills); resting.AddRange(fids);
                // Stay: lying down on the spot (the Placement layer holds the rig there) until called or ridden
                var stayC = clip(StayClip);
                if (stayC)
                {
                    var stayS = State(sm, "Stay", stayC, new Vector3(600, 120 * k + 40));
                    // from rest AND from under way (2026-11-09, user: told to stay while walking, it kept running on the
                    // spot until she stopped -- the hubs follow HER velocity, and only rest led here)
                    foreach (var r in resting.Concat(hubs.Where(h => h != ride))) { var x = T(r, stayS); x.duration = 0.4f; x.AddCondition(C.If, 0, PStay); x.AddCondition(C.If, 0, PFollow); x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.IfNot, 0, PGuard); }
                    { var x = T(stayS, ride); x.duration = 0.5f; x.AddCondition(C.IfNot, 0, PStay); }
                    { var x = T(stayS, ride); x.duration = 0.5f; x.AddCondition(C.If, 0, PRide); }
                    { var x = T(stayS, ride); x.duration = 0.5f; x.AddCondition(C.If, 0, PGuard); }
                    Gone(stayS);
                    // sent somewhere: it stands guard there (the idle; the ride tree would walk in place to HER velocity)
                    var guard = State(sm, "Guard", clip(Gaits[0].mount), new Vector3(600, 120 * k + 80));
                    foreach (var r in resting.Concat(hubs.Where(h => h != ride))) { var x = T(r, guard); x.duration = 0.3f; x.AddCondition(C.If, 0, PStay); x.AddCondition(C.If, 0, PGuard); x.AddCondition(C.If, 0, PFollow); x.AddCondition(C.IfNot, 0, PRide); }
                    { var x = T(guard, ride); x.duration = 0.3f; x.AddCondition(C.IfNot, 0, PStay); }
                    { var x = T(guard, ride); x.duration = 0.3f; x.AddCondition(C.IfNot, 0, PGuard); }
                    { var x = T(guard, ride); x.duration = 0.3f; x.AddCondition(C.If, 0, PRide); }
                    Gone(guard);
                    resting.Add(stayS); resting.Add(guard);
                }
                // running home (the Placement layer's return / heel glides): GW2's run, from any resting state
                // (GW2's sprint: the runs go at RunSpeed; driving with the pointer still -- no ground to cover -- it stands)
                var runC = clip(Gaits[3].mount);
                if (runC)
                {
                    var runBack = State(sm, "Run Back", runC, new Vector3(-400, 120));
                    foreach (var r in resting) { var x = T(r, runBack); x.duration = 0.15f; x.AddCondition(C.If, 0, PReturning); x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.Greater, RunStop, PDist); x.AddCondition(C.Less, RunMiss, PDist); }
                    { var x = T(runBack, ride); x.duration = 0.25f; x.AddCondition(C.IfNot, 0, PReturning); }
                    { var x = T(runBack, ride); x.duration = 0.25f; x.AddCondition(C.Less, RunStop, PDist); }
                    { var x = T(runBack, ride); x.duration = 0.25f; x.AddCondition(C.Greater, RunMiss, PDist); }
                    { var x = T(runBack, ride); x.duration = 0.25f; x.AddCondition(C.If, 0, PRide); }
                    Gone(runBack);
                }
                // petted (a hand on its head): its Nian stretch; someone near: GW2's alert crouch, held while they stay
                var petC = clip(PetClip); var alertC = clip(AlertClip);
                if (petC)
                {
                    var petS = State(sm, "Petted", petC, new Vector3(-200, 0)); Voice(petS, PetClip);
                    foreach (var r in resting) { var x = T(r, petS); x.duration = 0.3f; x.AddCondition(C.Greater, 0.5f, PPet); x.AddCondition(C.IfNot, 0, PRide); }
                    { var x = T(petS, ride, true); x.duration = 0.3f; }
                    Gone(petS);
                }
                if (alertC)
                {
                    var alertS = State(sm, "Alert", alertC, new Vector3(-200, -80)); Voice(alertS, AlertClip);
                    foreach (var r in resting) { var x = T(r, alertS); x.duration = 0.4f; x.AddCondition(C.Greater, 0.5f, PNear); x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.Less, 0.1f, "VelocityMagnitude"); }
                    { var x = T(alertS, ride); x.duration = 0.4f; x.AddCondition(C.Less, 0.5f, PNear); }
                    { var x = T(alertS, ride); x.duration = 0.3f; x.AddCondition(C.Greater, 0.3f, "VelocityMagnitude"); }
                    { var x = T(alertS, ride); x.duration = 0.3f; x.AddCondition(C.If, 0, PRide); }
                    Gone(alertS);
                }
            }
            // the shots: Pounce / Chain Pull armed (PCommand) and fired by HandGun with the aim on something -- following,
            // the right hand's (the Placement layer glides it onto the aim); riding, the LEFT hand's (the right keeps
            // her weapons), the rider's seated clips along
            foreach (var (cmd, name) in new[] { (CmdPounce, "Pounce"), (CmdChain, "Chain Pull") })
            {
                if (!firstOf.TryGetValue(name, out var target)) continue;
                if (M) foreach (var r in resting)
                {
                    var x = T(r, target); x.duration = 0.1f; x.AddCondition(C.Equals, cmd, PCommand); x.AddCondition(C.Equals, GunGesture, "GestureRight"); x.AddCondition(C.If, 0, PFollow);
                    x.AddCondition(C.IfNot, 0, PRide); x.AddCondition(C.If, 0, AimParam + "_Hit");
                }
                foreach (var r in hubs) { var y = T(r, target); y.duration = 0.1f; y.AddCondition(C.Equals, cmd, PCommand); y.AddCondition(C.Equals, GunGesture, "GestureLeft"); y.AddCondition(C.If, 0, PRide); if (M) y.AddCondition(C.If, 0, AimParam + "_Hit"); }
            }

            // jumps: GW2's leap, fall and landing (see AirClips) -- the warclaw's, in a riding copy (arc taken out) and a
            // free one (the hop); the rider keeps her seated run through the leap and her tree after. Any take-off
            // (Feline Reflexes' bounces too) leaps; walking off a ledge falls; the ground lands it.
            Motion Air(string a, string b, string variant)
            {
                if (!M) return ride.motion;
                var ca = clip(a + variant); var cb = clip(b + variant);
                if (!ca) return ride.motion;
                var t = Tree(ac, a.Trim() + variant, BlendTreeType.Simple1D, "VelocityMagnitude");
                t.AddChild(ca, 0); if (cb) t.AddChild(cb, 2f);
                return t;
            }
            foreach (var variant in M ? new[] { "|ride", "" } : new[] { "" })
            {
                bool riding = variant == "|ride";
                string tag = !M ? "" : riding ? " (riding)" : " (free)";
                int yo = riding ? 0 : 320;
                var leap = State(sm, "Leap" + tag, M ? Air("ummjumpb", "ummjumpb  f", variant) : clip(Abilities[0].rider), new Vector3(60, 300 + yo)); Voice(leap, "ummjumpb" + variant);
                var air = State(sm, "Airborne" + tag, Air("ummfallb04", "ummfallb  f04", variant), new Vector3(60, 380 + yo));
                var fall = State(sm, "Falling" + tag, Air("ummfallb08", "ummfallb  f08", variant), new Vector3(60, 460 + yo));
                Motion landM = ride.motion;
                if (M)
                {
                    var ls = clip("ummlandb   s" + variant);
                    if (ls)
                    {
                        var lt = Tree(ac, "Land" + variant, BlendTreeType.Simple1D, "VelocityMagnitude");
                        lt.AddChild(ls, 0);
                        var lw = clip("ummlandwlk" + variant); if (lw) lt.AddChild(lw, 1.5f);
                        var lf = clip("ummlandb  fs" + variant); if (lf) lt.AddChild(lf, 4f);
                        landM = lt;
                    }
                }
                var land = State(sm, "Land" + tag, landM, new Vector3(60, 540 + yo)); Voice(land, "ummlandb   s" + variant);
                if (!M) foreach (var st in new[] { leap, air, fall, land }) Track(st, true);
                foreach (var h in hubs)
                {
                    var x = T(h, leap); x.duration = 0.05f; x.AddCondition(C.IfNot, 0, "Grounded"); x.AddCondition(C.Greater, JumpSpeed, "VelocityY");
                    var y = T(h, fall); y.duration = 0.2f; y.AddCondition(C.IfNot, 0, "Grounded"); y.AddCondition(C.Less, FallSpeed, "VelocityY");
                    if (M) { x.AddCondition(riding ? C.If : C.IfNot, 0, PRide); y.AddCondition(riding ? C.If : C.IfNot, 0, PRide); }
                }
                { var x = T(leap, air, true); x.exitTime = 1; x.duration = 0.1f; }
                { var x = T(air, fall); x.duration = 0.2f; x.AddCondition(C.Less, FallSpeed, "VelocityY"); }
                { var x = T(fall, leap); x.duration = 0.05f; x.AddCondition(C.Greater, JumpSpeed, "VelocityY"); }
                foreach (var st in new[] { leap, air, fall }) { var x = T(st, land); x.duration = 0.05f; x.AddCondition(C.If, 0, "Grounded"); Gone(st); }
                { var x = T(land, leap); x.duration = 0.05f; x.AddCondition(C.IfNot, 0, "Grounded"); x.AddCondition(C.Greater, JumpSpeed, "VelocityY"); }
                BackToHub(land, 1f);
                Gone(land);
            }
        }

        /// The ride: a directional tree on the local velocity (VelocityX, VelocityZ). Standing, a turn tree on
        /// AngularY (idle, GW2's slow / fast turn on the spot); forward the gaits by speed (the rider's lean into
        /// turns by AngularY; the warclaw's lean is its additive layer); sideways the same gaits (a warclaw
        /// can't strafe: it walks on, leaning); backwards GW2's back walk, faster past BackRun.
        static Motion RideTree(AnimatorController ac, System.Func<string, AnimationClip> clip, bool M)
        {
            string P((string mount, string rider) x) => M ? x.mount : x.rider;
            var turn = Tree(ac, "Turn", BlendTreeType.Simple1D, PTurn);
            void Add1(BlendTree t, string n, float th) { var c = clip(n); if (c) t.AddChild(c, th); }
            Add1(turn, P(TurnL[1]), -TurnFast); Add1(turn, P(TurnL[0]), -TurnSlow);
            Add1(turn, M ? Gaits[0].mount : Gaits[0].rider, 0);
            Add1(turn, P(TurnR[0]), TurnSlow); Add1(turn, P(TurnR[1]), TurnFast);
            Motion Gait(int i)
            {
                var straight = clip(M ? Gaits[i].mount : Gaits[i].rider);
                var ln = Leans[i - 1];
                if (M || ln.riderL == null || !straight) return straight;
                var g = Tree(ac, Gaits[i].rider + " lean", BlendTreeType.Simple1D, PTurn);
                Add1(g, ln.riderL, -LeanFull); g.AddChild(straight, 0); Add1(g, ln.riderR, LeanFull);
                return g;
            }
            var ride = Tree(ac, "Ride", BlendTreeType.FreeformDirectional2D, "VelocityX", "VelocityZ");
            ride.AddChild(turn, Vector2.zero);
            for (int i = 1; i < Gaits.Length; i++)
            {
                var g = Gait(i); if (!g) continue;
                float v = Gaits[i].speed;
                ride.AddChild(g, new Vector2(0, v)); ride.AddChild(g, new Vector2(v, 0)); ride.AddChild(g, new Vector2(-v, 0));
            }
            var back = clip(P(WalkBack));
            if (back)
            {
                ride.AddChild(back, new Vector2(0, -BackWalk));
                ride.AddChild(back, new Vector2(0, -BackRun));
                var ch = ride.children; ch[ch.Length - 1].timeScale = BackRun / BackWalk; ride.children = ch;
            }
            return ride;
        }

        /// PTurn += TurnSmooth * (TurnSign * AngularY - PTurn) every frame: a Direct tree (WD on) mixing
        /// "PTurn as it is" (weight 1 - TurnSmooth) and "the target" (TurnSmooth), each a 1D tree whose
        /// end clips animate PTurn to the range's ends.
        static void AddTurnSmoothing(AnimatorController ac, string path)
        {
            ac.AddParameter(new AnimatorControllerParameter { name = PTurnKeep, type = AnimatorControllerParameterType.Float, defaultFloat = 1 - TurnSmooth });
            ac.AddParameter(new AnimatorControllerParameter { name = PTurnTake, type = AnimatorControllerParameterType.Float, defaultFloat = TurnSmooth });
            if (!ac.parameters.Any(x => x.name == "AngularY")) ac.AddParameter("AngularY", AnimatorControllerParameterType.Float);
            AddSmoothing(ac, path, "Turn", "AngularY", PTurn, TurnRange, TurnSign);
            // the same of the speed (PSpeed: what she was doing a moment before a stop; see RunStart)
            AddSmoothing(ac, path, "Speed", "VelocityMagnitude", PSpeed, SpeedRange, 1);
        }

        /// @p dst += TurnSmooth * (sign * src - dst) every frame (see AddTurnSmoothing), over +-range.
        static void AddSmoothing(AnimatorController ac, string path, string what, string src, string dst, float range, float sign)
        {
            ac.AddParameter(new AnimatorControllerParameter { name = dst, type = AnimatorControllerParameterType.Float, defaultFloat = 0 });
            AnimationClip At(float v) => Const(path, what + " " + v, ("", typeof(Animator), dst, v));
            AnimationClip lo = At(-range), hi = At(range);
            var keep = Tree(ac, what + " Keep", BlendTreeType.Simple1D, dst);
            keep.AddChild(lo, -range); keep.AddChild(hi, range);
            var take = Tree(ac, what + " Take", BlendTreeType.Simple1D, src);
            take.AddChild(sign > 0 ? lo : hi, -range); take.AddChild(sign > 0 ? hi : lo, range);
            var root = Tree(ac, what + " Smoothing", BlendTreeType.Direct, dst);
            root.AddChild(keep); root.AddChild(take);
            var ch = root.children; ch[0].directBlendParameter = PTurnKeep; ch[1].directBlendParameter = PTurnTake; root.children = ch;
            AddLayer(ac, "GW2 Warclaw " + what + " Smoothing", out var tsm);
            var st = State(tsm, "Smooth", root, new Vector3(300, 0));
            st.writeDefaultValues = true;      // a Direct tree's weights must sum, not hold
            tsm.defaultState = st;
        }

        /// The local rotation @p clip keys at @p path (quaternion curves), at t = 0; @p ok false when it has none.
        static Quaternion ClipRot(AnimationClip clip, string path, out bool ok)
        {
            float[] v = new float[4]; string comps = "xyzw"; ok = true;
            for (int i = 0; i < 4; i++)
            {
                var cv = AnimationUtility.GetEditorCurve(clip, EditorCurveBinding.FloatCurve(path, typeof(Transform), "m_LocalRotation." + comps[i]));
                if (cv == null || cv.length == 0) { ok = false; return Quaternion.identity; }
                v[i] = cv.Evaluate(0);
            }
            return new Quaternion(v[0], v[1], v[2], v[3]).normalized;
        }

        static BlendTree Tree(AnimatorController ac, string name, BlendTreeType type, string px, string py = null)
        {
            var t = new BlendTree { name = name, blendType = type, blendParameter = px, blendParameterY = py ?? px, useAutomaticThresholds = false, hideFlags = HideFlags.HideInHierarchy };
            AssetDatabase.AddObjectToAsset(t, ac);
            return t;
        }

        static void Takeover(AnimatorState s, float weight, float seconds)
        {
            var lc = s.AddStateMachineBehaviour<VRCPlayableLayerControl>();
            lc.layer = VRC.SDKBase.VRC_PlayableLayerControl.BlendableLayer.Action;
            lc.goalWeight = weight; lc.blendDuration = seconds;
            // and the rider's own layer inside Action: merged into VRChat's default Action controller it
            // came in at weight 0 (seen in the emulator), standing her on the saddle. VRCFury rewrites the
            // index to wherever the layer lands.
            var ll = s.AddStateMachineBehaviour<VRCAnimatorLayerControl>();
            ll.playable = VRC.SDKBase.VRC_AnimatorLayerControl.BlendableLayer.Action;
            ll.layer = 0; ll.goalWeight = weight; ll.blendDuration = seconds;
        }

        static void TrackBody(AnimatorState s, bool toAnimation)
        {
            var tc = s.AddStateMachineBehaviour<VRCAnimatorTrackingControl>();
            var mode = toAnimation ? VRC.SDKBase.VRC_AnimatorTrackingControl.TrackingType.Animation : VRC.SDKBase.VRC_AnimatorTrackingControl.TrackingType.Tracking;
            tc.trackingHead = tc.trackingHip = tc.trackingLeftHand = tc.trackingRightHand = tc.trackingLeftFoot = tc.trackingRightFoot = mode;
            tc.trackingLeftFingers = tc.trackingRightFingers = tc.trackingEyes = tc.trackingMouth = VRC.SDKBase.VRC_AnimatorTrackingControl.TrackingType.NoChange;
        }

        static void Track(AnimatorState s, bool toAnimation)
        {
            var tc = s.AddStateMachineBehaviour<VRCAnimatorTrackingControl>();
            var mode = toAnimation ? VRC.SDKBase.VRC_AnimatorTrackingControl.TrackingType.Animation : VRC.SDKBase.VRC_AnimatorTrackingControl.TrackingType.Tracking;
            tc.trackingLeftFoot = tc.trackingRightFoot = mode;
            tc.trackingHead = tc.trackingHip = tc.trackingLeftHand = tc.trackingRightHand = tc.trackingLeftFingers = tc.trackingRightFingers =
                tc.trackingEyes = tc.trackingMouth = VRC.SDKBase.VRC_AnimatorTrackingControl.TrackingType.NoChange;
        }

        // --------------------------------------------------------- params, menu

        static VRCExpressionParameters BuildParams()
        {
            string path = OutDir + "/GW2 Warclaw Params.asset";
            var p = AssetDatabase.LoadAssetAtPath<VRCExpressionParameters>(path);
            if (p == null) { p = ScriptableObject.CreateInstance<VRCExpressionParameters>(); AssetDatabase.CreateAsset(p, path); }
            p.parameters = new[]
            {
                new VRCExpressionParameters.Parameter { name = PRide, valueType = VRCExpressionParameters.ValueType.Bool, saved = false, networkSynced = true },
                new VRCExpressionParameters.Parameter { name = PAbility, valueType = VRCExpressionParameters.ValueType.Int, saved = false, networkSynced = true },
                new VRCExpressionParameters.Parameter { name = PStealth, valueType = VRCExpressionParameters.ValueType.Bool, saved = false, networkSynced = true },
                new VRCExpressionParameters.Parameter { name = PAir, valueType = VRCExpressionParameters.ValueType.Bool, saved = false, networkSynced = true },
                new VRCExpressionParameters.Parameter { name = PSaddle, valueType = VRCExpressionParameters.ValueType.Bool, saved = true, networkSynced = true, defaultValue = 1 },
                new VRCExpressionParameters.Parameter { name = PFollow, valueType = VRCExpressionParameters.ValueType.Bool, saved = true, networkSynced = true },
                new VRCExpressionParameters.Parameter { name = PStay, valueType = VRCExpressionParameters.ValueType.Bool, saved = false, networkSynced = true },
                new VRCExpressionParameters.Parameter { name = PCommand, valueType = VRCExpressionParameters.ValueType.Int, saved = true, networkSynced = true },
                new VRCExpressionParameters.Parameter { name = PFollowSide, valueType = VRCExpressionParameters.ValueType.Float, saved = true, networkSynced = true, defaultValue = FollowDefault },
                new VRCExpressionParameters.Parameter { name = PFloor, valueType = VRCExpressionParameters.ValueType.Bool, saved = true, networkSynced = false, defaultValue = 1 },
                new VRCExpressionParameters.Parameter { name = PFx, valueType = VRCExpressionParameters.ValueType.Bool, saved = true, networkSynced = true, defaultValue = 1 },
                // the joystick only steers the wearer's own seat: others see where it carries them
                new VRCExpressionParameters.Parameter { name = PDriveX, valueType = VRCExpressionParameters.ValueType.Float, saved = false, networkSynced = false },
                new VRCExpressionParameters.Parameter { name = PDriveY, valueType = VRCExpressionParameters.ValueType.Float, saved = false, networkSynced = false },
            };
            EditorUtility.SetDirty(p);
            return p;
        }

        static VRCExpressionsMenu BuildMenu()
        {
            string path = OutDir + "/GW2 Warclaw Menu.asset";
            var m = AssetDatabase.LoadAssetAtPath<VRCExpressionsMenu>(path);
            if (m == null) { m = ScriptableObject.CreateInstance<VRCExpressionsMenu>(); AssetDatabase.CreateAsset(m, path); }
            VRCExpressionsMenu.Control Ctl(string name, VRCExpressionsMenu.Control.ControlType type, string param, float value) =>
                new VRCExpressionsMenu.Control { name = name, type = type, parameter = new VRCExpressionsMenu.Control.Parameter { name = param }, value = value };
            // the skills: a submenu (a menu holds 8). Steer is gone from the menu (2026-11-08): it only moved a
            // station seat, and the wearer can't use their own avatar's station; the layer stays for a later vehicle.
            string skillsPath = OutDir + "/GW2 Warclaw Skills Menu.asset";
            var skills = AssetDatabase.LoadAssetAtPath<VRCExpressionsMenu>(skillsPath);
            if (skills == null) { skills = ScriptableObject.CreateInstance<VRCExpressionsMenu>(); AssetDatabase.CreateAsset(skills, skillsPath); }
            skills.controls = new List<VRCExpressionsMenu.Control>
            {
                Ctl("Dash", VRCExpressionsMenu.Control.ControlType.Button, PAbility, 1),
                Ctl("Pounce", VRCExpressionsMenu.Control.ControlType.Button, PAbility, 2),
                Ctl("Chain Pull", VRCExpressionsMenu.Control.ControlType.Button, PAbility, 3),
                Ctl("Dig", VRCExpressionsMenu.Control.ControlType.Button, PAbility, 4),
            };
            EditorUtility.SetDirty(skills);
            // the commands: arm one, then aim (Fingerpoint) and fire (HandGun) -- see PCommand
            VRCExpressionsMenu Sub(string file)
            {
                string sp = OutDir + "/GW2 Warclaw " + file + " Menu.asset";
                var sub = AssetDatabase.LoadAssetAtPath<VRCExpressionsMenu>(sp);
                if (sub == null) { sub = ScriptableObject.CreateInstance<VRCExpressionsMenu>(); AssetDatabase.CreateAsset(sub, sp); }
                return sub;
            }
            var cmds = Sub("Command");
            cmds.controls = new List<VRCExpressionsMenu.Control>
            {
                Ctl("Chain Pull", VRCExpressionsMenu.Control.ControlType.Toggle, PCommand, CmdChain),
                Ctl("Pounce", VRCExpressionsMenu.Control.ControlType.Toggle, PCommand, CmdPounce),
                Ctl("Go There", VRCExpressionsMenu.Control.ControlType.Toggle, PCommand, CmdGo),
                Ctl("Drive", VRCExpressionsMenu.Control.ControlType.Toggle, PCommand, CmdDrive),
            };
            EditorUtility.SetDirty(cmds);
            var settings = Sub("Settings");
            settings.controls = new List<VRCExpressionsMenu.Control>
            {
                new VRCExpressionsMenu.Control { name = "Follow Side", type = VRCExpressionsMenu.Control.ControlType.RadialPuppet,
                    subParameters = new[] { new VRCExpressionsMenu.Control.Parameter { name = PFollowSide } } },
                Ctl("VR Floor", VRCExpressionsMenu.Control.ControlType.Toggle, PFloor, 1),
                Ctl("Mount FX", VRCExpressionsMenu.Control.ControlType.Toggle, PFx, 1),
                Ctl("Saddle", VRCExpressionsMenu.Control.ControlType.Toggle, PSaddle, 1),
            };
            EditorUtility.SetDirty(settings);
            m.controls = new List<VRCExpressionsMenu.Control>
            {
                Ctl("Ride", VRCExpressionsMenu.Control.ControlType.Toggle, PRide, 1),
                Ctl("Follow", VRCExpressionsMenu.Control.ControlType.Toggle, PFollow, 1),
                Ctl("Stay", VRCExpressionsMenu.Control.ControlType.Toggle, PStay, 1),
                Ctl("Stealth", VRCExpressionsMenu.Control.ControlType.Toggle, PStealth, 1),
                new VRCExpressionsMenu.Control { name = "Command", type = VRCExpressionsMenu.Control.ControlType.SubMenu, subMenu = cmds },
                new VRCExpressionsMenu.Control { name = "Skills", type = VRCExpressionsMenu.Control.ControlType.SubMenu, subMenu = skills },
                new VRCExpressionsMenu.Control { name = "Settings", type = VRCExpressionsMenu.Control.ControlType.SubMenu, subMenu = settings },
            };
            EditorUtility.SetDirty(m);
            return m;
        }

        // ------------------------------------------------------------- helpers

        static AnimatorController Fresh(string path)
        {
            AssetDatabase.DeleteAsset(path);
            var ac = AnimatorController.CreateAnimatorControllerAtPath(path);
            var l = ac.layers; l[0].defaultWeight = 1; ac.layers = l;
            return ac;
        }

        static void AddLayer(AnimatorController ac, string name, out AnimatorStateMachine sm)
        {
            sm = new AnimatorStateMachine { name = name, hideFlags = HideFlags.HideInHierarchy };
            AssetDatabase.AddObjectToAsset(sm, ac);
            ac.AddLayer(new AnimatorControllerLayer { name = name, defaultWeight = 1, stateMachine = sm });
        }

        static AnimationClip Const(string asset, string name, params (string path, System.Type type, string prop, float v)[] curves) =>
            ConstLen(asset, name, 1f / 60, curves);

        static AnimationClip ConstLen(string asset, string name, float len, params (string path, System.Type type, string prop, float v)[] curves)
        {
            var c = new AnimationClip { name = name };
            foreach (var (p, t, prop, v) in curves)
                AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(p, t, prop), AnimationCurve.Constant(0, len, v));
            AssetDatabase.AddObjectToAsset(c, asset);
            return c;
        }

        /// 0 until @p at, then @p v (constant tangents); @p before until then
        static AnimationCurve Step(float at, float v, float len, float before = 0)
        {
            var c = new AnimationCurve(new Keyframe(0, before), new Keyframe(Mathf.Max(at - 1f / 60, 0), before), new Keyframe(at, v), new Keyframe(len, v));
            for (int i = 0; i < c.length; i++) { AnimationUtility.SetKeyLeftTangentMode(c, i, AnimationUtility.TangentMode.Constant); AnimationUtility.SetKeyRightTangentMode(c, i, AnimationUtility.TangentMode.Constant); }
            return c;
        }
        /// @p a until @p t0, a straight run to @p b by @p t1, @p b to the end
        static AnimationCurve Slide(float t0, float t1, float len, float a, float b) =>
            new AnimationCurve(new Keyframe(0, a, 0, 0), new Keyframe(t0, a, 0, (b - a) / (t1 - t0)), new Keyframe(t1, b, (b - a) / (t1 - t0), 0), new Keyframe(len, b, 0, 0));
        static AnimationCurve Inverse(AnimationCurve c, float len)
        {
            var o = new AnimationCurve();
            for (int i = 0; i <= 60; i++) { float t = len * i / 60; o.AddKey(t, 1 - c.Evaluate(t)); }
            return o;
        }

        /// The chain strip: two crossed ribbons from z 0 (bone 0, the attach) to z 1 (bone 1, the far bone), both faces.
        static Mesh ChainMesh()
        {
            string path = OutDir + "/GW2 Chain.asset";
            var old = AssetDatabase.LoadAssetAtPath<Mesh>(path); if (old != null) return old;
            const int N = 48; const float W = 0.07f;
            var verts = new List<Vector3>(); var uvs = new List<Vector2>(); var bw = new List<BoneWeight>(); var tris = new List<int>();
            foreach (var (side, off) in new[] { (Vector3.right, 0f), (Vector3.up, 0.5f) })
            {
                int b = verts.Count;
                for (int i = 0; i <= N; i++)
                {
                    float z = (float)i / N;
                    verts.Add(side * -W / 2 + Vector3.forward * z); verts.Add(side * W / 2 + Vector3.forward * z);
                    uvs.Add(new Vector2(off, 0)); uvs.Add(new Vector2(off, 1));
                    var w = new BoneWeight { boneIndex0 = 0, weight0 = 1 - z, boneIndex1 = 1, weight1 = z };
                    bw.Add(w); bw.Add(w);
                    if (i > 0) { int k = b + 2 * i; tris.AddRange(new[] { k - 2, k - 1, k, k - 1, k + 1, k }); }
                }
            }
            var m = new Mesh { name = "GW2 Chain" };
            m.SetVertices(verts); m.SetUVs(0, uvs); m.boneWeights = bw.ToArray(); m.SetTriangles(tris, 0);
            m.bindposes = new[] { Matrix4x4.identity, Matrix4x4.TRS(Vector3.forward, Quaternion.identity, Vector3.one).inverse };
            m.RecalculateNormals(); m.RecalculateBounds();
            AssetDatabase.CreateAsset(m, path);
            return m;
        }

        /// Dark iron links on the GW2 Chain shader; the link drawn here (a ring, lit from above) when no texture is there yet.
        static Material ChainMaterial(List<string> notes)
        {
            string texPath = OutDir + "/GW2 Chain Link.png", matPath = OutDir + "/GW2 Chain.mat";
            if (!File.Exists(texPath))
            {
                const int W = 128, H = 32;
                var tex = new Texture2D(W, H, TextureFormat.RGBA32, false);
                for (int y = 0; y < H; y++)
                    for (int x = 0; x < W; x++)
                    {
                        float ex = (x - W / 2f) / (W * 0.46f), ey = (y - H / 2f) / (H * 0.42f);
                        float d = ex * ex + ey * ey;                         // 1 = the ring's outer edge
                        bool ring = d <= 1f && d >= 0.42f;
                        float shade = 0.28f + 0.22f * Mathf.Clamp01((y - H * 0.3f) / (H * 0.7f)) + (d > 0.85f ? -0.08f : 0f);
                        tex.SetPixel(x, y, ring ? new Color(shade, shade * 0.95f, shade * 0.9f, 1) : new Color(0, 0, 0, 0));
                    }
                tex.Apply();
                File.WriteAllBytes(texPath, tex.EncodeToPNG());
                AssetDatabase.ImportAsset(texPath);
                if (AssetImporter.GetAtPath(texPath) is TextureImporter ti) { ti.alphaIsTransparency = true; ti.wrapMode = TextureWrapMode.Repeat; ti.mipmapEnabled = true; ti.SaveAndReimport(); }
            }
            var mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            var shader = Shader.Find("Castlemist/GW2 Chain");
            if (shader == null) { notes.Add("no Castlemist/GW2 Chain shader: the chain is unlit default"); shader = Shader.Find("Unlit/Transparent Cutout"); }
            if (mat == null) { mat = new Material(shader); AssetDatabase.CreateAsset(mat, matPath); }
            mat.shader = shader;
            mat.SetTexture("_MainTex", AssetDatabase.LoadAssetAtPath<Texture2D>(texPath));
            if (mat.HasProperty("_Link")) mat.SetFloat("_Link", 0.22f);
            if (mat.HasProperty("_Emission")) mat.SetColor("_Emission", new Color(0.25f, 0.08f, 0.01f, 1));   // a little of the lava
            EditorUtility.SetDirty(mat);
            return mat;
        }

        /// The reticle: a ring, a dot and four ticks (drawn here), on the GW2 Reticle shader (camera-facing, over everything).
        static Material ReticleMaterial(int cmd, List<string> notes)
        {
            string texPath = OutDir + "/GW2 Reticle.png", matPath = OutDir + "/GW2 Reticle " + (cmd + 1) + ".mat";
            if (!File.Exists(texPath))
            {
                const int N = 128;
                var tex = new Texture2D(N, N, TextureFormat.RGBA32, false);
                for (int y = 0; y < N; y++)
                    for (int x = 0; x < N; x++)
                    {
                        float ex = (x + 0.5f - N / 2f) / (N / 2f), ey = (y + 0.5f - N / 2f) / (N / 2f);
                        float r = Mathf.Sqrt(ex * ex + ey * ey);
                        float ring = 1 - Mathf.Clamp01((Mathf.Abs(r - 0.82f) - 0.05f) / 0.03f);     // a ring at 0.82, soft edges
                        float dot = 1 - Mathf.Clamp01((r - 0.08f) / 0.03f);
                        bool onAxis = Mathf.Abs(ex) < 0.035f || Mathf.Abs(ey) < 0.035f;
                        float tick = onAxis && r > 0.5f && r < 0.72f ? 1 : 0;
                        float a = Mathf.Max(ring, Mathf.Max(dot, tick));
                        tex.SetPixel(x, y, new Color(1, 1, 1, a));
                    }
                tex.Apply();
                File.WriteAllBytes(texPath, tex.EncodeToPNG());
                AssetDatabase.ImportAsset(texPath);
                if (AssetImporter.GetAtPath(texPath) is TextureImporter ti) { ti.alphaIsTransparency = true; ti.wrapMode = TextureWrapMode.Clamp; ti.mipmapEnabled = true; ti.SaveAndReimport(); }
            }
            var mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            var shader = Shader.Find(ReticleShader);
            if (shader == null) { notes.Add("no " + ReticleShader + " shader: the reticle is a flat unlit quad"); shader = Shader.Find("Unlit/Transparent"); }
            if (mat == null) { mat = new Material(shader); AssetDatabase.CreateAsset(mat, matPath); }
            mat.shader = shader;
            string aimTex = AssetDatabase.GUIDToAssetPath(AimTextureGuid);
            var tex2 = !string.IsNullOrEmpty(aimTex) ? AssetDatabase.LoadAssetAtPath<Texture2D>(aimTex) : null;
            if (tex2 == null && cmd == 0) notes.Add("no Aim_01 ground ring texture: the reticle is the drawn ring");
            mat.SetTexture("_MainTex", tex2 != null ? tex2 : AssetDatabase.LoadAssetAtPath<Texture2D>(texPath));
            var col = CmdColors[cmd]; col.a = 0.85f; mat.SetColor("_Color", col);
            EditorUtility.SetDirty(mat);
            return mat;
        }

        static Material BeamMaterial(List<string> notes)
        {
            string matPath = OutDir + "/GW2 Beam.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            var shader = Shader.Find(BeamShader);
            if (shader == null) { notes.Add("no " + BeamShader + " shader: the aim beam is unlit default"); shader = Shader.Find("Unlit/Color"); }
            if (mat == null) { mat = new Material(shader); AssetDatabase.CreateAsset(mat, matPath); }
            mat.shader = shader;
            if (mat.HasProperty("_Color")) mat.SetColor("_Color", new Color(1, 0.8f, 0.45f, 0.9f));
            EditorUtility.SetDirty(mat);
            return mat;
        }

        /// Unity constraints under @p under become VRChat constraints (the SDK's converter; it counts Unity's as one
        /// serial chain in "constraint depth"). Idempotent.
        public static void ConvertUnityConstraints(GameObject under, VRCAvatarDescriptor avatar, List<string> notes)
        {
            var ucs = under.GetComponentsInChildren<Component>(true).OfType<UnityEngine.Animations.IConstraint>().ToArray();
            if (ucs.Length == 0) return;
            bool issues = VRC.SDK3.Avatars.AvatarDynamicsSetup.DoConvertUnityConstraints(ucs, avatar, false);
            notes.Add(ucs.Length + " Unity constraints converted to VRChat constraints" + (issues ? " (see the console)" : ""));
        }

        [MenuItem("Castlemist/Avatar/Convert Unity Constraints Under Selection")]
        static void ConvertSelected()
        {
            var go = Selection.activeGameObject;
            var avatar = go ? go.GetComponentInParent<VRCAvatarDescriptor>(true) : null;
            if (avatar == null) { EditorUtility.DisplayDialog("Convert Unity Constraints", "Select an object under an avatar (VRC Avatar Descriptor).", "OK"); return; }
            var notes = new List<string>();
            ConvertUnityConstraints(go, avatar, notes);
            Debug.Log("Convert Unity Constraints under " + go.name + ": " + (notes.Count > 0 ? string.Join("; ", notes) : "none found"));
            EditorUtility.SetDirty(go); UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(go.scene);
        }

        static Transform Child(Transform parent, string name)
        {
            var t = new GameObject(name).transform;
            t.SetParent(parent, false);
            return t;
        }

        static AnimatorState State(AnimatorStateMachine sm, string name, Motion m, Vector3 at)
        {
            var s = sm.AddState(name, at);
            s.motion = m; s.writeDefaultValues = false;
            return s;
        }

        static AnimatorStateTransition T(AnimatorState a, AnimatorState b, bool exit = false)
        {
            var t = a.AddTransition(b);
            t.hasExitTime = exit; t.exitTime = exit ? 1 : 0;
            t.hasFixedDuration = true; t.duration = exit ? 0.15f : 0.1f;
            return t;
        }
    }
}
#endif
