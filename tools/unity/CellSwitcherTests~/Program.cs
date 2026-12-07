using Castlemist;
using UnityEngine;
using UdonSharp;
using VRC.SDKBase;

static class Program
{
    static int checks;
    static void Assert(bool condition,string message) {++checks;if(!condition)throw new Exception(message);}
    static GW2CellSwitcher Make(float[] positions,int renderersPerCell,int budget=16,int scans=96)
    {
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi();
        int n=positions.Length;
        var s=new GW2CellSwitcher {
            proxies=new GameObject[n],rectMin=new Vector2[n],rectMax=new Vector2[n],cellStart=new int[n+1],
            renderers=new Renderer[n*renderersPerCell],animStart=new int[n+1],animators=new Animator[n],
            particleStart=new int[n+1],particles=new GameObject[n],nearDistance=100,farDistance=400,margin=0,
            maxChangesPerFrame=budget,scanCellsPerFrame=scans
        };
        for(int c=0;c<n;++c) {
            s.proxies[c]=new GameObject{name="proxy"+c};s.proxies[c].SetActive(false);
            s.rectMin[c]=new Vector2(positions[c],0);s.rectMax[c]=s.rectMin[c];
            s.cellStart[c]=c*renderersPerCell;s.animStart[c]=c;s.particleStart[c]=c;
            s.animators[c]=new Animator{name="anim"+c};s.particles[c]=new GameObject{name="fx"+c};
            for(int k=0;k<renderersPerCell;++k)s.renderers[c*renderersPerCell+k]=new Renderer{name="r"+c+"_"+k};
        }
        s.cellStart[n]=s.renderers.Length;s.animStart[n]=n;s.particleStart[n]=n;
        Mutations.Count=0;Mutations.Log.Clear();return s;
    }
    static int Until(GW2CellSwitcher s,Func<bool> predicate,int limit=3000)
    {
        for(int frame=1;frame<=limit;++frame) {
            TestClock.Step();
            Assert(Mutations.Count<=Math.Max(1,s.maxChangesPerFrame),"Component budget exceeded: "+Mutations.Count);
            Assert(TestClock.WorkerEvents<=1,"Duplicate worker chain");
            if(predicate())return frame;
        }
        throw new Exception("Did not converge within "+limit+" frames");
    }
    static void Main()
    {
        DenseCellAndRestoration();PromotionPriorityAndCoverage();PolicyChangesDuringHandover();LowFpsDoesNotStarve();NullAndOptionalBindings();MissingPlayerRetry();RealisticMapSettling();GlobalEffectsBurst();Hysteresis();
        Console.WriteLine("PASS: 9 scenarios, "+checks+" assertions against the actual GW2CellSwitcher source");
        GrassQualityTests.Run();
        EffectBudgetTests.Run();
        BuiltVisibility();
        LightStreamerTests.Run();
        LodAndMenuCpuTests.Run();
        FogCpuTests.Run();
    }
    static void BuiltVisibility()
    {
        var s=Make(new[]{0f,200f,500f},2);
        s.builtCellStates=new[]{0,1,2};
        s.builtRendererEnabled=new[]{true,true,true,false,true,true};
        s.builtAnimatorEnabled=new[]{true,true,true};
        s.builtParticleActive=new[]{true,true,false};
        for(int c=1;c<3;c++)for(int k=s.cellStart[c];k<s.cellStart[c+1];k++)s.renderers[k].enabled=false;
        s.animators[1].enabled=false;s.animators[2].enabled=false;
        s.particles[1].SetActive(false);s.particles[2].SetActive(false);s.proxies[1].SetActive(true);
        TestClock.Start(s);
        for(int i=0;i<30;i++)TestClock.Step();
        Assert(!s.renderers[2].enabled&&!s.renderers[4].enabled,"Build-hidden geometry was enabled at startup");
        Assert(s.proxies[1].activeSelf,"Built proxy disappeared before promotion");
        Networking.LocalPlayer.position=new Vector3(200,0,0);s.SetNear(100);
        Until(s,()=>s.renderers[2].enabled&&!s.proxies[1].activeSelf);
        Assert(!s.renderers[3].enabled,"Built visibility lost authored disabled state");
        Assert(s.animators[1].enabled&&s.particles[1].activeSelf,"Build-hidden animation/particles failed to restore");
        Networking.LocalPlayer.position=new Vector3(500,0,0);s.SetNear(100);
        Until(s,()=>s.renderers[4].enabled);
        Assert(!s.particles[2].activeSelf,"Built visibility activated an authored inactive effect");
        Console.WriteLine("PASS: spawn visibility preserves proxy coverage and restores authored renderers, animators and effects");
    }
    static void DenseCellAndRestoration()
    {
        var s=Make(new[]{200f},1000);
        s.renderers[5].enabled=false;s.animators[0].enabled=false;s.particles[0].SetActive(false);
        TestClock.Start(s);
        int frames=Until(s,()=>s.proxies[0].activeSelf&&s.renderers.All(r=>!r.enabled));
        Assert(frames>60,"Dense cell was not sliced");
        Networking.LocalPlayer.position=new Vector3(200,0,0);s._Check();
        Until(s,()=>!s.proxies[0].activeSelf&&s.renderers[999].enabled);
        Assert(!s.renderers[5].enabled&&!s.animators[0].enabled&&!s.particles[0].activeSelf,"Authored disabled state was lost");
        Console.WriteLine("ok dense-cell budget, proxy coverage and authored disabled-state restoration ("+frames+" frames)");
    }
    static void PromotionPriorityAndCoverage()
    {
        var s=Make(new[]{90f,10f},40,8);Networking.LocalPlayer.position=new Vector3(250,0,0);
        TestClock.Start(s);Until(s,()=>s.proxies.All(p=>p.activeSelf)&&s.renderers.All(r=>!r.enabled));
        Networking.LocalPlayer.position=new Vector3(0,0,0);s._Check();
        bool sawNear=false;
        for(int frame=0;frame<100;++frame) {
            TestClock.Step();Assert(Mutations.Count<=8,"Promotion budget exceeded");
            if(s.renderers[40].enabled) {sawNear=true;Assert(!s.renderers[0].enabled,"Farther cell promoted before nearest band");break;}
        }
        Assert(sawNear,"Near cell did not start promoting");
        Assert(s.proxies[1].activeSelf,"Proxy removed before all geometry was ready");
        Until(s,()=>!s.proxies[1].activeSelf);
        Assert(s.renderers.Skip(40).All(r=>r.enabled),"Proxy removed during partial promotion");
        Console.WriteLine("ok nearby promotion priority and complete proxy handover");
    }
    static void PolicyChangesDuringHandover()
    {
        var s=Make(new[]{200f},80,4);TestClock.Start(s);
        Until(s,()=>!s.renderers[0].enabled);
        s.SetParticles(false);s.SetParticles(false);s.SetFar(50);s.SetNear(20);
        Until(s,()=>!s.particles[0].activeSelf&&!s.proxies[0].activeSelf&&s.renderers.All(r=>!r.enabled));
        Networking.LocalPlayer.position=new Vector3(200,0,0);s.SetNear(100);
        Until(s,()=>s.renderers.All(r=>r.enabled));
        Assert(!s.particles[0].activeSelf,"Culling defeated the global particles-off preference");
        s.SetParticles(true);Until(s,()=>s.particles[0].activeSelf);
        s.ToggleProxies();Until(s,()=>s.renderers.All(r=>r.enabled)&&!s.proxies[0].activeSelf);
        Console.WriteLine("ok rapid policy changes, far ring, particle preference and proxy toggle");
    }
    static void LowFpsDoesNotStarve()
    {
        var s=Make(Enumerable.Range(0,12).Select(i=>500f+i).ToArray(),2,4,1);
        TestClock.Reset(0.5f);s.checkInterval=0.1f;TestClock.Start(s);
        int frames=Until(s,()=>s.renderers.All(r=>!r.enabled)&&s.particles.All(p=>!p.activeSelf),500);
        Console.WriteLine("ok scans outlasting the timer still converge at simulated 2 FPS ("+frames+" frames)");
    }
    static void NullAndOptionalBindings()
    {
        var s=Make(new[]{200f},5,2);s.renderers[2]=null;s.animStart=null;s.animators=null;s.particleStart=null;s.particles=null;s.proxies[0]=null;
        TestClock.Start(s);Until(s,()=>s.renderers.Where(r=>r!=null).All(r=>!r.enabled));
        Console.WriteLine("ok null references, missing optional arrays and proxy-less cells");
    }
    static void MissingPlayerRetry()
    {
        var s=Make(new[]{200f},5);Networking.LocalPlayer=null;TestClock.Start(s);
        for(int i=0;i<60;++i)TestClock.Step();
        Assert(s.renderers.All(r=>r.enabled),"Changed renderers without a local player");
        Networking.LocalPlayer=new VRCPlayerApi();Until(s,()=>s.renderers.All(r=>!r.enabled));
        Console.WriteLine("ok local-player readiness retry");
    }
    static void RealisticMapSettling()
    {
        foreach(int fps in new[]{30,45,90}) {
            var s=Make(Enumerable.Range(0,969).Select(i=>1000f+i).ToArray(),20,128,96);
            TestClock.Reset(1f/fps);TestClock.Start(s);
            int frames=Until(s,()=>s.renderers.All(r=>!r.enabled)&&s.particles.All(p=>!p.activeSelf),4000);
            float seconds=frames/(float)fps;
            Assert(seconds<20.5f,"969-cell settling regressed against the old 24-per-half-second policy");
            Console.WriteLine("ok synthetic 969-cell settling at "+fps+" FPS: "+seconds.ToString("F2")+" s, component calls <=128/frame");
        }
    }
    static void GlobalEffectsBurst()
    {
        var s=Make(new float[1062],0,32,96);s.particles[5].SetActive(false);
        TestClock.Start(s);Until(s,()=>TestClock.WorkerEvents==0);
        s.SetParticles(false);Assert(s.particles[0].activeSelf,"Particle toggle performed synchronous bulk work");
        Until(s,()=>s.particles.All(p=>!p.activeSelf));
        s.SetParticles(true);Until(s,()=>s.particles[1061].activeSelf);
        Assert(!s.particles[5].activeSelf,"Particle toggle activated an authored disabled effect");
        Console.WriteLine("ok 1062-effect menu toggle is sliced and preserves authored disabled effects");
    }
    static void Hysteresis()
    {
        var s=Make(new[]{0f},1);s.margin=10;
        Networking.LocalPlayer.position=new Vector3(105,0,0);TestClock.Start(s);
        for(int i=0;i<100;++i)TestClock.Step();
        Assert(s.renderers[0].enabled,"Lost near hysteresis on a detailed cell");
        Networking.LocalPlayer.position=new Vector3(111,0,0);s.SetNear(100);Until(s,()=>s.proxies[0].activeSelf&&!s.renderers[0].enabled);
        Networking.LocalPlayer.position=new Vector3(95,0,0);s.SetNear(100);
        for(int i=0;i<100;++i)TestClock.Step();
        Assert(!s.renderers[0].enabled,"Proxy reentered before near hysteresis threshold");
        Networking.LocalPlayer.position=new Vector3(89,0,0);s.SetNear(100);Until(s,()=>s.renderers[0].enabled&&!s.proxies[0].activeSelf);
        Networking.LocalPlayer.position=new Vector3(411,0,0);s.SetFar(400);Until(s,()=>!s.renderers[0].enabled&&!s.proxies[0].activeSelf);
        Networking.LocalPlayer.position=new Vector3(395,0,0);s.SetFar(400);
        for(int i=0;i<100;++i)TestClock.Step();
        Assert(!s.proxies[0].activeSelf,"Hidden cell reentered before far hysteresis threshold");
        Networking.LocalPlayer.position=new Vector3(389,0,0);s.SetFar(400);Until(s,()=>s.proxies[0].activeSelf);
        Console.WriteLine("ok near/far hysteresis survives the sliced state machine");
    }
}
