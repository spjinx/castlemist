// castlemist: EditMode tests for the map ambience's choice of sounds (Ambience.PickSounds):
// day and night beds do not play together, one a / b / c set is kept, and a loop is not started twice.
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;

namespace Castlemist.Tests
{
    public class AmbienceTests
    {
        static List<Ambience.Kept> Pick(string[] names, bool[] loops, string[] files)
        {
            return Ambience.PickSounds(names, loops, files);
        }

        [Test]
        public void DayAndNightSetsKeepOneLetter()
        {
            // script 234377's shape: day and night loops in sets a, b, c
            string[] names = { "drnranlpdaya", "drnranlpdayb", "drnranlpdayc", "drnranlpngta", "drnranlpngtb", "drnranlpngtc", "osbird" };
            bool[] loops = { true, true, true, true, true, true, false };
            string[] files = { "1", "2", "3", "4", "5", "6", "7" };
            List<Ambience.Kept> kept = Pick(names, loops, files);
            CollectionAssert.AreEqual(new[] { 0, 3, 6 }, kept.Select(k => k.Index).ToArray());
            CollectionAssert.AreEqual(new[] { Ambience.Day, Ambience.Night, Ambience.Always }, kept.Select(k => k.When).ToArray());
        }

        [Test]
        public void DuskAndDawnAreNotAlwaysOn()
        {
            string[] names = { "drnranlpdaya", "drnranlpdska", "drnranlpdskb", "drnranlpdwna", "drnranlpngta", "osbirddwn" };
            bool[] loops = { true, true, true, true, true, false };
            string[] files = { "1", "2", "3", "2", "5", "6" };   // dusk and dawn may share a file: both stay
            List<Ambience.Kept> kept = Pick(names, loops, files);
            CollectionAssert.AreEqual(new[] { 0, 1, 3, 4, 5 }, kept.Select(k => k.Index).ToArray());
            CollectionAssert.AreEqual(new[] { Ambience.Day, Ambience.Dusk, Ambience.Dawn, Ambience.Night, Ambience.Dawn },
                                      kept.Select(k => k.When).ToArray());
        }

        [Test]
        public void SameLoopIsStartedOnce()
        {
            // script 729665's shape: the same two files three times
            string[] names = { "drna", "drnb", "drnc", "drnd" };
            bool[] loops = { true, true, true, true };
            string[] files = { "69551,69552", "69551,69552", "69551,69552", "70000" };
            List<Ambience.Kept> kept = Pick(names, loops, files);
            CollectionAssert.AreEqual(new[] { 0, 3 }, kept.Select(k => k.Index).ToArray());
        }

        [Test]
        public void PlainNamesAllPlay()
        {
            string[] names = { "wind", "crows", "data" };   // "data" ends in a, but has no b or c sibling
            bool[] loops = { true, false, false };
            string[] files = { "1", "2", "3" };
            List<Ambience.Kept> kept = Pick(names, loops, files);
            Assert.AreEqual(3, kept.Count);
            Assert.IsTrue(kept.All(k => k.When == Ambience.Always));
        }
    }
}
