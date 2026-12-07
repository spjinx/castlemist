// castlemist avatar: a glider that really glides (2026-11-06). Castlemist > Avatar > Add GW2 Glider
// to Selected Avatar, with an avatar (VRCAvatarDescriptor) selected in the scene. Needs VRCFury.
//
// VRChat avatars cannot change gravity, so the glide is a floor: GoGoLoco's flight trick (a
// VRCStation, immobilise-for-vehicle and seated, whose box collider is made solid by animation, so
// the wearer stands on it). Here the floor follows you sideways but sinks at SinkRate m/s from the
// height the glide opened at: you walk forward on it with your normal controls while it drops, and
// once it sinks below the real ground the ground catches you.
//
// "GW2 Glider" under the avatar root (scaled to world metres, so one set of clips serves any avatar):
//   Pin           VRC Parent Constraint on the avatar root; FreezeToWorld holds it where the glide opened
//     Sink        its local Y animated down at SinkRate (the descent)
//       Floor     VRC Position Constraint on the avatar root, X and Z only (follows you sideways, its
//                 height from Sink); VRCStation + BoxCollider, solid only while gliding
//   Ground Ray    VRCRaycast straight down from RayUp above the feet, RayLength long, worlds only:
//                 GW2Glider/Ground_Hit is true when real ground is within RayLength - RayUp below the feet
//
// FX layer "GW2 Glider" (local only: the floor matters to the wearer alone):
//   Off    -> Glide   GW2Move = 18 (the GW2 locomotion's Glide toggle), IsLocal, and not on the ground
//   Glide  -> Off     the toggle is turned off: the floor goes and you fall
//   Glide  -> Land    real ground under the feet: the floor goes, GW2Move is set back to 0 (the base
//                     layer plays GW2's landing), then Off
// GW2Move is the locomotion's synced Int, so others see the glide animation; nothing new is synced.
#if CASTLEMIST_VRC_AVATARS && CASTLEMIST_VRCFURY
using System.IO;
using System.Linq;
using com.vrcfury.api;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using VRC.SDK3.Avatars.Components;
using VRC.SDK3.Dynamics.Constraint.Components;
using VRC.Dynamics;
using C = UnityEditor.Animations.AnimatorConditionMode;

namespace Castlemist.Avatar
{
    public static class GW2Glider
    {
        public const string RootName = "GW2 Glider";
        public const string GroundParam = "GW2Glider/Ground";   // the raycast's parameter (+ _Hit, _Ratio, _Distance)
        const string HitParam = GroundParam + "_Hit";
        const int GlideValue = 18;          // GW2Animator.Moves: Glide
        public const float SinkRate = 2.0f; // m/s down while gliding
        const float Span = 120f;            // s: the sink clip's length (a 240 m glide at 2 m/s)
        const float FloorSize = 4f;         // m: the floor's width and depth
        const float FloorThick = 0.1f;
        const float RayUp = 0.3f;           // m: the ray starts this far above the feet...
        const float RayLength = 0.55f;      // ...and reaches 0.25 m below them
        const string OutDir = "Assets/CastlemistAvatar/Generated/GW2 Glider";

        [MenuItem("Castlemist/Avatar/Add GW2 Glider to Selected Avatar")]
        static void AddToSelected()
        {
            var avatar = Selection.activeGameObject ? Selection.activeGameObject.GetComponentInParent<VRCAvatarDescriptor>(true) : null;
            if (avatar == null) { EditorUtility.DisplayDialog("GW2 Glider", "Select an avatar (VRC Avatar Descriptor) in the scene.", "OK"); return; }
            Debug.Log(Build(avatar));
        }

        /// Builds (or rebuilds in place) the glider on @p avatar. Returns a report.
        public static string Build(VRCAvatarDescriptor avatar)
        {
            Transform av = avatar.transform;
            Transform old = av.Find(RootName);
            if (old != null) Undo.DestroyObjectImmediate(old.gameObject);

            var root = new GameObject(RootName).transform;
            Undo.RegisterCreatedObjectUndo(root.gameObject, "GW2 Glider");
            root.SetParent(av, false);
            Vector3 s = av.lossyScale;
            root.localScale = new Vector3(1 / s.x, 1 / s.y, 1 / s.z);   // children in world metres

            Transform pin = Child(root, "Pin");
            var pc = pin.gameObject.AddComponent<VRCParentConstraint>();
            pc.Sources.Add(new VRCConstraintSource { SourceTransform = av, Weight = 1 });
            pc.IsActive = true; pc.Locked = true;

            Transform sink = Child(pin, "Sink");
            Transform floor = Child(sink, "Floor");
            var fc = floor.gameObject.AddComponent<VRCPositionConstraint>();
            fc.Sources.Add(new VRCConstraintSource { SourceTransform = av, Weight = 1 });
            fc.AffectsPositionX = true; fc.AffectsPositionY = false; fc.AffectsPositionZ = true;
            fc.IsActive = true; fc.Locked = true;
            var box = floor.gameObject.AddComponent<BoxCollider>();
            box.size = new Vector3(FloorSize, FloorThick, FloorSize);
            box.center = new Vector3(0, -FloorThick / 2, 0);   // the top face at the feet
            box.isTrigger = true; box.enabled = false;
            var st = floor.gameObject.AddComponent<VRCStation>();
            st.PlayerMobility = VRC.SDKBase.VRCStation.Mobility.Immobilize;
            // GoGoLoco's fly README: the collider's object must be on PlayerLocal, or the wearer's own
            // player passes straight through it (it did: VR stayed on the ground inside the warclaw)
            int playerLocal = LayerMask.NameToLayer("PlayerLocal");
            if (playerLocal >= 0) floor.gameObject.layer = playerLocal;
            st.seated = true; st.canUseStationFromStation = false; st.disableStationExit = false;
            st.stationEnterPlayerLocation = Child(floor, "Enter");
            st.stationExitPlayerLocation = Child(floor, "Exit");

            Transform ray = Child(root, "Ground Ray");
            ray.localPosition = new Vector3(0, RayUp, 0);
            var rc = ray.gameObject.AddComponent<VRCRaycast>();
            rc.RaycastDirection = Vector3.down;
            rc.Distance = RayLength;
            rc.ApplyTransformScale = false;
            rc.RaycastCollisionMode = VRCRaycast.CollisionMode.HitWorlds;
            rc.Parameter = GroundParam;

            AnimatorController ctrl = BuildController();
            foreach (var mb in root.GetComponents<MonoBehaviour>())
                if (mb != null && mb.GetType().Name == "VRCFury") Object.DestroyImmediate(mb);
            var fury = FuryComponents.CreateFullController(root.gameObject);
            fury.AddController(ctrl);
            fury.AddGlobalParam("GW2Move");
            fury.AddGlobalParam("GW2Glider/*");

            EditorUtility.SetDirty(avatar.gameObject);
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(avatar.gameObject.scene);
            return "GW2 Glider on " + avatar.name + ": sinks " + SinkRate + " m/s, " + FloorSize + " m floor, lands within " +
                   (RayLength - RayUp).ToString("0.00") + " m of the ground; opens on GW2Move " + GlideValue + " (no new synced bits)";
        }

        static Transform Child(Transform parent, string name)
        {
            var t = new GameObject(name).transform;
            t.SetParent(parent, false);
            return t;
        }

        static AnimatorController BuildController()
        {
            Directory.CreateDirectory(OutDir);
            AssetDatabase.Refresh();
            string path = OutDir + "/GW2 Glider FX.controller";
            AssetDatabase.DeleteAsset(path);
            var ac = AnimatorController.CreateAnimatorControllerAtPath(path);
            ac.RemoveLayer(0);
            ac.AddLayer("GW2 Glider");
            var layers = ac.layers; layers[0].defaultWeight = 1; ac.layers = layers;
            ac.AddParameter("IsLocal", AnimatorControllerParameterType.Bool);
            ac.AddParameter("GW2Move", AnimatorControllerParameterType.Int);
            ac.AddParameter(HitParam, AnimatorControllerParameterType.Bool);

            AnimationClip off = Clip(path, "Off", false), glide = Clip(path, "Glide", true);
            var sm = ac.layers[0].stateMachine;
            AnimatorState sOff = State(sm, "Off", off, new Vector3(300, 0));
            AnimatorState sGlide = State(sm, "Glide", glide, new Vector3(300, 100));
            AnimatorState sLand = State(sm, "Land", off, new Vector3(550, 100));
            sm.defaultState = sOff;

            var t = T(sOff, sGlide);
            t.AddCondition(C.If, 0, "IsLocal"); t.AddCondition(C.Equals, GlideValue, "GW2Move"); t.AddCondition(C.IfNot, 0, HitParam);
            T(sGlide, sOff).AddCondition(C.NotEqual, GlideValue, "GW2Move");
            T(sGlide, sLand).AddCondition(C.If, 0, HitParam);
            var drv = sLand.AddStateMachineBehaviour<VRCAvatarParameterDriver>();
            drv.localOnly = true;
            drv.parameters.Add(new VRC.SDKBase.VRC_AvatarParameterDriver.Parameter
                { type = VRC.SDKBase.VRC_AvatarParameterDriver.ChangeType.Set, name = "GW2Move", value = 0 });
            T(sLand, sOff).AddCondition(C.NotEqual, GlideValue, "GW2Move");
            AssetDatabase.SaveAssets();
            return ac;
        }

        static AnimatorState State(AnimatorStateMachine sm, string name, Motion m, Vector3 at)
        {
            var s = sm.AddState(name, at);
            s.motion = m; s.writeDefaultValues = false;
            return s;
        }

        static AnimatorStateTransition T(AnimatorState a, AnimatorState b)
        {
            var t = a.AddTransition(b);
            t.hasExitTime = false; t.hasFixedDuration = true; t.duration = 0;
            return t;
        }

        // Off: floor gone, pin following, sink at 0. Glide: pin frozen in the world, floor solid, sinking.
        static AnimationClip Clip(string controllerPath, string name, bool on)
        {
            var c = new AnimationClip { name = name };
            void Const(string p, System.Type type, string prop, float v) =>
                AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(p, type, prop), AnimationCurve.Constant(0, on ? Span : 0, v));
            Const("Pin", typeof(VRCParentConstraint), "FreezeToWorld", on ? 1 : 0);
            Const("Pin/Sink/Floor", typeof(BoxCollider), "m_Enabled", on ? 1 : 0);
            Const("Pin/Sink/Floor", typeof(BoxCollider), "m_IsTrigger", on ? 0 : 1);
            Const("Pin/Sink", typeof(Transform), "m_LocalPosition.x", 0);
            Const("Pin/Sink", typeof(Transform), "m_LocalPosition.z", 0);
            AnimationCurve y = on ? AnimationCurve.Linear(0, 0, Span, -SinkRate * Span) : AnimationCurve.Constant(0, 0, 0);
            AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve("Pin/Sink", typeof(Transform), "m_LocalPosition.y"), y);
            AssetDatabase.AddObjectToAsset(c, controllerPath);
            return c;
        }
    }
}
#endif
