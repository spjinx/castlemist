"""Data-free tests for tools/kb/kb.py (R1 review, 2026-12-04). Standard library only; runs under
`python -I tools/kb/test_kb.py` (ctest kb_unit). Every case builds its own vault in a temp folder."""
import contextlib
import importlib.util
import io
import os
import shutil
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("kb", os.path.join(HERE, "kb.py"))
kb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(kb)

TEMPLATES = {  # as docs/kb/templates/ has them
    "decision": '---\nid: {{id}}\ntype: decision\ntitle: "{{title}}"\ntopics:\n  - engineering-decisions\n'
                'status: proposed\nadr: ""\n---\n\n# {{title}}\n\n## Context\n',
    "research": '---\nid: {{id}}\ntype: research\ntitle: "{{title}}"\ntopics: []\nconfidence: unassessed\n'
                'validation: unassessed\nprovenance:\n  - "<where this came from>"\nimplementation: []\n'
                'samples: []\nupdated: {{date}}\n---\n\n# {{title}}\n\n## Summary\n',
}

def slurp(path, mode="r"):
    with open(path, mode, **({} if "b" in mode else {"encoding": "utf-8"})) as fh:
        return fh.read()


GOOD_RESEARCH = ("---\nid: {id}\ntype: research\ntitle: \"T\"\ntopics:\n  - particles\nconfidence: low\n"
                 "validation: unassessed\nprovenance:\n  - a capture\nimplementation: []\nsamples: []\n---\n\n{body}")


class Vault(unittest.TestCase):
    """A temporary repository: <tmp>/docs is the vault; kb's paths point there for the test."""

    def setUp(self):
        self.repo = tempfile.mkdtemp(prefix="cm_kb_test_")
        self.saved = (kb.REPO, kb.VAULT, kb.KB, kb.ALLOWLIST)
        kb.REPO = self.repo
        kb.VAULT = os.path.join(self.repo, "docs")
        kb.KB = os.path.join(kb.VAULT, "kb")
        kb.ALLOWLIST = os.path.join(kb.KB, "known-broken.txt")
        kb._listings.clear()
        for t, text in TEMPLATES.items():
            self.write(f"docs/kb/templates/{t}.md", text)
        for page in kb.EXEMPT:  # the guide pages exist, without properties
            self.write("docs/" + page, "# guide\n")

    def tearDown(self):
        kb.REPO, kb.VAULT, kb.KB, kb.ALLOWLIST = self.saved
        shutil.rmtree(self.repo, ignore_errors=True)

    def write(self, relpath, text, newline="\n"):
        p = os.path.join(self.repo, *relpath.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as fh:
            fh.write(text.replace("\n", newline).encode("utf-8"))
        return p

    def note(self, relpath, nid="n", body="body\n"):
        return self.write(relpath, GOOD_RESEARCH.format(id=nid, body=body))

    def validate(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = kb.validate()
        lines = out.getvalue().splitlines()
        return rc, [ln[6:] for ln in lines if ln.startswith("ERROR")], [ln[6:] for ln in lines if ln.startswith("WARN")]

    def quiet(self, fn, *args):
        with contextlib.redirect_stdout(io.StringIO()):
            return fn(*args)


class RequiredProperties(Vault):
    def test_a_good_note_passes(self):
        self.note("docs/research/good.md")
        rc, errors, _ = self.validate()
        self.assertEqual((rc, errors), (0, []))

    def test_blank_required_values_are_errors(self):
        self.write("docs/research/blank.md", "---\nid:\ntype:\ntopics:\n---\n\nbody\n")
        rc, errors, _ = self.validate()
        self.assertEqual(rc, 1)
        for k in ("id", "type", "topics"):
            self.assertIn(f"docs/research/blank.md: property '{k}' is empty", errors)

    def test_empty_strings_and_lists(self):
        self.write("docs/research/e.md", '---\nid: e\ntype: ""\ntopics: []\n---\n')
        _, errors, _ = self.validate()
        self.assertIn("docs/research/e.md: property 'type' is empty", errors)
        self.assertIn("docs/research/e.md: property 'topics' is empty", errors)

    def test_meaningful_empty_lists_stay_allowed(self):
        self.note("docs/research/r.md")  # implementation: [] and samples: []
        _, errors, _ = self.validate()
        self.assertEqual(errors, [])

    def test_null_where_a_list_may_be_empty_is_still_empty(self):
        self.write("docs/research/r.md", GOOD_RESEARCH.format(id="r", body="").replace("samples: []", "samples:"))
        _, errors, _ = self.validate()
        self.assertIn("docs/research/r.md: property 'samples' is empty", errors)

    def test_collections_in_scalar_fields_are_diagnosed_not_crashes(self):
        self.write("docs/kb/decisions/d.md", "---\nid: d\ntype: decision\ntopics: [backlog]\nstatus: [done]\n---\n")
        self.write("docs/kb/x.md", "---\nid: x\ntype: [research]\ntopics: [backlog]\n---\n")
        self.write("docs/kb/y.md", "---\nid: [y]\ntype: guide\ntopics: backlog\n---\n")
        self.write("docs/kb/z.md", "---\nid: z\ntype: guide\ntopics: [backlog]\nconfidence:\n  nested: map\n---\n")
        rc, errors, _ = self.validate()
        self.assertEqual(rc, 1)
        self.assertIn("docs/kb/decisions/d.md: property 'status' must be a single value, got a list", errors)
        self.assertIn("docs/kb/x.md: property 'type' must be a single value, got a list", errors)
        self.assertIn("docs/kb/y.md: property 'id' must be a single value, got a list", errors)
        self.assertIn("docs/kb/y.md: property 'topics' must be a list, got a value", errors)
        self.assertIn("docs/kb/z.md: property 'confidence' must be a single value, got a map", errors)

    def test_topic_entries_must_be_known_names(self):
        self.write("docs/kb/t.md", "---\nid: t\ntype: guide\ntopics:\n  - particles\n  - nope\n  - k: v\n---\n")
        _, errors, _ = self.validate()
        self.assertIn("docs/kb/t.md: unknown topic 'nope'", errors)
        self.assertIn("docs/kb/t.md: topic {'k': 'v'} is not a name", errors)

    def test_missing_frontmatter_is_an_error_outside_the_exempt_pages(self):
        self.write("docs/research/legacy.md", "# A research note that lost its properties\n")
        rc, errors, warnings = self.validate()
        self.assertEqual(rc, 1)
        self.assertTrue(any(e.startswith("docs/research/legacy.md: no properties") for e in errors), errors)
        # The listed guide pages (research/README.md among them) only warn.
        self.assertIn("docs/research/README.md: no properties (not part of the knowledge schema)", warnings)
        self.assertIn("docs/README.md: no properties (not part of the knowledge schema)", warnings)
        self.assertFalse(any("README.md" in e for e in errors), errors)

    def test_duplicate_key_fails_validation(self):
        self.write("docs/research/dup.md", GOOD_RESEARCH.format(id="dup", body="").replace("type: research", "type: research\nid: other"))
        rc, errors, _ = self.validate()
        self.assertEqual(rc, 1)
        self.assertIn("docs/research/dup.md: YAML error: line 3: duplicate key 'id'", errors)

    SAMPLE = "---\nid: s1\ntype: sample\ntopics: [particles]\narchive_ids: [123]\nkind: {kind}\n---\n"

    def test_unquoted_yaml_nulls_fail_required_checks(self):
        for i, spelling in enumerate(["null", "Null", "NULL", "~", ""]):
            self.write(f"docs/kb/samples/s{i}.md", self.SAMPLE.format(kind=spelling).replace("s1", f"s{i}"))
        rc, errors, _ = self.validate()
        self.assertEqual(rc, 1)
        for i in range(5):
            self.assertIn(f"docs/kb/samples/s{i}.md: property 'kind' is empty", errors)

    def test_quoted_null_spellings_stay_literal(self):
        for i, spelling in enumerate(['"null"', "'Null'", '"~"']):
            self.write(f"docs/kb/samples/q{i}.md", self.SAMPLE.format(kind=spelling).replace("s1", f"q{i}"))
        rc, errors, _ = self.validate()
        self.assertEqual((rc, errors), (0, []))
        self.assertEqual(kb.parse_props('kind: "null"\nk2: \'~\'')["kind"], "null")

    def test_exempt_list_entry_that_is_gone_warns(self):
        os.remove(os.path.join(self.repo, "docs", "testing.md"))
        _, _, warnings = self.validate()
        self.assertIn("exempt page docs/testing.md no longer exists (kb.py EXEMPT)", warnings)


class Links(Vault):
    def test_generated_hub_links_to_a_name_with_a_space_validate(self):
        self.write("docs/kb/topics/particles.md", "---\nid: topic-particles\ntype: topic\ntopics: [particles]\n---\n\n"
                   + kb.HUB_BEGIN + "\n" + kb.HUB_END + "\n")
        self.note("docs/research/Space Example.md", nid="space-example")
        self.quiet(kb.index)
        hub = slurp(os.path.join(self.repo, "docs", "kb", "topics", "particles.md"))
        self.assertIn("../../research/Space%20Example.md", hub)
        rc, errors, _ = self.validate()
        self.assertEqual((rc, errors), (0, []))

    def test_percent_encoded_and_fragment_links(self):
        self.note("docs/research/Space Example.md", nid="space-example")
        self.note("docs/research/a.md", nid="a", body="[x](Space%20Example.md#part) [y](./Space%20Example.md) "
                                                     "[z](../research/) [w](No%20Such.md)\n")
        _, errors, _ = self.validate()
        self.assertEqual(errors, ["docs/research/a.md: broken link (No%20Such.md)"])

    def test_links_match_the_exact_letter_case(self):
        self.note("docs/research/example.md", nid="example")
        self.note("docs/research/a.md", nid="a", body="[x](Example.md)\n")
        _, errors, _ = self.validate()
        self.assertEqual(errors, ["docs/research/a.md: broken link (Example.md)"])

    def test_wikilinks_by_stem_and_by_vault_path(self):
        self.note("docs/research/example.md", nid="example")
        self.note("docs/kb/notes/other.md", nid="other")
        body = ("[[example]] [[Example|shown]] [[research/example]] [[research/example.md]] [[docs-less/../research/example]]"
                " [[kb/notes/other#h]] [[notes/other]] [[./example]]\n")
        self.note("docs/research/a.md", nid="a", body=body)
        rc, errors, _ = self.validate()
        self.assertEqual((rc, errors), (0, []))

    def test_wrong_folder_qualifier_is_broken(self):
        self.note("docs/research/example.md", nid="example")
        self.note("docs/research/a.md", nid="a", body="[[wrong/folder/example]] [[kb\\example]] [[esearch/example]]\n")
        _, errors, _ = self.validate()
        self.assertEqual(sorted(errors), sorted([
            "docs/research/a.md: broken wikilink [[wrong/folder/example]]",
            "docs/research/a.md: broken wikilink [[kb\\example]]",
            "docs/research/a.md: broken wikilink [[esearch/example]]",
        ]))

    def test_anchored_wikilinks_match_the_exact_path(self):
        self.note("docs/archive/missing/example.md", nid="archived")
        self.note("docs/research/sub/here.md", nid="here")
        self.note("docs/research/current.md", nid="current",
                  body="[[../missing/example]] [[./missing/example]] [[/missing/example]]"
                       " [[./sub/here]] [[../research/sub/here]] [[/research/sub/here]] [[/archive/missing/example]]"
                       " [[missing/example]]\n")
        _, errors, _ = self.validate()
        self.assertEqual(sorted(errors), sorted([  # the unanchored partial path still matches by suffix
            "docs/research/current.md: broken wikilink [[../missing/example]]",
            "docs/research/current.md: broken wikilink [[./missing/example]]",
            "docs/research/current.md: broken wikilink [[/missing/example]]",
        ]))

    def test_windows_separators_resolve(self):
        self.note("docs/research/example.md", nid="example")
        self.note("docs/research/a.md", nid="a", body="[[research\\example]]\n")
        _, errors, _ = self.validate()
        self.assertEqual(errors, [])

    def test_allow_listed_break_still_matches(self):
        self.note("docs/research/a.md", nid="a", body="[[gone]] [old](gone.md)\n")
        self.write("docs/kb/known-broken.txt", "# legacy\ndocs/research/a.md: broken wikilink [[gone]]\n"
                   "docs/research/a.md: broken link (gone.md)\n")
        rc, errors, _ = self.validate()
        self.assertEqual((rc, errors), (0, []))


class NewNote(Vault):
    def new(self, *args):
        with contextlib.redirect_stdout(io.StringIO()):
            return kb.main(["kb.py", "new", *args])

    def props(self, relpath):
        _, props, _ = kb.read(os.path.join(self.repo, *relpath.split("/")))
        return props

    def test_topics_replace_the_template_list(self):
        self.new("decision", "d1", "--topics", "particles, textures")
        p = self.props("docs/kb/decisions/d1.md")
        self.assertEqual(p["topics"], ["particles", "textures"])

    def test_template_topics_stay_without_the_option(self):
        self.new("decision", "d2")
        self.assertEqual(self.props("docs/kb/decisions/d2.md")["topics"], ["engineering-decisions"])

    def test_topics_fill_an_empty_inline_list(self):
        self.new("research", "r1", "--topics", "particles")
        self.assertEqual(self.props("docs/research/r1.md")["topics"], ["particles"])

    def test_unknown_topic_is_rejected_before_writing(self):
        with self.assertRaises(SystemExit):
            self.new("decision", "d3", "--topics", "particles,not-a-topic")
        self.assertFalse(os.path.exists(os.path.join(self.repo, "docs", "kb", "decisions", "d3.md")))

    def test_titles_round_trip(self):
        for i, title in enumerate(['GW2 "AMAT"', "Key: value", "C# notes #1", "back\\slash", "it's 'quoted'",
                                   "[not a list]", "- dash", "ünïcode — dash"]):
            nid = f"t{i}"
            self.new("research", nid, "--title", title, "--topics", "particles")
            p = self.props(f"docs/research/{nid}.md")
            self.assertNotIn("__error__", p, title)
            self.assertEqual(p["title"], title)
            text = slurp(os.path.join(self.repo, "docs", "research", f"{nid}.md"))
            self.assertIn("\n# " + title + "\n", text)  # the heading keeps the plain text
        rc, errors, _ = self.validate()
        self.assertEqual((rc, errors), (0, []))

    def test_multiline_title_is_rejected(self):
        with self.assertRaises(SystemExit):
            self.new("research", "m1", "--title", "a\nb")


class YamlSubset(unittest.TestCase):
    def test_flow_list_commas_inside_quotes(self):
        p = kb.parse_props('aliases: ["Example, one", "Example two", \'it\'\'s, here\', plain]')
        self.assertEqual(p["aliases"], ["Example, one", "Example two", "it's, here", "plain"])

    def test_escaped_quote_inside_a_flow_item(self):
        self.assertEqual(kb.scalar(r'["a \", b", c]'), ['a ", b', "c"])

    def test_empty_and_single_flow_lists(self):
        self.assertEqual(kb.scalar("[]"), [])
        self.assertEqual(kb.scalar("[one]"), ["one"])

    def test_unterminated_quote_is_an_error(self):
        with self.assertRaises(ValueError):
            kb.scalar('["a, b]')

    def test_duplicate_keys_are_errors(self):
        with self.assertRaises(ValueError) as cm:
            kb.parse_props("id: a\ntype: guide\nid: b\n")
        self.assertIn("duplicate key 'id'", str(cm.exception))
        with self.assertRaises(ValueError):
            kb.parse_props("topics:\n  - a\ntopics: [b]\n")

    def test_duplicate_keys_inside_a_list_mapping_are_errors(self):
        with self.assertRaises(ValueError) as cm:
            kb.parse_props("id: a\nprovenance:\n  - source: A\n    source: B\n")
        self.assertIn("line 4: duplicate key 'source'", str(cm.exception))
        with self.assertRaises(ValueError):
            kb.parse_props("provenance:\n  - source: A\n    note: x\n    note: y\n")
        # The same key in two separate items is fine.
        p = kb.parse_props("provenance:\n  - source: A\n  - source: B\n")
        self.assertEqual(p["provenance"], [{"source": "A"}, {"source": "B"}])

    def test_null_spellings(self):
        p = kb.parse_props("a: null\nb: ~\nc: NULL\nd: 'null'\ne: \"~\"\nf: nullish\ng: [x, null, '~']\nh:\n  - ~\n  - k: Null\n")
        self.assertEqual(p, {"a": None, "b": None, "c": None, "d": "null", "e": "~", "f": "nullish",
                             "g": ["x", None, "~"], "h": [None, {"k": None}]})


class CodeRefs(unittest.TestCase):
    def test_whole_extensions(self):
        text = ("see cmake/Layers.cmake, tools/unity/Castlemist/Editor/ParticleEffects.cs:12 and src/a/b.c; "
                "include/x.h. Also src/y.cpp:40, tools/kb/kb.py and src/z.cpp.in (not a source).")
        self.assertEqual(kb.CODEREF_RE.findall(text), [
            ("cmake/Layers.cmake", ""), ("tools/unity/Castlemist/Editor/ParticleEffects.cs", "12"),
            ("src/a/b.c", ""), ("include/x.h", ""), ("src/y.cpp", "40"), ("tools/kb/kb.py", ""),
        ])

    def test_prefix_extensions_do_not_truncate(self):
        for path in ("cmake/Externals.cmake", "tools/Shaders/GW2Particle.cs", "src/fx/thing.hpp", "src/q.hlsl"):
            self.assertEqual(kb.CODEREF_RE.findall(f"`{path}`")[0][0], path)


class Migration(Vault):
    LEGACY = ("---\ntitle: Legacy note -- \"quoted\"\ndate: 2026-11-07\ndescription: shader families\n---\n\n"
              "# Legacy heading\n\nBody line one.\nRefs: src/real.cpp:1 and cmake/Layers.cmake\n")

    def test_crlf_note_keeps_its_bytes_and_gets_no_second_title(self):
        self.write("src/real.cpp", "int x;\n")
        self.write("cmake/Layers.cmake", "# x\n")
        p = self.write("docs/research/legacy.md", self.LEGACY, newline="\r\n")
        before = slurp(p, "rb")
        self.quiet(kb.migrate)
        after = slurp(p, "rb")
        first = before.index(b"\n") + 1
        self.assertTrue(after.startswith(before[:first]))
        self.assertTrue(after.endswith(before[first:]))  # original frontmatter and body, byte for byte
        inserted = after[first:len(after) - len(before) + first]
        self.assertNotIn(b"\n", inserted.replace(b"\r\n", b""))  # the file's own line ending (CRLF)
        self.assertEqual(after.count(b"\ntitle:"), 1)  # the legacy title is not repeated
        _, props, _ = kb.read(p)
        self.assertNotIn("__error__", props)
        self.assertEqual(props["id"], "legacy")
        self.assertEqual(props["title"], 'Legacy note -- "quoted"')
        self.assertEqual(props["implementation"], ["src/real.cpp", "cmake/Layers.cmake"])
        self.quiet(kb.migrate)  # a second run changes nothing
        self.assertEqual(slurp(p, "rb"), after)

    def test_note_without_frontmatter(self):
        body = "# Plain\r\n\r\ntext\r\n"
        p = self.write("docs/superpowers/plans/plain.md", body)
        self.quiet(kb.migrate)
        after = slurp(p, "rb")
        self.assertTrue(after.endswith(body.encode()))
        self.assertTrue(after.startswith(b"---\r\nid: plan-plain\r\n"))
        _, props, _ = kb.read(p)
        self.assertEqual((props["type"], props["title"], props["status"]), ("plan", "Plain", "active"))

    def test_bom_note_migrates_to_a_valid_note(self):
        self.write("src/real.cpp", "int x;\n")
        self.write("cmake/Layers.cmake", "# x\n")
        p = self.write("docs/research/bom.md", "﻿" + self.LEGACY, newline="\r\n")
        before = slurp(p, "rb")
        self.assertTrue(before.startswith(b"\xef\xbb\xbf---\r\n"))
        self.quiet(kb.migrate)
        after = slurp(p, "rb")
        first = before.index(b"\n") + 1
        self.assertTrue(after.startswith(before[:first]))  # the BOM and the opening --- stay
        self.assertTrue(after.endswith(before[first:]))  # original frontmatter and body, byte for byte
        _, props, _ = kb.read(p)
        self.assertEqual((props.get("id"), props.get("title")), ("bom", 'Legacy note -- "quoted"'))
        rc, errors, _ = self.validate()
        self.assertEqual((rc, errors), (0, []))

    def test_lf_note_stays_lf(self):
        p = self.write("docs/research/lf.md", self.LEGACY)
        self.quiet(kb.migrate)
        self.assertNotIn(b"\r", slurp(p, "rb"))


if __name__ == "__main__":
    unittest.main(verbosity=1)
