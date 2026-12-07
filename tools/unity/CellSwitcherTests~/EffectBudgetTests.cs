using Castlemist;
using UnityEngine;
using UdonSharp;
using VRC.SDKBase;
using System.Reflection;
static class EffectBudgetTests {
    static void Call(object value,string method)=>value.GetType().GetMethod(method,BindingFlags.NonPublic|BindingFlags.Instance).Invoke(value,null);
    public static void Run(){
        int checks=0;
        void Check(bool condition,string reason){++checks;if(!condition)throw new Exception(reason);}
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi();
        var targets=Enumerable.Range(0,101).Select(i=>new Renderer{name="effect"+i,bounds=new Bounds{min=new Vector3(200,0,0),max=new Vector3(210,10,10)}}).ToArray();
        targets[0].enabled=false;targets[1].forceRenderingOff=true;
        var budget=new GW2EffectBudget{targets=targets,maxChecksPerFrame=7,distance=120,hysteresis=15};
        TestClock.Start(budget);
        for(int frame=0;frame<15;++frame){Mutations.Count=0;Call(budget,"Update");Check(Mutations.Count<=7,"Culling exceeded per-frame limit");}
        Check(targets.All(r=>r.forceRenderingOff),"Far effects left rendering");
        Networking.LocalPlayer.position=new Vector3(90,0,0);Time.time=1;
        for(int frame=0;frame<15;++frame)Call(budget,"Update");
        Check(targets.All(r=>r.forceRenderingOff),"Effects reappeared inside hysteresis band");
        Networking.LocalPlayer.position=new Vector3(100,0,0);Time.time=2;
        for(int frame=0;frame<15;++frame)Call(budget,"Update");
        Check(!targets[0].forceRenderingOff&&!targets[0].enabled,"Culler fought authored/menu renderer.enabled");
        Check(targets[1].forceRenderingOff,"Culler unhid authored force-off effect");
        Networking.LocalPlayer.position=new Vector3(0,0,0);Time.time=3;
        for(int frame=0;frame<15;++frame)Call(budget,"Update");
        Call(budget,"OnDisable");
        Check(!targets[0].forceRenderingOff&&!targets[0].enabled&&targets[1].forceRenderingOff,"Disable did not restore authored state");
        Console.WriteLine("PASS: effect culling bounds, hysteresis, work limit and state restoration; "+checks+" assertions against actual source");
    }
}
