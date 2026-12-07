using Castlemist;
using UdonSharp;
using VRC.Udon;
using VRC.SDKBase;
using VRC.SDK3.Persistence;
static class GrassQualityTests {
    public static void Run() {
        int checks=0;
        void Check(bool condition,string reason){checks++;if(!condition)throw new Exception(reason);}
        var manager=new UdonBehaviour();
        var q=new GW2GrassQuality{managers=new[]{manager,null},label=new UnityEngine.UI.Text()};
        TestClock.Start(q);
        Check((int)manager.Variables["DrawAmount"]==8,"Default density changed");
        Check((float)manager.Variables["DrawDistance"]==75,"Default range changed");
        q._High();q.SetFoliageEnabled(false);
        Check((int)manager.Variables["DrawAmount"]==0,"Foliage off still renders grass");
        Check(!(bool)manager.Variables["EnableTrail"],"Foliage off still updates trails");
        Check(!manager.enabled,"Foliage off still updates the surface camera");
        q._Low();
        Check((int)manager.Variables["DrawAmount"]==0,"Quality bypassed global foliage switch");
        q.SetFoliageEnabled(true);
        var late=new GW2GrassQuality{managers=new[]{new UdonBehaviour()}};TestClock.Start(late);
        Check(late.quality==1,"Opening an initially hidden menu missed restored persistence");
        Check((int)manager.Variables["DrawAmount"]==3,"Reenable forgot chosen quality");
        Check(manager.enabled,"Foliage reenable left the grass manager disabled");
        Check((float)manager.Variables["DrawDistance"]==40,"Low radius wrong");
        Check(!(bool)manager.Variables["EnableTrail"],"Low trails enabled");
        q._Balanced();Check((bool)manager.Variables["EnableTrail"],"Balanced failed to restore trails");
        q._Off();Check((int)manager.Variables["DrawAmount"]==0,"Off failed");
        q._High();Check(PlayerData.Values[q.playerDataKey]==3,"Choice not persisted");
        q.quality=1;q.OnPlayerRestored(new VRCPlayerApi{isLocal=false});Check(q.quality==1,"Remote restore overwrote local quality");
        q.OnPlayerRestored(new VRCPlayerApi());Check(q.quality==3,"Local restore failed");
        PlayerData.Values[q.playerDataKey]=99;q.OnPlayerRestored(new VRCPlayerApi());Check(q.quality==3,"Corrupt saved quality not clamped");
        q.trailsAvailable=false;q._High();Check(!(bool)manager.Variables["EnableTrail"],"Enabled unavailable trails");
        var flowers=new UdonBehaviour();
        var grassTrail=new UnityEngine.Material();var grassNoTrail=new UnityEngine.Material();var flowerMaterial=new UnityEngine.Material();
        q.managers=new[]{manager,flowers};q.densityDivisors=new[]{1,2};q.managerTrails=new[]{true,false};
        q.standardMaterials=new[]{grassTrail,flowerMaterial};q.noTrailMaterials=new[]{grassNoTrail,flowerMaterial};q.trailsAvailable=true;
        q._Balanced();Check((int)flowers.Variables["DrawAmount"]==4,"Balanced replaced sparse flowers with grass density");
        Check(!(bool)flowers.Variables["EnableTrail"],"Enabled trails on flowers");
        Check(ReferenceEquals(manager.Variables["ParticleMaterial"],grassTrail),"Balanced did not select trail variant");
        Check(ReferenceEquals(flowers.Variables["ParticleMaterial"],flowerMaterial),"Replaced flower mask/material");
        q._Low();Check((int)flowers.Variables["DrawAmount"]==1,"Low flower density wrong");
        Check(ReferenceEquals(manager.Variables["ParticleMaterial"],grassNoTrail),"Low retained trail shader variant");
        q._High();Check((int)flowers.Variables["DrawAmount"]==6,"High flower density wrong");
        q.SetFoliageEnabled(false);Check(!manager.enabled&&!flowers.enabled,"Global foliage toggle left a manager running");
        q.SetFoliageEnabled(true);
        q.managers=null;q._Off();Check(q.label.text=="Grass quality: Off","Missing optional manager blocked UI");
        Console.WriteLine("PASS: grass profiles, persistence, global foliage override and trails; "+checks+" assertions against actual source");
    }
}
