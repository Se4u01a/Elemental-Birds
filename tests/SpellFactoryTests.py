"""Exercise the author CLI, packaged form links and failure before replacement."""
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from BuildSpell import build
from BuildRingNif import build as ring_mesh


def main():
    validator = Path(sys.argv[1]).resolve()
    source = ROOT / "examples/ArcRing/ArcRing.json"
    assert source.with_suffix(".nif").read_bytes() == ring_mesh()
    data = build(source, validator)
    assert build(source, validator) == data
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        assert len(archive.namelist()) == 3
        profile, = json.loads(archive.read("SKSE/Plugins/Firebird/ArcRing.json"))["projectiles"]
        assert profile["projectile"] == "ArcRing.esp|0x000800"
        samples = profile["nodeAnimations"][1]["samplesDeg"]
        assert (len(samples), samples[0], samples[8], samples[24]) == (32, 0, 16, -16)
        blob = archive.read("ArcRing.esp")
        offset = 24 + struct.unpack_from("<I", blob, 4)[0]
        records = {}
        while offset < len(blob):
            assert blob[offset:offset + 4] == b"GRUP"
            end = offset + struct.unpack_from("<I", blob, offset + 4)[0]
            tag, size, _, fid = struct.unpack_from("<4sIII", blob, offset + 24)
            pos = offset + 48
            assert pos + size == end
            fields = {}
            while pos < end:
                key, n = struct.unpack_from("<4sH", blob, pos)
                fields.setdefault(key, []).append(blob[pos + 6:pos + 6 + n])
                pos += 6 + n
            records[tag] = (fid, fields)
            offset = end
        projectile, fields = records[b"PROJ"]
        path = fields[b"MODL"][0].rstrip(b"\0").decode().replace("\\", "/")
        assert archive.read("meshes/" + path) == ring_mesh()
        effect, fields = records[b"MGEF"]
        assert struct.unpack_from("<I", fields[b"DATA"][0], 0x48)[0] == projectile
        assert records[b"SPEL"][1][b"EFID"][0] == struct.pack("<I", effect)
    with tempfile.TemporaryDirectory() as work:
        manifest = Path(work) / "Bad.json"
        output = Path(work) / "previous.zip"
        output.write_bytes(data)
        for key, value in (("schemaVersion", 2), ("forms", {"projectile": 2048, "effect": 2048, "spell": 2050}),
                           ("clip", [{"node": "Missing", "axis": "X", "frequencyHz": 1,
                                      "keys": [[0, 0], [0.5, 5]], "sampleCount": 8}]),
                           ("profile", {"flight": {"turnRateDegPerSec": -1}})):
            spec = json.loads(source.read_text())
            spec["model"] = str(source.with_suffix(".nif"))
            spec[key] = value
            manifest.write_text(json.dumps(spec))
            result = subprocess.run([sys.executable, ROOT / "tools/BuildSpell.py", manifest, output,
                                     "--validator", validator], capture_output=True)
            assert result.returncode == 1 and output.read_bytes() == data, key

        # P2-10: Reject NIFs with truncated footer, trailing garbage, or out-of-range root indices.
        valid_nif = source.with_suffix(".nif").read_bytes()
        for label, bad_nif in (
            ("truncated_footer", valid_nif[:-2]),
            ("trailing_garbage", valid_nif + b"\x00\x00"),
            ("bad_root_index", valid_nif[:-4] + struct.pack("<i", 999)),
        ):
            bad_model = Path(work) / f"{label}.nif"
            bad_model.write_bytes(bad_nif)
            spec = json.loads(source.read_text())
            spec["model"] = str(bad_model)
            manifest.write_text(json.dumps(spec))
            result = subprocess.run([sys.executable, ROOT / "tools/BuildSpell.py", manifest, output,
                                     "--validator", validator], capture_output=True)
            assert result.returncode == 1 and output.read_bytes() == data, label

        # P3-04: ValidateProfile accepts full runtime bundles (presets + guardians) by default and INI via --ini.
        bundle_path = Path(work) / "Bundle.json"
        bundle_path.write_text(json.dumps({
            "schemaVersion": 1,
            "presets": {
                "base_bird": {
                    "flight": {"turnRateDegPerSec": 180.0, "accelerateToSpeed": 900.0}
                }
            },
            "projectiles": [
                {"projectile": "ArcRing.esp|0x000800", "extends": "base_bird"}
            ],
            "guardians": [
                {
                    "enhancementEffect": "ArcRing.esp|0x000801",
                    "attackSpell": "ArcRing.esp|0x000802",
                    "spawnIntervalSec": 2.0,
                    "enemyRadius": 1200.0
                }
            ]
        }), encoding="utf-8")
        res_bundle = subprocess.run([validator, bundle_path], capture_output=True, text=True)
        assert res_bundle.returncode == 0, res_bundle.stderr
        res_ini = subprocess.run([validator, "--ini", ROOT / "config/Firebird.ini"], capture_output=True, text=True)
        assert res_ini.returncode == 0, res_ini.stderr
    print("SpellFactoryTests: all contracts passed")


if __name__ == "__main__":
    main()
