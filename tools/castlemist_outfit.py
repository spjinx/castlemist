"""castlemist: a GW2 equipment tab as a modular outfit fitted onto your own avatar, in one step.

    python tools/castlemist_outfit.py --character "Musa Blossom" --tab 2 --avatar <your avatar .fbx>
           --out <folder> --key-name "<GW2 API key name>" [--dat <Gw2.dat>] [--body <mesh>]
           [--subdivide N] [--skirt-drop K] [--own-piece SLOT=Mesh[:n][,Mesh..]]...
           [--blender <blender.exe>] [--cli <gw2dat_cli.exe>]

1. `gw2dat_cli character`: the tab's equipment (through the saved GW2 API key, --key-name)
2. `gw2dat_cli character-assemble --metres --weapons none`: GW2's body and each armor piece on GW2's
   skeleton, one .glb each (<out>/parts)
3. tools/blender/castlemist_bodyfit.py: every piece fitted onto the avatar's body and rigged to its
   armature (<out>/outfit: <avatar>_body.fbx with the GW2Discard UV map, pieces/*.fbx, Textures/,
   materials.json, outfit.json)

Then in Unity: copy <out>/outfit under Assets, select the avatar and outfit.json, and run Castlemist >
Avatar > Wear GW2 Outfit. Re-running a step replaces its output.
"""
import argparse, json, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)


def find_blender(given):
    if given:
        return given
    root = r"C:\Program Files\Blender Foundation"
    if os.path.isdir(root):
        for d in sorted(os.listdir(root), reverse=True):
            exe = os.path.join(root, d, "blender.exe")
            if os.path.exists(exe):
                return exe
    raise SystemExit("Blender not found: pass --blender")


def run(cmd, log):
    print(">", " ".join('"%s"' % c if " " in c else c for c in cmd), flush=True)
    with open(log, "w", encoding="utf-8") as f:
        r = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT)
    if r.returncode != 0:
        tail = open(log, encoding="utf-8", errors="replace").read()[-1500:]
        raise SystemExit("failed (%d), see %s:\n%s" % (r.returncode, log, tail))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--character", required=True)
    ap.add_argument("--tab", type=int, required=True, help="equipment tab (1-based, as in game)")
    ap.add_argument("--avatar", required=True, help="your avatar's .fbx (its body and armature)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--key-name", required=True, help="the saved GW2 API key's name")
    ap.add_argument("--dat", default=os.environ.get("GW2_DAT"), required=not os.environ.get("GW2_DAT"),
                    help="the Gw2.dat to read (default: $GW2_DAT)")
    ap.add_argument("--body", default="", help="the avatar's body mesh (default: its largest Body* mesh)")
    ap.add_argument("--subdivide", type=int, default=1, help="times every armor edge is split before the fit")
    ap.add_argument("--skirt-drop", type=float, default=1.3, help="how much longer skirts / coat tails hang")
    ap.add_argument("--own-piece", action="append", default=[],
                    help="SLOT=Mesh[:n][,Mesh..]: meshes of the avatar's own stand in for that slot's GW2 piece")
    ap.add_argument("--blender", default="")
    ap.add_argument("--cli", default=os.path.join(REPO, "build", "release", "bin", "gw2dat_cli.exe"))
    a = ap.parse_args()

    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    manifest = os.path.join(out, "manifest.json")
    parts = os.path.join(out, "parts")
    outfit = os.path.join(out, "outfit")

    run([a.cli, "character", "--key-name", a.key_name, "--character", a.character, "--tab", str(a.tab),
         "--dat", a.dat, "--out", manifest], os.path.join(out, "1_character.log"))
    run([a.cli, "character-assemble", "--manifest", manifest, "--dat", a.dat, "--out", parts, "--metres",
         "--weapons", "none", "--infusion", "0"], os.path.join(out, "2_assemble.log"))
    # a holographic piece's dye: taken as its fourth dye channel (the shader reads one dye at
    # dyedot; which channel that is has not been checked against the game)
    holo = "#FF9303"
    for p in json.load(open(manifest, encoding="utf-8")).get("pieces", []):
        if "Holographic" in p.get("skin_name", "") and len(p.get("dyes", [])) > 3:
            holo = p["dyes"][3]["rgb"]
            break
    fit = [find_blender(a.blender), "-b", "--factory-startup", "--python",
           os.path.join(HERE, "blender", "castlemist_bodyfit.py"), "--", "--avatar", os.path.abspath(a.avatar),
           "--parts", parts, "--out", outfit, "--subdivide", str(a.subdivide), "--skirt-drop", str(a.skirt_drop)]
    fit += ["--holo-color", holo]
    for spec in a.own_piece:
        fit += ["--own-piece", spec]
    if a.body:
        fit += ["--body", a.body]
    run(fit, os.path.join(out, "3_fit.log"))

    o = json.load(open(os.path.join(outfit, "outfit.json"), encoding="utf-8"))
    print("outfit:", outfit)
    for p in o["pieces"]:
        print("  %-10s %-34s hides %s" % (p["slot"], p["item"], ", ".join(p["hides"]) or "-"))
    print("Unity: copy the outfit folder under Assets, select the avatar + outfit.json,"
          " Castlemist > Avatar > Wear GW2 Outfit")


if __name__ == "__main__":
    main()
