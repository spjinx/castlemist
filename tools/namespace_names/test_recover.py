"""Data-free tests for tools/namespace_names/recover.py. Standard library only; run by hand:
`python -I tools/namespace_names/test_recover.py` (not a ctest)."""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("recover", os.path.join(HERE, "recover.py"))
recover = importlib.util.module_from_spec(spec)
spec.loader.exec_module(recover)


class Recover(unittest.TestCase):
    def test_mangle_matches_the_game_anchors(self):
        self.assertEqual(recover.mangle("Gw2"), "PhM58")
        self.assertEqual(recover.mangle("Gw2.World"), "o5W9b")
        self.assertEqual(recover.mangle("Gw2.Common"), "1q3GI")
        self.assertNotEqual(recover.mangle("Gw2.world"), "o5W9b")
        self.assertEqual(recover.mangle("Gw2.World.Tyria.Wild.Delta.Audio.Areas.Events.Music"), "RzQBz")

    def test_segments_follow_the_program_rules(self):
        for good in ("Strike Mission", "_Dialog", "a" * 64):
            self.assertTrue(recover.segment_ok(good))
        for bad in ("", " Strike", "Mission ", "Strike.Mission", "Tab\tName", "Caf\u00e9", "a" * 65):
            self.assertFalse(recover.segment_ok(bad))

    def test_plain_words_are_the_line_and_its_whole_words(self):
        self.assertEqual(recover.plain_words("Edge of the Mists"), {"Edge of the Mists", "Edge", "of", "the", "Mists"})
        self.assertNotIn("EdgeOf", recover.plain_words("Edge of the Mists"))

    def test_variants_join_neighbours_only(self):
        found = recover.variants("Black Lion Chest")
        for word in ("Black Lion Chest", "BlackLion", "Black_Lion", "Lion Chest", "Chest", "black"):
            self.assertIn(word, found)
        self.assertNotIn("BlackChest", found)
        self.assertIn("Lion", recover.variants("BlackLion"))

    def test_patterns_are_few_and_shaped_like_proven_names(self):
        found = recover.patterns()
        for word in ("Ch01B", "E1R4", "X06", "Expansion 3", "Season 3", "S4E3", "X06 Story", "S4e3",
                     "X06 Launch Content", "Bosses", "Chairs", "Ep0", "Season4"):
            self.assertIn(word, found)
        self.assertLess(len(found), 1200)


if __name__ == "__main__":
    unittest.main(verbosity=1)
