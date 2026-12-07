---
id: spec-2026-11-04-class-fx-design
type: spec
title: "Class FX: every profession's skill effects on Musa"
topics:
  - professions-skills
  - visual-effects
status: active
---

# Class FX: every profession's skill effects on Musa

Date: 2026-11-04. Builds on the skill-effects stages (2026-10-22-skill-effects-design.md) and the
particle browser (2026-10-29). Goal: each profession's skills, all specs, as linked effect
packages (particles, mesh particles, effect models, sounds, decals, light sprites) in
`AV2024_Unity2022_Jan25`, toggled from a VRCFury menu on Musa. Guardian first, then the
other professions one at a time with the same tools.

## What links where (measured 2026-11-04)

- One codename namespace per spec. Guardian, from the API's skill ids against the dat's type-64
  objects: core `haniV.` (313 skill objects), Dragonhunter `Lyg/J.` (52), Firebrand `Bp5rI.`
  (137), Willbender `tI7gC.` (40), Luminary `76Y8s.` (76).
- A spec's effects are NOT one namespace. Dragonhunter's 54 skill→effect links land in 9
  namespaces (32 in `7qs8v.`, core Guardian's; then `f4fLC.` 9, `lxBkf.` 6, ...).
- Skills point at other objects too: type 377 (facts), 77 (buffs), 65 (bars), 375 (an 80-byte
  object naming a core skill), 160, 199 (Dragonhunter `Lyg/J.GCMsn`: its own MODL + AMSP, so an
  asset carrier, likely a trap or projectile), 133 (points at skills).
- Content type 100 (AnimationListenerDef) has only 28 objects, per race/body: animation triggers
  → effects, generic (footsteps, swings), not per skill.
- Most per-skill effects are still played by server id (Firebrand: 51 of 68). Only arcdps logs
  pair those; Elite Insights' GUID table names some.

## Stage A: profession export (`skillfx-export --profession NAME`)

- **Specs.** The API (`/v2/professions/NAME`, `/v2/skills`) gives each skill's specialization;
  each spec's namespace is the majority namespace of its skills (as `build_skill_set` does for
  `--seed`). Core = specialization 0. `--seed` keeps working for one namespace.
- **Per skill** (unchanged): content-linked effects, compound trees expanded, related skills,
  applied boons. **New:** objects reached from the skill (depth 2, not through other skills)
  that carry a MODL or AMSP are listed as `assets` with their type, and their models export like
  effect models. Buffs (type 77) the skill applies are followed for their effects
  (`source: "buff"`).
- **Sounds.** Every effect or asset AMSP script is written once to `sounds/<script>/`
  (sidecar + MP3/Ogg), the same sidecar format as model sounds (sound_export.h); effects name
  their `sound_folder`.
- **Unlinked bin, per profession.** One pass over every skill in the dat records which skill
  namespaces link into each effect namespace. A namespace is the profession's when at least 90%
  of its linking skills are the profession's. Its effects no skill (and no log) reached go to
  `unlinked/`.
- **Logs.** Pairing keeps the player whose profession matches (Guardian = 1), any spec; each
  pairing lands on the skill's spec.
- **Layout.** `<out>/profession.json` (specs: id, name, elite, namespace, skill folders);
  `<spec>/skills/<id>-<slug>/skill.json`; `models/<id>/` and `sounds/<id>/` shared by all specs;
  `unlinked/unlinked.json`. skill.json gains `slot`, `type`, `weapon` from the API (menu grouping).

## Stage B: Unity, AV2024

- `CastlemistSkillFx` importer reads `profession.json`: one prefab per skill (particle systems
  via ParticleEffects with `Fit()`, effect models, AudioSources from the sound sidecars, light
  sprites), grouped per spec.
- Menu generator on Musa: VRCFury toggles `Guardian/<Spec>/<Weapon|Heal|Utility|Elite|Virtues|
  Mechanic>/<Skill>`, an optional exclusive tag, a performance report per toggle.
- Applied in place in the open project (no re-import cycles).

## Stage C: cast animations (research first)

Skill → cast animation through the animation state machine (docs/research/gw2-anim-blend-trees.md).
Only after the link is proven in data.

## Open

- Missiles (MslCliMissile, arcdps statechanges 57–59, 78) are not read yet; type 199 may be them.
- Trait procs: their skills sit in the same namespaces and export like skills; no separate menu.
