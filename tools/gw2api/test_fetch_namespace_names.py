"""Data-free tests for tools/gw2api/fetch_namespace_names.py. Standard library only; runs under
`python -I tools/gw2api/test_fetch_namespace_names.py` (run by hand; not a ctest). A stub fetch
serves a tiny synthetic fixture, so nothing touches the network."""
import importlib.util
import json
import os
import shutil
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("fetch", os.path.join(HERE, "fetch_namespace_names.py"))
fetch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fetch)

FIXTURE = {
    "v2/continents?ids=all": [{"id": 1, "name": "Tyria", "floors": [0, 1]}],
    "v2/maps?ids=all": [
        {"id": 15, "name": "Queensdale", "floors": [1], "region_name": "Kryta", "continent_name": "Tyria"},
        {"id": 9, "name": "Hard Boiled—The Scene of the Crime", "region_name": "Kryta",
         "continent_name": "Tyria"},
        {"id": 7, "name": "Café", "region_name": None},
    ],
    "v2/stories?ids=all": [{"id": 1, "name": "My Story", "chapters": [{"name": "1. Sins of the Father"}]}],
    "v2/stories/seasons?ids=all": [{"id": "A", "name": "Living World Season 2"}],
    "v2/achievements/categories?ids=all": [{"id": 1, "name": "Slayer"}, {"id": 2, "name": "Slayer"}],
    "v2/achievements/groups?ids=all": [{"id": "G", "name": "Side Stories: Lion's Arch"}],
}
EXPECTED = ["Hard Boiled", "Kryta", "Lion's Arch", "Living World Season 2", "My Story", "Queensdale",
            "Side Stories", "Sins of the Father", "Slayer", "The Scene of the Crime", "Tyria"]


class Fetch(unittest.TestCase):
    def setUp(self):
        self.cache = tempfile.mkdtemp(prefix="cm_gw2api_test_")
        self.calls = []

    def tearDown(self):
        shutil.rmtree(self.cache, ignore_errors=True)

    def stub(self, path):
        self.calls.append(path)
        return json.dumps(FIXTURE.get(path, [])).encode()

    def test_names_are_sorted_ascii_phrases_and_cached(self):
        target, count = fetch.build(self.cache, fetch=self.stub)
        with open(target, "rb") as fh:
            first = fh.read()
        self.assertEqual(first.decode("ascii").splitlines(), EXPECTED)
        self.assertEqual(count, len(EXPECTED))
        self.assertEqual(sorted(self.calls), sorted(fetch.ENDPOINTS))

        # A second run reads only the cache and writes identical bytes.
        self.calls.clear()
        fetch.build(self.cache, fetch=self.stub, offline=True)
        with open(target, "rb") as fh:
            self.assertEqual(fh.read(), first)
        self.assertEqual(self.calls, [])

    def test_offline_without_cache_fails_and_bad_json_is_not_cached(self):
        with self.assertRaises(FileNotFoundError):
            fetch.build(self.cache, fetch=self.stub, offline=True)
        with self.assertRaises(ValueError):
            fetch.build(self.cache, fetch=lambda path: b"<html>")
        self.assertFalse(os.path.exists(os.path.join(self.cache, "raw",
                                                     fetch.cache_name(fetch.ENDPOINTS[0]))))

    def test_user_agent_is_generic(self):
        self.assertNotIn("castlemist", fetch.USER_AGENT.lower())


if __name__ == "__main__":
    unittest.main(verbosity=1)
