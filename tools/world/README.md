# tools/world

Small tools around map data: measurement programs, checks of an exported map,
and speed comparisons. The scripts say in their first lines what they do.

What the `world` layer reads is checked against the map files themselves and the
rules of the game's own program: `tests/test_world_dat.cpp`, explained in
[gw2-world-frame.md](../../docs/research/gw2-world-frame.md). (Until 2026-12-31 a
script here made reference numbers with T3D, the viewer that showed these maps
first. The checks that replaced them look at every sample, prop and hull instead
of a few.)

## Measurement programs (`measure_terrain.cpp`, `measure_materials.cpp`)

The C++ measurements behind the note's §3 (chunk layout and placement
hypotheses) and §4 (terrain materials, pages, the page-seam orientation
test). They read the maps from the dat with castlemist's own parser and print
numbers only. Off by default; build and run with:

```bash
cmake --preset debug -DCASTLEMIST_WORLD_MEASURE=ON
cmake --build --preset debug --target world_measure_terrain world_measure_materials
./build/debug/bin/world_measure_terrain.exe   "$GW2_TEST_DAT" dumps/packfile/gw2_packfile.json 192711 191000 1151420
./build/debug/bin/world_measure_materials.exe "$GW2_TEST_DAT" dumps/packfile/gw2_packfile.json 192711 191000 1151420
```

What each line means is in the program's header comment and in the note's
"Evidence base" subsections of §3 and §4.

`world_measure_materials` has two options, given before the map ids:

- `--tiling-only`: print each map's `census` lines (the `tiling` bytes per
  terrain shader) and skip the page decode. Fast enough for every map.
- `--bake <dir>`: also write two pictures of the map's ground,
  `map_<id>_fixed8.ppm` (8 repeats on every chunk) and `map_<id>_stored.ppm`
  (each chunk's stored repeats). They are game data: do not commit them.
