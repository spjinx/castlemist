using System.Reflection;
using Castlemist;
using UnityEngine;
using UdonSharp;
using VRC.SDKBase;

static class LightStreamerTests
{
    static GW2Streamer Make(bool prebuilt)
    {
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi{position=new Vector3(5,0,5)};
        var s=new GW2Streamer{items=new[]{new GameObject{name="a"},new GameObject{name="b"},new GameObject{name="c"}},
            origin=new Vector2(0,0),cellSize=10,cellsX=2,cellsZ=1,cellStart=new[]{0,2,4},cellItems=new[]{0,1,1,2},hysteresis=0,
            hasBuiltVisibility=prebuilt,builtCell=0};
        if(prebuilt)s.items[2].SetActive(false);
        Mutations.Count=0;return s;
    }
    static void Update(GW2Streamer s){Time.time+=1;typeof(GW2Streamer).GetMethod("Update",BindingFlags.Instance|BindingFlags.NonPublic).Invoke(s,null);}
    public static void Run()
    {
        int checks=0;void Check(bool condition,string reason){checks++;if(!condition)throw new Exception(reason);}
        var s=Make(true);TestClock.Start(s);
        Check(Mutations.Count==0,"Prebuilt lamps were cycled off at join");
        Update(s);Check(Mutations.Count==0,"Spawn lamps were redundantly registered again");
        Check(s.items[0].activeSelf&&s.items[1].activeSelf&&!s.items[2].activeSelf,"Prebuilt lamp coverage changed");
        Networking.LocalPlayer.position=new Vector3(15,0,5);Update(s);
        Check(!s.items[0].activeSelf&&s.items[1].activeSelf&&s.items[2].activeSelf,"Moving from the spawn cell lost lamp coverage");
        s.SetItems(false);Check(s.items.All(i=>!i.activeSelf),"Lamp switch failed to turn prebuilt lamps off");
        s.SetItems(true);Update(s);Check(!s.items[0].activeSelf&&s.items[1].activeSelf&&s.items[2].activeSelf,"Lamp switch failed to restore selected cell");
        var legacy=Make(false);TestClock.Start(legacy);Check(legacy.items.All(i=>!i.activeSelf),"Legacy initialization changed");
        Update(legacy);Check(legacy.items[0].activeSelf&&legacy.items[1].activeSelf&&!legacy.items[2].activeSelf,"Legacy lamp cell was not populated");
        var missing=Make(true);Networking.LocalPlayer=null;TestClock.Start(missing);Update(missing);
        Check(missing.items[0].activeSelf,"Waiting for local-player readiness erased prebuilt lamps");
        Networking.LocalPlayer=new VRCPlayerApi{position=new Vector3(15,0,5)};Update(missing);
        Check(missing.items[2].activeSelf&&!missing.items[0].activeSelf,"Player readiness did not converge to the correct cell");
        var malformed=Make(false);malformed.cellStart=null;TestClock.Start(malformed);Update(malformed);
        Check(malformed.items.All(i=>!i.activeSelf),"Malformed lamp bindings were left active");
        Console.WriteLine("PASS: prebuilt lamp visibility, movement, local readiness, menu override and legacy fallback; "+checks+" assertions");
    }
}
