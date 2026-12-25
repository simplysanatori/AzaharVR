#!/usr/bin/env python3
"""Writes Azahar RF's mods (rfandango/azahar-rf) into the 3DS catalogue as link-only entries.

    python3 -I catalog-rf.py RF_CLONE CATALOG_MODS_JSON CATALOG_DEFAULT_CPP

Everything that names the game build (hashes, .bss) is read from each mod.ini at the pinned commit;
the SHA-256 is of the patch as committed there. No patch is copied anywhere. Re-running replaces the
"rf-" entries.
"""
import hashlib, json, subprocess, sys

COMMIT = "c6b535df8e9e157a91fa0f82ff7ab5872749cd73"
REPO = "rfandango/azahar-rf"
BASE = "src/android/app/src/main/assets/bundled_mods"

OOT = "The Legend of Zelda: Ocarina of Time 3D"
MM = "The Legend of Zelda: Majora's Mask 3D"
SM3DL = "Super Mario 3D Land"
MSR = "Metroid: Samus Returns"
MGS = "Metal Gear Solid: Snake Eater 3D"
XC = "Xenoblade Chronicles 3D"

CODE = "Conflicts with other code patches."
# the patch fills the end of the game's code, where sm3dl_fixes keeps its stubs
SMFIX = "Wider Culling and No Cutscene Bars can't be used with it."
FPS60 = "Runs the game at 60 FPS."
CAM = ("Turns the camera with the C-Stick, at 30 FPS. L-targeting, first person, cutscenes and fixed camera "
       "areas keep the game's camera. Conflicts with other code patches, 60 FPS included. Idea from Nessy's "
       "OoT3D Standalone Free Cam and the OoT3D Randomizer's free camera, and built on their findings on "
       "the game's camera.")
XCN = "Keeps characters and models at full detail at a distance."
MM_REV0 = {"label": "Rev 0", "tip": "For the original game (Rev 0).", "code_crc32": ["c75021d9"]}
MM_REV1 = {"label": "Rev 1", "tip": "For the Rev 1 game."}

# (entry id, name, title, mod folder, [title ID, last 8], patch file, notes, chip)
ENTRIES = [
    ("rf-oot3d-60fps-usa", "60 FPS", OOT, "fps60", ["00033500"], "code.ips", f"{FPS60} USA. {CODE}", None),
    ("rf-oot3d-60fps-eur", "60 FPS", OOT, "fps60", ["00033600"], "code.ips", f"{FPS60} Europe. {CODE}", None),
    ("rf-oot3d-60fps-kor", "60 FPS", OOT, "fps60", ["0008F800"], "code.ips", f"{FPS60} Korea. {CODE}", None),
    ("rf-oot3d-freecam", "Free Camera", OOT, "freecam", ["00033500", "00033600"], "code.ips",
     f"{CAM} USA and Europe.", None),
    ("rf-oot3d-freecam-kor", "Free Camera", OOT, "freecam", ["0008F800"], "code.ips", f"{CAM} Korea.", None),
    ("rf-sm3dl-60fps-usa", "60 FPS", SM3DL, "fps60", ["00054000"], "code.ips", f"{FPS60} USA. {CODE} {SMFIX}", None),
    ("rf-sm3dl-60fps-eur-jpn", "60 FPS", SM3DL, "fps60", ["00053F00", "00054100"], "code.ips",
     f"{FPS60} Europe and Japan. {CODE} {SMFIX}", None),
    ("rf-sm3dl-60fps-kor-twn", "60 FPS", SM3DL, "fps60", ["00089D00", "00089E00"], "code.ips",
     f"{FPS60} Korea and Taiwan. {CODE}", None),
    ("rf-mm3d-60fps-rev1", "60 FPS", MM, "fps60", ["00125500", "00125600"], "code.ips",
     f"{FPS60} USA and Europe. {CODE} Can't be used with Project Restoration.", MM_REV1),
    ("rf-mm3d-60fps-rev0", "60 FPS", MM, "fps60", ["00125500", "00125600"], "code_rev0.ips",
     f"{FPS60} USA and Europe. {CODE} Can't be used with Project Restoration.", MM_REV0),
    ("rf-mm3d-60fps-kor", "60 FPS", MM, "fps60", ["00185D00"], "code.ips", f"{FPS60} Korea. {CODE}", None),
    ("rf-re-revelations-60fps-usa", "60 FPS", "Resident Evil: Revelations", "fps60", ["00060200"], "code.ips",
     f"{FPS60} USA. {CODE}", None),
    ("rf-mgs3d-60fps-usa", "60 FPS", MGS, "fps60", ["00081E00"], "code.ips",
     f"{FPS60} USA. Conflicts with other code patches, 30 FPS included.", None),
    ("rf-mgs3d-30fps-usa", "30 FPS", MGS, "fps30", ["00081E00"], "code.ips",
     "Runs the game at 30 FPS. USA. Conflicts with other code patches, 60 FPS included.", None),
    # which of 001BB200 and 001BFC00 is which region isn't recorded here, so no region in the notes
    ("rf-msr-60fps", "60 FPS", MSR, "fps60", ["001BB200", "001BFB00"], "code.ips", f"{FPS60} {CODE}", None),
    ("rf-msr-60fps-001bfc00", "60 FPS", MSR, "fps60", ["001BFC00"], "code.ips", f"{FPS60} {CODE}", None),
    ("rf-luigis-mansion-60fps-usa", "60 FPS", "Luigi's Mansion", "fps60", ["001D1900"], "code.ips",
     f"{FPS60} USA. {CODE}", None),
    ("rf-theatrhythm-cc-detail-usa", "High Detail Models", "Theatrhythm Final Fantasy: Curtain Call", "nolod",
     ["000FD500"], "code.ips",
     f"Keeps all four party members as 3D models in Battle Music Stages. USA. {CODE}", None),
    ("rf-xenoblade-detail-eur", "High Detail Models", XC, "nolod", ["0F700200"], "code.ips",
     f"{XCN} Europe. {CODE}", None),
    ("rf-xenoblade-detail-jpn", "High Detail Models", XC, "nolod", ["0F700000"], "code.ips",
     f"{XCN} Japan. {CODE}", None),
]


def show(rf, path):
    return subprocess.run(["git", "-C", rf, "show", f"{COMMIT}:{path}"], check=True,
                          capture_output=True).stdout


def read_ini(text):
    out = []
    for line in text.splitlines():
        for mark in ";#":
            line = line.split(mark)[0]
        if "=" in line:
            key, value = line.split("=", 1)
            out.append((key.strip(), value.strip()))
    return out


def variant(ini, patch):
    """(exheader hashes, code hashes, bss) that RF's MatchVariant sends to this patch file."""
    one = dict(ini)
    bss = one.get("bss")
    if patch == "code.ips":
        return [one["exheader"]], [one["code_hash"]], bss
    ex, code, sizes = [], [], set()
    for key, value in ini:
        words = value.split()
        if key in ("variant", "code_variant") and words[1] == patch:
            (ex if key == "variant" else code).append(words[0])
            sizes.add(words[2] if len(words) > 2 else bss)
    assert len(sizes) == 1, (patch, sizes)
    return ex, code, sizes.pop()


def entry(rf, eid, name, title, mod, tids, patch, notes, chip):
    seen = []
    exheaders, codes = [], []
    for tid in tids:
        folder = f"{BASE}/00040000{tid}/{mod}"
        ex, code, bss = variant(read_ini(show(rf, f"{folder}/mod.ini").decode()), patch)
        sha = hashlib.sha256(show(rf, f"{folder}/{patch}")).hexdigest()
        seen.append((sha, bss))
        exheaders += [h for h in ex if h not in exheaders]
        codes += [h for h in code if h not in codes]
    assert len(set(seen)) == 1, f"{eid}: the title IDs differ: {seen}"
    sha, bss = seen[0]
    manifest = {"format": 1}
    if bss:
        manifest["bss_size"] = "0x%X" % int(bss, 0)
    manifest["exheader_sha256"] = exheaders
    manifest["code_sha256"] = codes
    out = {
        "id": eid,
        "name": name,
        "title": title,
        "title_ids": ["00040000" + t for t in tids],
        "author": "rfandango",
        "author_url": "https://github.com/rfandango",
        "licence": "GPL-3.0",
        "homepage": f"https://github.com/{REPO}",
        "verified": False,
        "source": {
            "type": "github_repo_path",
            "repo": REPO,
            "ref": COMMIT,
            "path": f"{BASE}/00040000{tids[0]}/{mod}/{patch}",
            "sha256": sha,
        },
        "install": {"rules": [{"from": patch, "to": "exefs/code.ips"}]},
        "requires": "code-manifest",
        "code_manifest": manifest,
        "notes": notes,
    }
    if chip:
        out["version_chip"] = chip
    return out


def main():
    rf, catalog, default_cpp = sys.argv[1:4]
    with open(catalog, encoding="utf-8") as f:
        before = f.read()
    data = json.loads(before)
    dump = lambda d: json.dumps(d, indent=2, ensure_ascii=False)
    assert dump(data) + "\n" == before, "mods.json would be reformatted"
    with open(default_cpp, encoding="utf-8") as f:
        cpp = f.read()
    head, rest = cpp.split('R"AZCAT(', 1)
    old, tail = rest.split(')AZCAT"', 1)
    assert json.loads(old) == data, "the compiled-in copy and the catalogue differ already"
    data["mods"] = [m for m in data["mods"] if not m["id"].startswith("rf-")]
    data["mods"] += [entry(rf, *e) for e in ENTRIES]
    with open(catalog, "w", encoding="utf-8") as f:
        f.write(dump(data) + "\n")
    with open(default_cpp, "w", encoding="utf-8") as f:
        f.write(head + 'R"AZCAT(' + dump(data) + ')AZCAT"' + tail)
    print(len(ENTRIES), "entries,", len(data["mods"]), "mods")


main()
