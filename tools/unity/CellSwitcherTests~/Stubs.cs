using System.Reflection;

namespace UnityEngine
{
    public class HeaderAttribute : Attribute { public HeaderAttribute(string value){} }
    public class Material { public int Writes;public void SetColor(string key,Color value){Writes++;}public void SetFloat(string key,float value){Writes++;} }
    public struct Color {public float r,g,b,a;public Color(float r,float g,float b,float a=1){this.r=r;this.g=g;this.b=b;this.a=a;}public static Color Lerp(Color x,Color y,float t)=>new(x.r+(y.r-x.r)*t,x.g+(y.g-x.g)*t,x.b+(y.b-x.b)*t,x.a+(y.a-x.a)*t);}
    public class Transform {public Vector3 position;}

    public struct Vector2 { public float x,y; public Vector2(float x,float y) {this.x=x;this.y=y;} }
    public struct Vector3 { public float x,y,z; public Vector3(float x,float y,float z) {this.x=x;this.y=y;this.z=z;} }
    public struct Bounds {public Vector3 min,max;}
    public static class Time { public static float time; }
    public static class Mathf
    {
        public static int Clamp(int v,int min,int max)=>Math.Clamp(v,min,max);
        public static float Clamp(float v,float min,float max)=>Math.Clamp(v,min,max);
        public static float Clamp01(float v)=>Math.Clamp(v,0f,1f);
        public static float Min(float a,float b)=>Math.Min(a,b);
        public static float Pow(float a,float b)=>(float)Math.Pow(a,b);
        public static float Log(float value)=>(float)Math.Log(value);
        public static float Lerp(float a,float b,float t)=>a+(b-a)*t;
        public static int RoundToInt(float value)=>(int)Math.Round(value);
        public static float Max(float a,float b)=>Math.Max(a,b);
        public static int Max(int a,int b)=>Math.Max(a,b);
        public static int Min(int a,int b)=>Math.Min(a,b);
        public static int FloorToInt(float value)=>(int)Math.Floor(value);
    }
    public static class Mutations
    {
        public static int Count;
        public static List<string> Log=new();
        public static void Record(string value) {++Count;Log.Add(value);}
    }
    public class GameObject
    {
        public string name; public bool activeSelf=true;
        public void SetActive(bool value) {activeSelf=value;Mutations.Record(name+"="+value);}
    }
    public class Renderer
    {
        public Bounds bounds;
        public GameObject gameObject=new(); public Material material=new(); public Transform transform=new();
        bool forced;
        public bool forceRenderingOff {get=>forced;set{forced=value;Mutations.Record(name+".force="+value);}}
        public string name; bool state=true;
        public bool enabled {get=>state;set {state=value;Mutations.Record(name+"="+value);}}
    }
    public class Canvas { public bool enabled=true; }
    public class CanvasGroup { public float alpha=1f; }
    public class LODGroup { public string name; bool state=true; public bool enabled { get=>state; set { state=value;Mutations.Record(name+"="+value); } } }
    public class Animator
    {
        public string name; bool state=true;
        public bool enabled {get=>state;set {state=value;Mutations.Record(name+"="+value);}}
    }
}
namespace UdonSharp
{
    public enum BehaviourSyncMode {None,Manual}
    public class UdonSyncedAttribute:Attribute {}
    public class UdonBehaviourSyncModeAttribute : Attribute {public UdonBehaviourSyncModeAttribute(BehaviourSyncMode mode) {}}
    public class UdonSharpBehaviour
    {
        public UnityEngine.GameObject gameObject=new();public int SerializationRequests;
        public void RequestSerialization(){SerializationRequests++;}
        public virtual void PostLateUpdate(){}
        public virtual void OnDeserialization(){}
        public virtual void OnPlayerJoined(VRC.SDKBase.VRCPlayerApi player){}
        public virtual void OnPlayerRestored(VRC.SDKBase.VRCPlayerApi player) {}
        public void SendCustomEventDelayedSeconds(string name,float seconds)=>TestClock.Schedule(this,name,Math.Max(1,(int)Math.Ceiling(seconds/TestClock.Delta)));
        public void SendCustomEventDelayedFrames(string name,int frames)=>TestClock.Schedule(this,name,Math.Max(1,frames));
    }
    public static class TestClock
    {
        public static int Frame;
        public static float Delta=1f/90f;
        static readonly List<(object target,string method,int due)> events=new();
        public static void Reset(float delta=1f/90f) {Frame=0;Delta=delta;events.Clear();UnityEngine.Time.time=0;}
        public static void Schedule(object target,string method,int delay)=>events.Add((target,method,Frame+delay));
        public static int WorkerEvents=>events.Count(e=>e.method=="_ProcessTransitions");
        public static void Start(object target)=>target.GetType().GetMethod("Start",BindingFlags.NonPublic|BindingFlags.Instance).Invoke(target,null);
        public static void Step()
        {
            ++Frame;UnityEngine.Time.time=Frame*Delta;
            UnityEngine.Mutations.Count=0;UnityEngine.Mutations.Log.Clear();
            var due=events.Where(e=>e.due<=Frame).ToArray();
            events.RemoveAll(e=>e.due<=Frame);
            foreach(var e in due)e.target.GetType().GetMethod(e.method).Invoke(e.target,null);
        }
    }
}
namespace VRC.SDKBase
{
    public static class Networking {public static VRCPlayerApi LocalPlayer;public static bool IsOwner(UnityEngine.GameObject go)=>true;public static void SetOwner(VRCPlayerApi p,UnityEngine.GameObject go){} }
    public static class Utilities {public static bool IsValid(object value)=>value!=null;}
    public class VRCPlayerApi
    {
        public bool isLocal=true,isInstanceOwner=true,isMaster=true;
        public enum TrackingDataType {Head}
        public struct TrackingData {public UnityEngine.Vector3 position;}
        public UnityEngine.Vector3 position;
        public TrackingData GetTrackingData(TrackingDataType type)=>new TrackingData{position=position};
    }
}
namespace UnityEngine.UI { public class Text { public string text; } public class Slider { public float value; } public class Image { public UnityEngine.Color color; } public class RectMask2D { public bool enabled=true; } }
namespace VRC.Udon {
    public class UdonBehaviour {
        public bool enabled=true;
        public Dictionary<string,object> Variables=new();
        public void SetProgramVariable(string name,object value)=>Variables[name]=value;
    }
}
namespace VRC.SDK3.Persistence {
    public static class PlayerData {
        public static Dictionary<string,int> Values=new();
        public static Dictionary<string,float> Floats=new();
        public static void SetFloat(string key,float value)=>Floats[key]=value;
        public static bool TryGetFloat(VRC.SDKBase.VRCPlayerApi player,string key,out float value)=>Floats.TryGetValue(key,out value);
        public static void SetInt(string key,int value)=>Values[key]=value;
        public static bool TryGetInt(VRC.SDKBase.VRCPlayerApi player,string key,out int value)=>Values.TryGetValue(key,out value);
    }
}

namespace VRC.SDK3.Rendering {
    public static class VRCCameraSettings { public static CameraSettings ScreenCamera=new(); public class CameraSettings {public float FarClipPlane=9000f;} }
    public static class VRCQualitySettings {public static float ShadowDistance; public static void SetShadowDistance(float a,float b,float c,float d)=>ShadowDistance=a;}
}

