#!/usr/bin/env python3
"""Fast (<1s) repository invariant checks for Firebird."""

from __future__ import annotations

import importlib.util
import json
import math
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKYRIM_TOOLS_ESPSCAN = Path(r"D:\Games\SkyrimTools\scripts\esp\espscan.py")

SKIP_FILES = {
    "compile_commands.json",
}

SKIP_DIRS = {
    ".git",
    ".xmake",
    "archive",
    "build",
    "dist",
    "__pycache__",
    ".vs",
    ".vscode",
    ".cache",
    "barn owls (se-ae)-161267-1-1760188473",
}

LF_EXTS = {
    ".h",
    ".hpp",
    ".c",
    ".cpp",
    ".ixx",
    ".py",
    ".lua",
    ".md",
    ".json",
    ".yml",
    ".yaml",
    ".toml",
    ".psc",
}
LF_NAMES = {".gitignore", ".gitattributes", ".editorconfig", "pre-commit"}
CRLF_EXTS = {".ps1", ".ini"}

FORBIDDEN_DOMAIN_PATTERNS = [
    (re.compile(r"\bRE::"), "RE:: engine symbol"),
    (re.compile(r"\bSKSE::"), "SKSE:: runtime symbol"),
    (re.compile(r"\bREL::"), "REL:: relocation symbol"),
    (re.compile(r"\bREX::"), "REX:: runtime symbol"),
    (re.compile(r'#\s*include\s*[<"](?:RE|SKSE|REL|REX)/'), "CommonLib header include"),
    (re.compile(r'#\s*include\s*[<"]PCH\.h[>"]'), "PCH.h include"),
    (re.compile(r'#\s*include\s*[<"][Ww]indows\.h[>"]'), "Windows.h include"),
]

FORBIDDEN_C_ABI_PATTERNS = FORBIDDEN_DOMAIN_PATTERNS + [
    (re.compile(r"\bstd::"), "C++ std:: symbol in C-ABI header"),
    (re.compile(r"^\s*(?:export\s+)?module\b", re.MULTILINE), "C++20/23 module declaration in public header"),
    (re.compile(r"^\s*import\s+", re.MULTILINE), "C++20/23 module import in public header"),
]

FORBIDDEN_BUILDER_PATTERNS = FORBIDDEN_DOMAIN_PATTERNS + [
    (re.compile(r"^\s*(?:export\s+)?module\b", re.MULTILINE), "C++20/23 module declaration in public header"),
    (re.compile(r"^\s*import\s+", re.MULTILINE), "C++20/23 module import in public header"),
]

VALID_INI_KEYS = {
    "MaxActiveBirds": (1, 256),
    "MaxPlayerPatrols": (1, 256),
    "SlotsPerProjectile": (1, 256),
    "TotalSlots": (1, 2048),
    "ClonesPerFrame": (1, 32),
    "CloneBudgetMs": (1, 100),
    "IdlePoolSeconds": (1, 3600),
    "VerboseLog": (0, 1),
}

FORM_SPEC_RE = re.compile(r"^([^|]+\.(?:esp|esm|esl))\|(?:0[xX])?([0-9a-fA-F]{1,6})$", re.IGNORECASE)


def iter_repo_files() -> list[Path]:
    result: list[Path] = []
    for path in ROOT.rglob("*"):
        if any(part in SKIP_DIRS for part in path.relative_to(ROOT).parts):
            continue
        if path.is_file() and path.name not in SKIP_FILES:
            result.append(path)
    return sorted(result)


def check_domain_isolation(errors: list[str]) -> None:
    domain_dir = ROOT / "src" / "domain"
    if not domain_dir.is_dir():
        errors.append("Missing pure domain directory: src/domain")
        return

    files = sorted(domain_dir.rglob("*"))
    domain_sources = [p for p in files if p.is_file() and p.suffix in {".ixx", ".h", ".hpp", ".cpp"}]
    if not domain_sources:
        errors.append("src/domain contains no C++ source/module files")
        return

    for path in domain_sources:
        text = path.read_text(encoding="utf-8")
        rel = path.relative_to(ROOT).as_posix()
        for pattern, desc in FORBIDDEN_DOMAIN_PATTERNS:
            if pattern.search(text):
                errors.append(f"Domain isolation violation in {rel}: found {desc}")


def check_public_api_abi(errors: list[str]) -> None:
    c_header = ROOT / "include" / "Firebird" / "FirebirdAPI.h"
    builder_header = ROOT / "include" / "Firebird" / "FirebirdBuilder.hpp"
    psc_path = ROOT / "scripts" / "source" / "FirebirdAPI.psc"
    papyrus_cpp = ROOT / "src" / "PapyrusApi.ixx"

    if not c_header.is_file():
        errors.append("Missing public C-ABI header: include/Firebird/FirebirdAPI.h")
    else:
        c_text = c_header.read_text(encoding="utf-8")
        for pattern, desc in FORBIDDEN_C_ABI_PATTERNS:
            if pattern.search(c_text):
                errors.append(f"Public C-ABI violation in include/Firebird/FirebirdAPI.h: found {desc}")

    if not builder_header.is_file():
        errors.append("Missing public C++ builder header: include/Firebird/FirebirdBuilder.hpp")
    else:
        b_text = builder_header.read_text(encoding="utf-8")
        for pattern, desc in FORBIDDEN_BUILDER_PATTERNS:
            if pattern.search(b_text):
                errors.append(f"Public SDK violation in include/Firebird/FirebirdBuilder.hpp: found {desc}")

    if not psc_path.is_file():
        errors.append("Missing Papyrus header script: scripts/source/FirebirdAPI.psc")
    elif not papyrus_cpp.is_file():
        errors.append("Missing Papyrus native bridge: src/PapyrusApi.ixx")
    else:
        psc_fns = set(re.findall(r"Function\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(", psc_path.read_text(encoding="utf-8")))
        cpp_fns = set(re.findall(r'RegisterFunction\(\s*"([A-Za-z_][A-Za-z0-9_]*)"', papyrus_cpp.read_text(encoding="utf-8")))
        if not psc_fns:
            errors.append("scripts/source/FirebirdAPI.psc declares no native functions")
        elif psc_fns != cpp_fns:
            missing_cpp = sorted(psc_fns - cpp_fns)
            missing_psc = sorted(cpp_fns - psc_fns)
            errors.append(
                f"Papyrus API mismatch between FirebirdAPI.psc and PapyrusApi.ixx "
                f"(missing in C++: {missing_cpp}, missing in PSC: {missing_psc})"
            )


def check_encoding_and_eol(files: list[Path], errors: list[str]) -> None:
    for path in files:
        rel = path.relative_to(ROOT).as_posix()
        ext = path.suffix.lower()
        name = path.name
        is_lf = ext in LF_EXTS or name in LF_NAMES
        is_crlf = ext in CRLF_EXTS
        if not (is_lf or is_crlf):
            continue

        raw = path.read_bytes()
        if raw.startswith(b"\xef\xbb\xbf"):
            errors.append(f"UTF-8 BOM forbidden: {rel}")
        try:
            raw.decode("utf-8")
        except UnicodeDecodeError as exc:
            errors.append(f"Invalid UTF-8 in {rel}: {exc}")
            continue

        if ext == ".ps1":
            non_ascii = [b for b in raw if b >= 0x80]
            if non_ascii:
                errors.append(f"PowerShell 5.1 script must be pure ASCII: {rel}")

        if is_lf and b"\r" in raw:
            errors.append(f"Expected LF-only line endings in {rel}")
        if is_crlf:
            stripped = raw.replace(b"\r\n", b"")
            if b"\n" in stripped or b"\r" in stripped:
                errors.append(f"Expected CRLF line endings in {rel}")


def check_configs(errors: list[str]) -> None:
    ini_path = ROOT / "config" / "Firebird.ini"
    if not ini_path.is_file():
        errors.append("Missing config/Firebird.ini")
    else:
        for idx, line in enumerate(ini_path.read_text(encoding="utf-8").splitlines(), start=1):
            clean = line.split(";", 1)[0].split("#", 1)[0].strip()
            if not clean or clean.startswith("["):
                continue
            if "=" not in clean:
                errors.append(f"config/Firebird.ini:{idx}: missing '='")
                continue
            key, val = (part.strip() for part in clean.split("=", 1))
            if key not in VALID_INI_KEYS:
                errors.append(f"config/Firebird.ini:{idx}: unknown key '{key}'")
                continue
            try:
                num = int(val)
            except ValueError:
                errors.append(f"config/Firebird.ini:{idx}: non-integer value '{val}' for '{key}'")
                continue
            lo, hi = VALID_INI_KEYS[key]
            if not (lo <= num <= hi):
                errors.append(f"config/Firebird.ini:{idx}: '{key}={num}' out of range [{lo}, {hi}]")

    json_dir = ROOT / "config" / "Firebird"
    if not json_dir.is_dir():
        errors.append("Missing config/Firebird directory")
        return

    json_files = sorted(json_dir.glob("*.json"))
    if not json_files:
        errors.append("No JSON profile files found in config/Firebird/")
        return

    for path in json_files:
        rel = path.relative_to(ROOT).as_posix()
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except json.JSONDecodeError as exc:
            errors.append(f"Invalid JSON in {rel}: {exc}")
            continue
        if not isinstance(data, dict) or not isinstance(data.get("projectiles"), list):
            errors.append(f"{rel}: root must contain 'projectiles' array")
            continue
        for idx, item in enumerate(data["projectiles"]):
            if not isinstance(item, dict):
                errors.append(f"{rel}: projectiles[{idx}] must be an object")
                continue
            proj = item.get("projectile")
            if not isinstance(proj, str) or not FORM_SPEC_RE.match(proj):
                errors.append(f"{rel}: projectiles[{idx}].projectile invalid FormSpec '{proj}'")
            fire_trail = item.get("fireTrail")
            if isinstance(fire_trail, dict) and fire_trail.get("enabled"):
                spell = fire_trail.get("spell")
                if not isinstance(spell, str) or not FORM_SPEC_RE.match(spell):
                    errors.append(f"{rel}: projectiles[{idx}].fireTrail.spell invalid FormSpec '{spell}'")
            perch = item.get("perch")
            if isinstance(perch, dict) and perch.get("enabled"):
                det_spell = perch.get("detonateSpell")
                if det_spell is not None and (not isinstance(det_spell, str) or not FORM_SPEC_RE.match(det_spell)):
                    errors.append(f"{rel}: projectiles[{idx}].perch.detonateSpell invalid FormSpec '{det_spell}'")
                det_expl = perch.get("detonateExplosion")
                if det_expl is not None and (not isinstance(det_expl, str) or not FORM_SPEC_RE.match(det_expl)):
                    errors.append(f"{rel}: projectiles[{idx}].perch.detonateExplosion invalid FormSpec '{det_expl}'")


def load_module(script_name: str, module_name: str):
    tools_dir = str(ROOT / "tools")
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    script = ROOT / "tools" / script_name
    spec = importlib.util.spec_from_file_location(module_name, script)
    if spec is None or spec.loader is None:
        return None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def generated_magic_records(blob: bytes) -> dict[int, list[tuple[bytes, bytes]]]:
    records: dict[int, list[tuple[bytes, bytes]]] = {}
    offset = 24 + struct.unpack_from("<I", blob, 4)[0]
    while offset < len(blob):
        size, group = struct.unpack_from("<I4s", blob, offset + 4)
        end = offset + size
        if size < 24 or end > len(blob):
            raise ValueError("invalid GRUP size")
        if group in (b"SPEL", b"MGEF", b"PROJ", b"GLOB"):
            record = offset + 24
            while record < end:
                data_size, _, form_id = struct.unpack_from("<III", blob, record + 4)
                subrecord = record + 24
                record_end = subrecord + data_size
                if record_end > end:
                    raise ValueError("record exceeds its GRUP")
                fields = []
                while subrecord < record_end:
                    tag, length = struct.unpack_from("<4sH", blob, subrecord)
                    start = subrecord + 6
                    if start + length > record_end:
                        raise ValueError("subrecord exceeds its record")
                    fields.append((tag, blob[start : start + length]))
                    subrecord = start + length
                records[form_id] = fields
                record = record_end
        offset = end
    return records


def check_destruction_spells(blob: bytes, errors: list[str]) -> None:
    try:
        records = generated_magic_records(blob)
    except (ValueError, struct.error) as error:
        errors.append(f"Cannot read FirebirdSpell.esp for Destruction checks: {error}")
        return
    # Reference effect lists from Skyrim.esm Fireball, IceStorm and ChainLightning,
    # with Firebird's own damage effect and 15-foot area.
    cases = (
        (0x01000803, 0x01000802, 0x01000800, 0x0001CEAD, 41, (
            (0x000153D3, 0.25, 0, 0), (0x000F3930, 99.0, 15, 15),
        )),
        (0x01000863, 0x01000862, 0x01000860, 0x0001CEAE, 43, (
            (0x000B729F, 50.0, 0, 5), (0x000F3935, 0.0, 15, 3), (0x000153D3, 0.25, 0, 0),
        )),
        (0x01000873, 0x01000872, 0x01000870, 0x0001CEAF, 42, (
            (0x000153D3, 0.25, 0, 0), (0x000F3F0F, 200.0, 15, 1),
        )),
        (0x01000892, 0x01000891, 0x01000890, 0x0001CEAD, 41, (
            (0x000153D3, 0.25, 0, 0), (0x000F3930, 99.0, 15, 15),
        )),
    )
    for spell, effect, projectile, keyword, resistance, additional in cases:
        rows = records.get(spell, [])
        fields = dict(rows)
        label = f"FirebirdSpell.esp SPEL 0x{spell:08X}"
        # EitherHand, normal Spell, Fire & Forget, Aimed and Apprentice Destruction.
        # Manual base cost 25, with the NoDualCastMods flag clear.
        expected_spit = struct.pack("<IIIfIIffI", 25, 1, 0, 0.35, 1, 2, 0.0, 0.0, 0x000C44BF)
        if fields.get(b"ETYP") != struct.pack("<I", 0x00013F44) or fields.get(b"SPIT") != expected_spit:
            errors.append(f"{label} must be a dual-cast compatible Apprentice Destruction spell")
        expected_effects = [
            field
            for form_id, magnitude, area, duration in ((effect, 60.0, 15, 0), *additional)
            for field in ((b"EFID", struct.pack("<I", form_id)), (b"EFIT", struct.pack("<fII", magnitude, area, duration)))
        ]
        if [field for field in rows if field[0] in (b"EFID", b"EFIT")] != expected_effects:
            errors.append(f"{label} has incorrect damage, Impact or elemental perk effects")

        damage = dict(records.get(effect, []))
        data = damage.get(b"DATA", b"")
        if (
            len(data) != 152
            or struct.unpack_from("<f", data, 0x04)[0] <= 0.0
            or struct.unpack_from("<ii", data, 0x0C) != (20, resistance)
            or struct.unpack_from("<II", data, 0x28) != (25, 15)
            or struct.unpack_from("<I", data, 0x48)[0] != projectile
            or struct.unpack_from("<II", data, 0x50) != (1, 2)
            or struct.unpack_from("<f", data, 0x68)[0] <= 0.0
            or not struct.unpack_from("<I", data)[0] & (1 << 21)
            or damage.get(b"KWDA") != struct.pack("<I", keyword)
        ):
            errors.append(f"{label} has incorrect Destruction damage-effect data")

    drake = dict(records.get(0x01000890, []))
    data = drake.get(b"DATA", b"")
    if (
        drake.get(b"MODL") != b"Firebird\\EmberDrake.nif\0"
        or len(data) != 92
        or struct.unpack_from("<HH", data) != (2, 1)
        or struct.unpack_from("<I", data, 0x24)[0] != 0x01000801
        or struct.unpack_from("<f", data, 0x48)[0] != 18.0
    ):
        errors.append("EmberDrakeProj must link its rigged mesh and use the Firebird contact explosion")


def check_guardian_spells(blob: bytes, bindings: tuple, limit: int, errors: list[str]) -> None:
    records = generated_magic_records(blob)
    global_fields = dict(records.get(limit, []))
    if global_fields != {
        b"EDID": b"FirebirdBirdLimit\0",
        b"FNAM": b"l",
        b"FLTV": struct.pack("<f", 6.0),
    }:
        errors.append("FirebirdBirdLimit must be a mutable integer global with default 6")

    header = (ROOT / "src" / "GuardianForms.h").read_text(encoding="utf-8")
    form_id = r"(0x[0-9A-Fa-f]+)"
    values = re.findall(r"SpellBinding\{ " + ", ".join([form_id] * 4) + r" \}", header)
    local_bindings = [tuple(int(value, 16) for value in row) for row in values]
    if local_bindings != [tuple(fid & 0xFFFFFF for fid in row[:4]) for row in bindings] or (
        f"kBirdLimit = 0x{limit & 0xFFFFFF:X};" not in header
    ):
        errors.append("GuardianForms.h is out of sync with FirebirdSpell.esp FormIDs")

    for spell, effect, attack, projectile, prefix, _ in bindings:
        fields = dict(records.get(spell, []))
        data = dict(records.get(effect, [])).get(b"DATA", b"")
        # A spell may have several EFID entries. Use its first main damage effect for the projectile.
        attack_effect = next((value for tag, value in records.get(attack, []) if tag == b"EFID"), b"")
        attack_data = dict(records.get(int.from_bytes(attack_effect, "little"), [])).get(b"DATA", b"")
        expected_spit = struct.pack("<IIIfIIffI", 50, 1, 0, 0.35, 1, 0, 0.0, 0.0, 0x000C44BF)
        if (
            fields.get(b"SPIT") != expected_spit
            or fields.get(b"EFID") != struct.pack("<I", effect)
            or fields.get(b"EFIT") != struct.pack("<fII", 0.0, 0, 30)
            or len(data) != 152
            or struct.unpack_from("<I", data)[0] != 0xC00
            or struct.unpack_from("<IiIIII", data, 0x40) != (1, -1, 0, 0, 1, 0)
            or len(attack_data) != 152
            or struct.unpack_from("<I", attack_data, 0x48)[0] not in records
        ):
            errors.append(f"{prefix} must be a 30-second self enhancement bound to a projectile spell")
            continue

        attack_projectile = struct.unpack_from("<I", attack_data, 0x48)[0]
        projectile_fields = dict(records.get(projectile, []))
        editor_id = projectile_fields.pop(b"EDID", None)
        if projectile == attack_projectile or editor_id != f"{prefix}Proj\0".encode("ascii") or (
            projectile_fields != {tag: value for tag, value in records[attack_projectile] if tag != b"EDID"}
        ):
            errors.append(f"{prefix} must use a distinct projectile with the original attack's visual and impact data")


def check_butterfly_spells(blob: bytes, specs: tuple, errors: list[str]) -> None:
    try:
        records = generated_magic_records(blob)
    except (ValueError, struct.error) as error:
        errors.append(f"Cannot read FirebirdSpell.esp for Butterfly checks: {error}")
        return
    for spec in specs:
        proj = dict(records.get(spec.proj_fid, []))
        proj_data = proj.get(b"DATA", b"")
        if (
            proj.get(b"MODL") != (spec.model + "\0").encode("ascii")
            or len(proj_data) != 92
            or struct.unpack_from("<HH", proj_data) != (0, 1)
            or struct.unpack_from("<I", proj_data, 0x10)[0] != 0
            or struct.unpack_from("<II", proj_data, 0x24) != (0, 0)
            or struct.unpack_from("<I", proj_data, 0x58)[0] != 0x00088770  # L_NONCOLLIDABLE
        ):
            errors.append(f"{spec.prefix}Proj must be a noncollidable, unlit, silent missile linking {spec.model}")

        cast_mgef = dict(records.get(spec.cast_mgef_fid, []))
        if cast_mgef.get(b"SNDD") != struct.pack("<IIII", 1, spec.snd_charge, 3, spec.snd_release):
            errors.append(f"{spec.prefix}Effect must use only charge and release sounds")

        cast_spel = dict(records.get(spec.cast_spel_fid, []))
        expected_cast_spit = struct.pack("<IIIfIIffI", 35, 1, 0, 0.35, 1, 2, 0.0, 0.0, 0x000C44BF)
        if cast_spel.get(b"SPIT") != expected_cast_spit or cast_spel.get(b"EFID") != struct.pack("<I", spec.cast_mgef_fid):
            errors.append(f"{spec.prefix}Spell must be an Aimed Apprentice Destruction cast carrier")

        det_spel = dict(records.get(spec.det_spel_fid, []))
        expected_det_spit = struct.pack("<IIIfIIffI", 0, 1, 0, 0.0, 1, 1, 0.0, 0.0, 0)
        if det_spel.get(b"SPIT") != expected_det_spit:
            errors.append(f"{spec.prefix}DetonateSpell must be a zero-cost Touch Fire-and-Forget spell")

        det_mgef = dict(records.get(spec.det_mgef_fid, []))
        det_data = det_mgef.get(b"DATA", b"")
        if (
            len(det_data) != 152
            or struct.unpack_from("<ii", det_data, 0x0C) != (20, spec.resist_av)
            or struct.unpack_from("<II", det_data, 0x50) != (1, 1)
            or not (struct.unpack_from("<I", det_data)[0] & (1 << 21))
            or (struct.unpack_from("<I", det_data)[0] & (1 << 17)) != 0  # NoRecast
            or det_mgef.get(b"KWDA") != struct.pack("<I", spec.keyword)
        ):
            errors.append(f"{spec.prefix}DetonateEffect has incorrect Destruction Touch damage data")


def check_butterfly_assets(errors: list[str]) -> None:
    generator = load_module("BuildButterflyNif.py", "firebird_build_butterfly")
    if generator is None:
        errors.append("Cannot import tools/BuildButterflyNif.py")
        return

    for variant in generator.BUTTERFLY_VARIANTS:
        errors.extend(generator.check_butterfly_assets(
            variant, generator.MESH_OUT_DIR, generator.TEXTURE_OUT_DIR, generator.DEFAULT_BSA
        ))

    cfg_path = ROOT / "config" / "Firebird" / "Butterflies.json"
    if not cfg_path.is_file():
        errors.append("Missing config/Firebird/Butterflies.json")
        return
    try:
        data = json.loads(cfg_path.read_text(encoding="utf-8"))
        profiles = data["projectiles"]
        if len(profiles) != len(generator.BUTTERFLY_VARIANTS):
            errors.append(f"Butterflies.json must define {len(generator.BUTTERFLY_VARIANTS)} profiles")
        for idx, profile in enumerate(profiles):
            if profile.get("swarm", {}).get("count") != 12:
                errors.append(f"Butterflies.json projectiles[{idx}] must default to swarm.count == 12")
            if profile.get("flight", {}).get("playerFlightMode") != "Patrol":
                errors.append(f"Butterflies.json projectiles[{idx}] must default to flight.playerFlightMode == Patrol")
            if profile.get("ghostTrail", {}).get("enabled") is not False:
                errors.append(f"Butterflies.json projectiles[{idx}] must disable ghostTrail by default")
            perch = profile.get("perch", {})
            if not perch.get("enabled") or perch.get("detonateCount") != 3:
                errors.append(f"Butterflies.json projectiles[{idx}] must enable perch detonation with detonateCount == 3")
            tracks = profile.get("nodeAnimations", [])
            track_map: dict[tuple[str, str, str], dict] = {}
            for t in tracks:
                if not isinstance(t, dict):
                    errors.append(f"Butterflies.json projectiles[{idx}] has non-object nodeAnimation entry")
                    continue
                key = (t.get("state"), t.get("node"), t.get("channel"))
                if key in track_map:
                    errors.append(f"Butterflies.json projectiles[{idx}] duplicate track for {key}")
                track_map[key] = t
                freq = t.get("frequencyHz")
                if not isinstance(freq, (int, float)) or isinstance(freq, bool) or not math.isfinite(freq) or freq <= 0.0:
                    errors.append(f"Butterflies.json projectiles[{idx}] track {key} invalid frequencyHz={freq!r}")

            expected_lengths = {
                ("flight", generator.WING_BONE_NAME): 12,
                ("flight", generator.BODY_BONE_NAME): 24,
                ("perched", generator.WING_BONE_NAME): 16,
                ("perched", generator.BODY_BONE_NAME): 1,
                ("armed", generator.WING_BONE_NAME): 6,
                ("armed", generator.BODY_BONE_NAME): 1,
            }
            for (st, node), expected_len in expected_lengths.items():
                track = track_map.get((st, node, "translate"))
                if track is None:
                    errors.append(
                        f"Butterflies.json projectiles[{idx}] missing translate track for ({st}, {node})"
                    )
                    continue
                if node == generator.WING_BONE_NAME:
                    samples = track.get("samples")
                    if track.get("axis") != "Z" or not isinstance(samples, list) or len(samples) != expected_len:
                        errors.append(
                            f"Butterflies.json projectiles[{idx}] ({st}, {node}) must have axis 'Z' and {expected_len} scalar samples"
                        )
                    elif any(
                        not isinstance(v, (int, float)) or isinstance(v, bool) or not math.isfinite(v) or abs(v) > 256.0
                        for v in samples
                    ):
                        errors.append(
                            f"Butterflies.json projectiles[{idx}] ({st}, {node}) has out-of-range or non-finite samples"
                        )
                else:
                    vec_samples = track.get("samplesVec3")
                    if not isinstance(vec_samples, list) or len(vec_samples) != expected_len:
                        errors.append(
                            f"Butterflies.json projectiles[{idx}] ({st}, {node}) must have {expected_len} Vec3 samples"
                        )
                    elif any(
                        not isinstance(pt, list) or len(pt) != 3 or any(
                            not isinstance(v, (int, float)) or isinstance(v, bool) or not math.isfinite(v) or abs(v) > 256.0
                            for v in pt
                        )
                        for pt in vec_samples
                    ):
                        errors.append(
                            f"Butterflies.json projectiles[{idx}] ({st}, {node}) has malformed Vec3 samples"
                        )

            if idx < len(generator.BUTTERFLY_VARIANTS) and generator.DEFAULT_BSA.is_file():
                variant = generator.BUTTERFLY_VARIANTS[idx]
                baked = generator.extract_baked_tracks(variant, generator.DEFAULT_BSA)
                checks = [
                    (("flight", generator.WING_BONE_NAME, "translate"), "frequencyHz", baked["wingFlightHz"], "samples", baked["wingFlightZ"]),
                    (("flight", generator.BODY_BONE_NAME, "translate"), "frequencyHz", baked["bodyFlightHz"], "samplesVec3", baked["bodyFlightXYZ"]),
                    (("perched", generator.WING_BONE_NAME, "translate"), "frequencyHz", baked["wingPerchedHz"], "samples", baked["wingPerchedZ"]),
                    (("perched", generator.BODY_BONE_NAME, "translate"), "frequencyHz", 1.0, "samplesVec3", [baked["restBodyXYZ"]]),
                    (("armed", generator.WING_BONE_NAME, "translate"), "frequencyHz", baked["wingArmedHz"], "samples", baked["wingArmedZ"]),
                    (("armed", generator.BODY_BONE_NAME, "translate"), "frequencyHz", 1.0, "samplesVec3", [baked["restBodyXYZ"]]),
                ]
                for key, freq_key, expected_freq, sample_key, expected_samples in checks:
                    track = track_map.get(key)
                    if track is None:
                        continue
                    if abs(float(track.get(freq_key, -1.0)) - float(expected_freq)) > 1e-4:
                        errors.append(
                            f"Butterflies.json {variant.key} {key} frequencyHz {track.get(freq_key)} != baked {expected_freq}"
                        )
                    if track.get(sample_key) != expected_samples:
                        errors.append(
                            f"Butterflies.json {variant.key} {key} {sample_key} out of sync with BuildButterflyNif.py BSA extractor"
                        )
    except (OSError, ValueError, TypeError, KeyError) as error:
        errors.append(f"Cannot verify Butterflies.json: {error}")


def check_esp_and_formid_sync(errors: list[str]) -> None:
    esp_path = ROOT / "content" / "FirebirdSpell.esp"
    build_esp = load_module("BuildEsp.py", "firebird_build_esp")
    if build_esp is None:
        errors.append("Cannot import tools/BuildEsp.py")
        return

    expected_blob: bytes = build_esp.build_firebird_esp()
    if not esp_path.is_file():
        errors.append("Missing content/FirebirdSpell.esp (run 'python tools/BuildEsp.py')")
        return

    actual_blob = esp_path.read_bytes()
    if actual_blob != expected_blob:
        errors.append(
            f"content/FirebirdSpell.esp is out of sync with tools/BuildEsp.py "
            f"({len(actual_blob)} vs {len(expected_blob)} bytes)"
        )
        return

    # Verify TES4 ESL flag (0x0200) and FormVersion 44 directly from header.
    if len(actual_blob) < 24 or actual_blob[:4] != b"TES4":
        errors.append("content/FirebirdSpell.esp has invalid TES4 header")
        return
    tes4_flags, _tes4_fid, _vc, form_ver, _unk = struct.unpack_from("<IIIHH", actual_blob, 8)
    if (tes4_flags & 0x0200) == 0:
        errors.append("content/FirebirdSpell.esp is missing ESL Light Master flag (0x0200)")
    if form_ver != 44:
        errors.append(f"content/FirebirdSpell.esp has FormVersion {form_ver}, expected 44")

    check_destruction_spells(actual_blob, errors)
    check_guardian_spells(actual_blob, build_esp.GUARDIAN_SPELLS, build_esp.FID_GLOB_BIRD_LIMIT, errors)
    check_butterfly_spells(actual_blob, build_esp.BUTTERFLY_SPECS, errors)

    # Verify ESL local FormID range (0x800..0xFFF) and JSON <-> ESP FormID sync.
    exported: dict[str, tuple[str, int]] = build_esp.EXPORTED_FORMS
    forms_by_local_id: dict[int, tuple[str, str]] = {}
    for edid, (rec_type, local_id) in exported.items():
        if not (0x800 <= local_id <= 0xFFF):
            errors.append(f"BuildEsp.py FormID {edid}=0x{local_id:06X} outside ESL range 0x800..0xFFF")
        forms_by_local_id[local_id] = (rec_type, edid)

    for json_path in sorted((ROOT / "config" / "Firebird").glob("*.json")):
        try:
            data = json.loads(json_path.read_text(encoding="utf-8"))
        except json.JSONDecodeError:
            continue  # Reported by check_configs.
        if not isinstance(data, dict) or not isinstance(data.get("projectiles"), list):
            continue
        for idx, item in enumerate(data.get("projectiles", [])):
            if not isinstance(item, dict):
                continue
            proj_spec = str(item.get("projectile", ""))
            match = FORM_SPEC_RE.match(proj_spec)
            if match and match.group(1).lower() == "firebirdspell.esp":
                local_id = int(match.group(2), 16)
                found = forms_by_local_id.get(local_id)
                if not found or found[0] != "PROJ":
                    errors.append(
                        f"{json_path.name} projectiles[{idx}].projectile '{proj_spec}' "
                        f"does not match a PROJ FormID in tools/BuildEsp.py"
                    )
            ft = item.get("fireTrail", {})
            if isinstance(ft, dict) and ft.get("enabled"):
                spell_spec = str(ft.get("spell", ""))
                sm = FORM_SPEC_RE.match(spell_spec)
                if sm and sm.group(1).lower() == "firebirdspell.esp":
                    local_id = int(sm.group(2), 16)
                    found = forms_by_local_id.get(local_id)
                    if not found or found[0] != "SPEL":
                        errors.append(
                            f"{json_path.name} projectiles[{idx}].fireTrail.spell '{spell_spec}' "
                            f"does not match a SPEL FormID in tools/BuildEsp.py"
                        )
            perch = item.get("perch", {})
            if isinstance(perch, dict) and perch.get("enabled"):
                for field_name, expected_type in (("detonateSpell", "SPEL"), ("detonateExplosion", "EXPL")):
                    spec_val = perch.get(field_name)
                    if not isinstance(spec_val, str):
                        continue
                    pm = FORM_SPEC_RE.match(spec_val)
                    if pm and pm.group(1).lower() == "firebirdspell.esp":
                        local_id = int(pm.group(2), 16)
                        found = forms_by_local_id.get(local_id)
                        if not found or found[0] != expected_type:
                            errors.append(
                                f"{json_path.name} projectiles[{idx}].perch.{field_name} '{spec_val}' "
                                f"does not match a {expected_type} FormID in tools/BuildEsp.py"
                            )

    # Run SkyrimTools espscan.py when available in the local environment.
    if SKYRIM_TOOLS_ESPSCAN.is_file():
        found_edids: set[str] = set()
        for prefix in ("Firebird", "FrostBird", "LightningBird", "EmberDrake", "FireButterfly", "FrostButterfly", "LightningButterfly"):
            proc = subprocess.run(
                [sys.executable, str(SKYRIM_TOOLS_ESPSCAN), str(esp_path), "text", prefix],
                capture_output=True,
                text=True,
                check=False,
            )
            if proc.returncode != 0:
                errors.append(f"espscan.py ({prefix}) failed ({proc.returncode}): {proc.stderr.strip()}")
            else:
                lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip()]
                found_edids.update(ln.split()[-1] for ln in lines if len(ln.split()) >= 3)
        for edid in exported:
            if edid not in found_edids:
                errors.append(f"espscan.py did not find expected record '{edid}' in FirebirdSpell.esp")


def check_hawk_nifs(errors: list[str]) -> None:
    build_nif = load_module("BuildHawkNif.py", "firebird_build_hawk_nif")
    if build_nif is None:
        errors.append("Cannot import tools/BuildHawkNif.py")
        return

    src_parsed = (
        build_nif.parse_nif(build_nif.read_file_from_bsa(build_nif.DEFAULT_BSA, build_nif.SOURCE_NIF_PATH))
        if build_nif.DEFAULT_BSA.is_file()
        else None
    )

    for variant in build_nif.HAWK_VARIANTS:
        nif_path = ROOT / "content" / "meshes" / "Firebird" / variant.filename
        if not nif_path.is_file():
            errors.append(
                f"Missing content/meshes/Firebird/{variant.filename} (run 'python tools/BuildHawkNif.py')"
            )
            continue
        actual = nif_path.read_bytes()
        for err in build_nif.verify_nif_blob(actual, variant):
            errors.append(err)
        if src_parsed is not None:
            expected = build_nif.build_hawk_variant_nif(
                variant,
                bsa_path=build_nif.DEFAULT_BSA,
                src_nif_parsed=src_parsed,
            )
            if actual != expected:
                errors.append(
                    f"content/meshes/Firebird/{variant.filename} is out of sync with tools/BuildHawkNif.py "
                    f"({len(actual)} vs {len(expected)} bytes)"
                )


def check_drake_nif(errors: list[str]) -> None:
    generator = load_module("BuildDrakeNif.py", "firebird_build_drake")
    if generator is None:
        errors.append("Cannot import tools/BuildDrakeNif.py")
        return
    try:
        blob = generator.OUTPUT.read_bytes()
        generator.verify_drake_nif(blob)
        if blob != generator.build_drake_nif():
            errors.append("EmberDrake.nif is out of sync with tools/BuildDrakeNif.py")
        path = ROOT / "config" / "Firebird" / "EmberDrake.json"
        profile, = json.loads(path.read_text(encoding="utf-8"))["projectiles"]
        tracks = profile["nodeAnimations"]
        joints = {track["node"] for track in tracks}
        if profile.get("wingAnimation", {}).get("enabled", False) or joints != {generator.BODY_NODE, *generator.WING_NODES, *generator.TAIL_NODES}:
            errors.append("Ember Drake needs dedicated clip tracks for its body, wings and tail")
        if any(len(track["samplesDeg"]) != 8 for track in tracks):
            errors.append("Incomplete Ember Drake flight cycle")
    except (OSError, ValueError, TypeError, IndexError, KeyError, struct.error) as error:
        errors.append(f"Cannot verify Ember Drake content: {error}")


def read_pe_exports(dll_path: Path) -> set[str]:
    blob = dll_path.read_bytes()
    if len(blob) < 0x40 or blob[:2] != b"MZ":
        raise ValueError("not a PE/MZ binary")
    (pe_off,) = struct.unpack_from("<I", blob, 0x3C)
    if pe_off + 24 > len(blob) or blob[pe_off : pe_off + 4] != b"PE\x00\x00":
        raise ValueError("missing PE signature")
    _machine, num_sections, _ts, _sym, _nsym, opt_size, _chars = struct.unpack_from("<HHIIIHH", blob, pe_off + 4)
    opt_off = pe_off + 24
    if opt_off + opt_size > len(blob):
        raise ValueError("truncated optional header")
    (magic,) = struct.unpack_from("<H", blob, opt_off)
    if magic == 0x20B:  # PE32+ (x64)
        dd_off = opt_off + 112
    elif magic == 0x10B:  # PE32
        dd_off = opt_off + 96
    else:
        raise ValueError(f"unsupported PE optional header magic 0x{magic:X}")
    exp_rva, exp_size = struct.unpack_from("<II", blob, dd_off)
    if exp_rva == 0 or exp_size == 0:
        return set()
    sec_off = opt_off + opt_size
    sections: list[tuple[int, int, int]] = []
    for i in range(num_sections):
        entry = sec_off + i * 40
        vsize, vaddr, raw_size, raw_ptr = struct.unpack_from("<IIII", blob, entry + 8)
        sections.append((vaddr, max(vsize, raw_size), raw_ptr))

    def rva_to_off(rva: int) -> int:
        for vaddr, span, raw_ptr in sections:
            if vaddr <= rva < vaddr + span:
                return raw_ptr + (rva - vaddr)
        raise ValueError(f"RVA 0x{rva:X} not mapped in any PE section")

    exp_off = rva_to_off(exp_rva)
    num_names = struct.unpack_from("<I", blob, exp_off + 24)[0]
    names_rva = struct.unpack_from("<I", blob, exp_off + 32)[0]
    names_off = rva_to_off(names_rva)
    exports: set[str] = set()
    for i in range(num_names):
        (name_rva,) = struct.unpack_from("<I", blob, names_off + i * 4)
        start = rva_to_off(name_rva)
        end = blob.index(b"\x00", start)
        exports.add(blob[start:end].decode("ascii", errors="replace"))
    return exports


def check_dll_export(dll_path: Path, errors: list[str]) -> None:
    try:
        exports = read_pe_exports(dll_path)
    except (OSError, ValueError, struct.error) as exc:
        errors.append(f"Failed to inspect PE exports of {dll_path}: {exc}")
        return
    if "Firebird_GetApiV1" not in exports:
        errors.append(f"{dll_path} does not export required C-ABI symbol 'Firebird_GetApiV1'")


def check_plugin_api_export_decl(errors: list[str]) -> None:
    plugin_cpp = ROOT / "src" / "Plugin.cpp"
    if not plugin_cpp.is_file():
        errors.append("Missing src/Plugin.cpp")
        return
    src = plugin_cpp.read_text(encoding="utf-8")
    if not re.search(r'extern\s+"C"\s+__declspec\(dllexport\)\s+const\s+FirebirdApiV1\*\s+Firebird_GetApiV1\s*\(', src):
        errors.append("src/Plugin.cpp must export extern \"C\" Firebird_GetApiV1")


def check_xmake_version(errors: list[str]) -> None:
    xmake_path = ROOT / "xmake.lua"
    if not xmake_path.is_file():
        errors.append("Missing xmake.lua")
        return
    text = xmake_path.read_text(encoding="utf-8")
    versions = re.findall(r'set_version\("([0-9]+\.[0-9]+\.[0-9]+)"\)', text)
    if len(versions) != 1:
        errors.append(f'xmake.lua must declare exactly one set_version("x.y.z"), found {len(versions)}')


def main() -> int:
    if len(sys.argv) == 3 and sys.argv[1] == "--check-dll":
        dll_errors: list[str] = []
        dll_path = Path(sys.argv[2])
        if not dll_path.is_file():
            print(f"[INVARIANT FAIL] Built DLL not found: {dll_path}", file=sys.stderr)
            return 1
        check_dll_export(dll_path, dll_errors)
        if dll_errors:
            for err in dll_errors:
                print(f"[INVARIANT FAIL] {err}", file=sys.stderr)
            return 1
        print(f"[INVARIANT OK] Verified PE export Firebird_GetApiV1 in {dll_path.name}")
        return 0

    errors: list[str] = []
    files = iter_repo_files()
    check_domain_isolation(errors)
    check_public_api_abi(errors)
    check_plugin_api_export_decl(errors)
    check_encoding_and_eol(files, errors)
    check_configs(errors)
    check_esp_and_formid_sync(errors)
    check_hawk_nifs(errors)
    check_drake_nif(errors)
    check_butterfly_assets(errors)
    check_xmake_version(errors)

    if errors:
        for err in errors:
            print(f"[INVARIANT FAIL] {err}", file=sys.stderr)
        return 1

    print(
        f"[INVARIANT OK] Checked {len(files)} files: domain isolation, public C-ABI & Papyrus sync, "
        f"UTF-8/EOL, PS5.1 ASCII, configs, ESP/FormID sync, hawk and Ember Drake NIFs, butterfly NIFs/DDS, xmake version"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
