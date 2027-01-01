# Documentation

## New here? Start with these

| document | covers |
| -------- | ------ |
| [get-started/](get-started/index.md) | install, first run, your files, building from source |
| [struct-template.md](struct-template.md) | making `gw2_packfile.json` from `Gw2-64.exe` with `gw2dat_cli gen-template`; Ghidra + PyGhidra or IDA as fallbacks |
| [using/](using/index.md) | the main window, viewers, tools and exports |
| [cli/](cli/index.md) | the command line, by task |
| [blender/](blender/index.md) | Blender: install, opening exports, the scripts |
| [compatibility/](compatibility/index.md) | third-party Unity tools: what Castlemist uses |
| [help/](help/index.md) | troubleshooting and FAQ |
| [unity/](unity/README.md) | models, maps and characters in Unity and VRChat |

## Research knowledge vault

`docs/` is an Obsidian vault: open this folder as a vault, or read the files
directly. Research notes carry structured properties (confidence, validation,
provenance, samples, implementation paths) and are grouped by topic hubs in
[kb/topics](kb/topics/). How it works and the property schema:
[kb/README.md](kb/README.md). Check it with `python tools/kb/kb.py validate`
(also the `kb_validate` ctest).

## Working on castlemist

| document | read it when |
| -------- | ------------ |
| [architecture.md](architecture.md) | before adding anything -- which layer owns what, and the one rule (extraction on a worker thread, rendering on the UI thread) that shapes the rest |
| [building.md](building.md) | first build, or when a build fails in a way the compiler will not explain |
| [testing.md](testing.md) | writing a test, or working out why one skipped instead of running |
| [generating-data.md](generating-data.md) | the index, struct template, string keys and Bink runtime that unlock features |
| [startup-speed.md](startup-speed.md) | changing what the app does at its start: the steps, their time and memory, and how to measure them |
| [texture-index.md](texture-index.md) | querying the index's texture surface and mip-level tables, and how a build fills them |

## The formats

[research/](research) is where the reverse-engineering lives -- hundreds of notes on
the dat codec, the texture containers, model geometry and skinning, map terrain
and lighting, the shader cache, the string-table encryption, and the client's
own login and network layers.

Read [research/README.md](research/README.md) for the index. Two rules of thumb
for keeping them useful:

**A format fact belongs next to the code that depends on it.** The comment in
`packfile.cpp` saying pointer width comes from the version word is worth more
than the same sentence in a document nobody opens. The notes hold the
*investigation*: what was tried, what was measured, what turned out to be a
dead end.

**Say why, not just what.** "Opaque materials are alpha-cutout at 0.25 and the
output alpha is a stencil id" is the fact. That treating it as opacity is what
made every model look see-through is the reason anyone will ever need the fact.
