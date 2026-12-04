"""Build a standalone Skyrim projectile spell package from a v1 author manifest."""
import argparse
import bisect
import io
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import zipfile

import SpellRecords as esp
from BuildHawkNif import parse_nif


def bake(track):
    """Resample an authored loop in normalized time, including the closing segment."""
    keys = track["keys"]
    count = track["sampleCount"]
    if type(count) is not int or not 2 <= count <= 256:
        raise ValueError("sampleCount must be an integer in 2..256")
    if len(keys) < 2 or any(len(k) != 2 or any(type(v) not in (int, float) or not math.isfinite(v)
                                               for v in k) for k in keys):
        raise ValueError("expected finite [phase, degrees] keys")
    phases = [k[0] for k in keys]
    if phases[0] != 0 or phases[-1] >= 1 or any(a >= b for a, b in zip(phases, phases[1:])):
        raise ValueError("phases must increase from 0 to below 1")
    if any(abs(angle) > 360 for _, angle in keys):
        raise ValueError("key angles must be within -360..360 degrees")
    loop = keys + [[1, keys[0][1]]]
    samples = []
    for frame in range(count):
        phase = frame / count
        index = bisect.bisect_right(phases, phase) - 1
        (start, a), (end, b) = loop[index:index + 2]
        samples.append(round(a + (b - a) * (phase - start) / (end - start), 6))
    return {key: track[key] for key in ("node", "axis", "frequencyHz")} | {"samplesDeg": samples}


def build(manifest, validator):
    spec = json.loads(manifest.read_text(encoding="utf-8"))
    if type(spec["schemaVersion"]) is not int or spec["schemaVersion"] != 1:
        raise ValueError("unsupported schemaVersion")
    edid = spec["id"]
    if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]{0,63}", edid):
        raise ValueError("id must be an ASCII editor identifier")
    name = spec["name"]
    if not name or "\x00" in name:
        raise ValueError("invalid spell name")
    forms = [spec["forms"][key] for key in ("projectile", "effect", "spell")]
    if any(type(n) is not int or not 0x800 <= n <= 0xfff for n in forms) or len(set(forms)) != 3:
        raise ValueError(f"{edid}: distinct ESL form IDs in 2048..4095 required, got {forms}")
    model = (manifest.parent / spec["model"]).read_bytes()
    nif = parse_nif(model)
    if (nif["user_ver"], nif["user_ver2"]) != (12, 100):
        raise ValueError("model must use the SSE NIF format")
    names = {nif["strings"][struct.unpack_from("<i", data)[0]] for tag, data in nif["blocks"][1:] if tag == "NiNode"}
    profile = dict(spec["profile"])
    profile["projectile"] = f"{edid}.esp|0x{forms[0]:06X}"
    animations = list(profile.get("nodeAnimations", []))
    animations.extend(bake(track) for track in spec.get("clip", []))
    if animations:
        for track in animations:
            if track["node"] not in names:
                raise ValueError(f"missing animation pivot {track['node']} in {spec['model']}")
        profile["nodeAnimations"] = animations
    wings = profile.get("wingAnimation", {})
    if wings.get("enabled"):
        pivots = [wings.get(key, default) for key, default in (
            ("bodyNode", "BirdOPreyBody01"), ("leftInnerNode", "bopWingL05"),
            ("leftOuterNode", "bopWingL06"), ("rightInnerNode", "bopWingR05"), ("rightOuterNode", "bopWingR06"))]
        if set(pivots) - names or set(pivots) & {t["node"] for t in animations}:
            raise ValueError("wing animation needs dedicated pivots present in the model")
    profile_data = (json.dumps({"schemaVersion": 1, "projectiles": [profile]}, indent=2, allow_nan=False) + "\n").encode()
    with tempfile.TemporaryDirectory() as work:
        candidate = Path(work) / f"{edid}.json"
        candidate.write_bytes(profile_data)
        subprocess.run([validator, candidate], check=True)

    proj, effect, spell = [0x01000000 | n for n in forms]
    model_path = f"{edid}\\{edid}.nif"
    bounds = spec["bounds"]
    if len(bounds) != 6 or any(type(v) is not int or not -32768 <= v <= 32767 for v in bounds) or any(
        lo > hi for lo, hi in zip(bounds[:3], bounds[3:])
    ):
        raise ValueError("invalid six-component model bounds")
    cost, damage = spec["cost"], spec["damage"]
    if type(cost) is not int or not 0 <= cost <= 65535 or type(damage) not in (int, float) or not 0 <= damage <= 65535:
        raise ValueError("cost and damage must be in 0..65535")
    records = [
        ("MGEF", esp.build_fire_effect(effect, edid, name, proj, "", explosion=0,
                                        description="Deals <mag> points of fire damage.")),
        ("SPEL", esp.build_fire_spell(spell, edid, name, effect, cost=cost, magnitude=damage)),
        ("PROJ", esp.build_fire_projectile(proj, edid, name, model_path, bounds, explosion=0)),
    ]
    header = esp.sub("HEDR", struct.pack("<fII", 1.70, 6, max(forms) + 1))
    header += esp.sub("MAST", esp.zstr("Skyrim.esm")) + esp.sub("DATA", bytes(8))
    plugin = esp.rec("TES4", 0, header, flags=0x200) + b"".join(esp.grup_top(*r) for r in records)
    files = {f"{edid}.esp": plugin, f"meshes/{edid}/{edid}.nif": model,
             f"SKSE/Plugins/Firebird/{edid}.json": profile_data}
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as archive:
        for path, data in files.items():
            archive.writestr(zipfile.ZipInfo(path), data, zipfile.ZIP_DEFLATED)
    return out.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--validator", type=Path, default=Path(__file__).resolve().parents[1] /
                        "build/windows/x64/releasedbg/Firebird.ValidateProfile.exe")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        data = build(args.manifest, args.validator.resolve())
        if args.check:
            if args.output.read_bytes() != data:
                raise ValueError("archive differs from manifest")
        else:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as temp:
                path = Path(temp.name)
            try:
                path.write_bytes(data)
                os.replace(path, args.output)
            finally:
                path.unlink(missing_ok=True)
    except (ValueError, KeyError, TypeError, IndexError, OSError, struct.error, subprocess.CalledProcessError) as err:
        parser.exit(1, f"{args.manifest}: {err}\n")


if __name__ == "__main__":
    main()
