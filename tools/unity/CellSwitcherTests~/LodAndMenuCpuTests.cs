using System.Reflection;
using Castlemist;
using UnityEngine;
using UnityEngine.UI;
using UdonSharp;
using VRC.SDKBase;
static class LodAndMenuCpuTests
{
    static int checks;
    static void Check(bool condition,string reason){checks++;if(!condition)throw new Exception(reason);}
    static void Call(object target,string method)=>target.GetType().GetMethod(method,BindingFlags.NonPublic|BindingFlags.Instance).Invoke(target,null);
    public static void Run()
    {
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi();
        var renderers=new[]{new Renderer{name="r0"},new Renderer{name="r1"},new Renderer{name="r2"}};
        var lods=new[]{new GameObject{name="lod0"},new GameObject{name="lod1"}};
        lods[1].SetActive(false);
        var c=new GW2CellSwitcher{proxies=new[]{new GameObject{name="proxy"}},rectMin=new[]{new Vector2(200,0)},rectMax=new[]{new Vector2(200,0)},cellStart=new[]{0,3},renderers=renderers,detailRootStart=new[]{0,2},detailRoots=lods,nearDistance=50,farDistance=400,margin=0,maxChangesPerFrame=1};
        TestClock.Start(c);
        for(int f=0;f<40;f++){TestClock.Step();Check(Mutations.Count<=1,"LOD work exceeded shared component budget");if(renderers.Any(r=>r.enabled))Check(lods[0].activeSelf,"LOD selection disabled before detail finished hiding");}
        Check(!lods[0].activeSelf&&renderers.All(r=>!r.enabled),"Hidden geometry kept LOD evaluation active");
        Networking.LocalPlayer.position=new Vector3(200,0,0);c.SetNear(50);
        for(int f=0;f<60;f++){TestClock.Step();Check(Mutations.Count<=1,"Promotion exceeded shared component budget");if(renderers.Any(r=>r.enabled))Check(lods[0].activeSelf,"Detailed renderers enabled before LOD selection");}
        Check(lods[0].activeSelf&&!lods[1].activeSelf,"LOD authored states were not restored");
        // A build starts culled, while authored LOD state must still restore when entering the cell.
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi{position=new Vector3(200,0,0)};
        var builtLod=new GameObject{name="builtLod"};builtLod.SetActive(false);var builtRenderer=new Renderer{name="builtRenderer"};builtRenderer.enabled=false;
        var built=new GW2CellSwitcher{proxies=new[]{new GameObject{name="p"}},rectMin=new[]{new Vector2(200,0)},rectMax=new[]{new Vector2(200,0)},cellStart=new[]{0,1},renderers=new[]{builtRenderer},detailRootStart=new[]{0,1},detailRoots=new[]{builtLod},builtDetailRootActive=new[]{true},builtCellStates=new[]{1},builtRendererEnabled=new[]{true},builtAnimatorEnabled=Array.Empty<bool>(),builtParticleActive=Array.Empty<bool>(),nearDistance=50,farDistance=400,margin=0,maxChangesPerFrame=2};
        TestClock.Start(built);for(int f=0;f<40;f++)TestClock.Step();Check(builtLod.activeSelf&&builtRenderer.enabled,"Build-cull lost authored LOD state");
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi();
        var outside=new Renderer{name="outside"};var outsideProxy=new GameObject{name="outsideProxy"};
        var outer=new GW2CellSwitcher{proxies=new[]{outsideProxy},rectMin=new[]{new Vector2(125,0)},rectMax=new[]{new Vector2(125,0)},cellStart=new[]{0,1},renderers=new[]{outside},nearDistance=150,minNear=150,farDistance=100,margin=0};
        TestClock.Start(outer);for(int f=0;f<40;f++)TestClock.Step();Check(!outside.enabled&&!outsideProxy.activeSelf,"Near quality floor bypassed the user's outer visibility limit");
        outer.SetFar(400);for(int f=0;f<80;f++)TestClock.Step();Check(outside.enabled&&!outsideProxy.activeSelf,"Increasing outer visibility did not restore near detail");
        var canvas=new Canvas{enabled=false};var masks=new[]{new RectMask2D(),new RectMask2D()};var panels=new[]{new CanvasGroup{alpha=1},new CanvasGroup{alpha=0}};
        var gate=new GW2MenuCullingGate{menuCanvas=canvas,masks=masks,panels=panels,authoredEnabled=new[]{true,true}};
        Call(gate,"Start");Check(masks.All(m=>!m.enabled),"Closed menu masks stayed registered");
        canvas.enabled=true;Call(gate,"Update");Check(masks[0].enabled&&!masks[1].enabled,"Mask visibility did not follow selected panel");
        panels[0].alpha=0;panels[1].alpha=1;Call(gate,"Update");Check(!masks[0].enabled&&masks[1].enabled,"Tab change did not restore clipping");
        canvas.enabled=false;Call(gate,"Update");Check(masks.All(m=>!m.enabled),"Dismissed menu still clips");
        Call(gate,"OnDisable");Check(masks.All(m=>m.enabled),"Gate disable lost authored mask state");
        // Build-initialized force-off must clear on re-entry, while authored force-off is preserved.
        Networking.LocalPlayer.position=new Vector3(200,0,0);var effect=new Renderer{name="rig",bounds=new Bounds{min=new Vector3(200,0,0),max=new Vector3(210,10,10)}};effect.forceRenderingOff=true;
        var budget=new GW2EffectBudget{targets=new[]{effect},builtAuthoredOff=new[]{false},builtCulled=new[]{true},distance=100};TestClock.Start(budget);Call(budget,"Update");Check(!effect.forceRenderingOff,"Build-initialized rig could never reappear");
        Networking.LocalPlayer.position=new Vector3(0,0,0);budget.SetDistance(50);Call(budget,"Update");Check(effect.forceRenderingOff,"Outer visibility reduction did not cull rig");
        budget.SetDistance(400);Call(budget,"Update");Check(!effect.forceRenderingOff,"Outer visibility increase did not restore rig");
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi();
        var visualOnly=new GameObject{name="visualOnly"};var onlyProxy=new GameObject{name="onlyProxy"};
        var rootsOnly=new GW2CellSwitcher{proxies=new[]{onlyProxy},rectMin=new[]{new Vector2(200,0)},rectMax=new[]{new Vector2(200,0)},cellStart=new[]{0,0},renderers=Array.Empty<Renderer>(),detailRootStart=new[]{0,1},detailRoots=new[]{visualOnly},nearDistance=50,farDistance=400,margin=0,maxChangesPerFrame=1};
        TestClock.Start(rootsOnly);for(int f=0;f<40;f++)TestClock.Step();Check(!visualOnly.activeSelf&&onlyProxy.activeSelf,"Visual-only binding did not demote without per-renderer records");
        Networking.LocalPlayer.position=new Vector3(200,0,0);rootsOnly.SetNear(50);for(int f=0;f<80;f++)TestClock.Step();Check(visualOnly.activeSelf&&!onlyProxy.activeSelf,"Visual-only binding did not restore without per-renderer records");
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi();
        var weightedRoots=new[]{new GameObject{name="w0"},new GameObject{name="w1"}};
        var weighted=new GW2CellSwitcher{proxies=new[]{new GameObject{name="wp"}},rectMin=new[]{new Vector2(200,0)},rectMax=new[]{new Vector2(200,0)},cellStart=new[]{0,0},renderers=Array.Empty<Renderer>(),detailRootStart=new[]{0,2},detailRoots=weightedRoots,detailRootCosts=new[]{4,5},nearDistance=50,farDistance=400,margin=0,maxChangesPerFrame=6};
        TestClock.Start(weighted);for(int f=0;f<40;f++){TestClock.Step();Check(weightedRoots.Count(root=>Mutations.Log.Contains(root.name+"=False"))<=1,"Weighted native root work bunched two large activations onto one frame");}
        Check(weightedRoots.All(root=>!root.activeSelf),"Weighted roots did not complete");
        TestClock.Reset();Networking.LocalPlayer=new VRCPlayerApi();weighted.detailRootCosts=new[]{100,100};weightedRoots[0].SetActive(true);weightedRoots[1].SetActive(true);TestClock.Start(weighted);for(int f=0;f<40;f++)TestClock.Step();Check(weightedRoots.All(root=>!root.activeSelf),"A single root larger than the budget starved forever");
        TestClock.Reset();VRC.SDK3.Persistence.PlayerData.Floats.Clear();
        var small=new GW2CellSwitcher();var big=new GW2CellSwitcher{minNear=150};var animationBudget=new GW2EffectBudget();
        var view=new GW2ViewDistance{slider=new Slider(),detailSlider=new Slider(),label=new Text(),detailLabel=new Text(),propsOnly=true,minDistance=100,maxDistance=3000,propsDefault=450,detailMin=50,detailMax=250,detailDefault=80,cellSwitchers=new[]{small,big},outerDistanceBudgets=new[]{animationBudget}};
        Call(view,"Start");view._LowestDistances();
        Check(small.farDistance==100&&big.farDistance==100&&small.nearDistance==50,"Lowest failed to apply minimum geometry rings");
        Check(animationBudget.distance==100,"Animated budget did not follow lowest outer visibility");
        Check(view.slider.value==0&&view.detailSlider.value==0,"Lowest failed to update slider layout state");
        Check(VRC.SDK3.Rendering.VRCQualitySettings.ShadowDistance==25,"Lowest detail did not reduce shadow distance");
        for(int frame=0;frame<100;frame++)TestClock.Step();
        Check(VRC.SDK3.Persistence.PlayerData.Floats[view.playerDataKey]==100&&VRC.SDK3.Persistence.PlayerData.Floats[view.detailDataKey]==50,"Lowest geometry settings were not persisted");
        view._DefaultDistances();Check(small.farDistance==450&&small.nearDistance==80&&big.nearDistance==150&&animationBudget.distance==450,"Default did not restore authored geometry policy");
        Console.WriteLine("PASS: shared LOD work limits, safe ordering, build-state restoration, hidden menu clipping and animated visibility; "+checks+" assertions");
    }
}
