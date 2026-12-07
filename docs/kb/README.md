---
id: kb-readme
type: guide
title: "Knowledge vault: how it works"
topics:
  - tooling
---

# Knowledge vault

`docs/` is an Obsidian vault and the single source of truth for Castlemist
research. Open the `docs` folder as a vault in Obsidian, or read the files
directly: any tool can use it through the filesystem, no MCP server needed.

- `research/` — reverse-engineering notes (one per format or system). Existing
  notes keep their content and their legacy `name`/`description`/`metadata`
  properties; the vault properties were added in front of them.
- `superpowers/plans`, `superpowers/specs` — design plans and specs.
- `kb/topics/` — one hub per topic, with a generated table of the notes that
  carry that topic.
- `kb/experiments/`, `kb/samples/`, `kb/unknowns/`, `kb/backlog/`,
  `kb/decisions/` — new structured notes, created from `kb/templates/`.
- `kb/bases/` — Obsidian Bases views (tables over the properties). Optional:
  everything they show is also in the properties and the topic hubs.

Defects and engineering findings are **not** kept here. A research decision note may
point to an engineering decision record with `adr:`.

## Properties

Every note has `id` (kebab-case, unique, never changed once set), `type` and
`topics` (from the list below). Only the guide pages listed in `EXEMPT` in
`tools/kb/kb.py` (`docs/*.md` guides and `research/README.md`) may have no
properties. Required properties must be filled in, with the right shape (a
single value, or a list for `topics`, `provenance`, `implementation`,
`samples`, `archive_ids`); `implementation: []` and `samples: []` are allowed.
A key written twice is an error. Additional required properties by type:

| type | required |
|---|---|
| research | `confidence`, `validation`, `provenance`, `implementation`, `samples` |
| experiment | `status`, `date`, `samples` |
| sample | `archive_ids` (fileId and the baseId seen with a stated dat version), `kind` |
| unknown-field | `format`, `field`, `status`, `confidence` |
| question | `status`, `priority` |
| decision | `status` |
| topic, plan, spec, guide | — |

- `confidence`: unassessed · low · medium · high · confirmed
- `validation`: unassessed · unvalidated · partially-validated · validated · refuted
- `implementation`: repository paths of the code that implements or uses the
  note (`src/...`, `tools/...`). The validator fails if a path does not exist.
- `samples`: ids of `sample` notes, or archive ids written as `fileId:<n>`.
  Prefer fileIds: baseIds and MFT indices move when the game updates.
- `provenance`: where each claim came from (binary function or address,
  RenderDoc capture, archive sample, combat log, external documentation).

Legacy notes were migrated with `confidence: unassessed` and
`validation: unassessed`: nobody has re-checked them yet. Raise those values
only with evidence written in the note.

Topics: archive-structures, binary-formats, chunk-definitions, unknown-fields,
asset-dependencies, character-assembly, skeletons-rigs, animation,
professions-skills, equipment, materials-shaders, textures, particles,
visual-effects, audio, terrain-world, unity, blender, vrchat-avatars,
vrchat-worlds, performance, experiments, engineering-decisions, backlog,
tooling.

## Links

Use `[[note-name]]` (file name without `.md`), `[[folder/note-name]]` (a vault
path, checked folder by folder) or relative Markdown links (`%20` for a space;
the letter case must match the file).
Refer to code as `src/path/file.cpp:123`; the validator warns when the line no
longer exists.

## Commands

```
python tools/kb/kb.py new research gw2-example --topics particles,textures --title "Example"
python tools/kb/kb.py index      # refresh the topic hub tables
python tools/kb/kb.py validate   # schema, duplicate ids, broken links, missing code paths
```

Run `index` and `validate` before committing a vault change. `validate`
exits non-zero on errors; warnings (for example a code line that moved) do not
fail it.
