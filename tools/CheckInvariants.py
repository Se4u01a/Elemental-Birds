#!/usr/bin/env python3
"""Fast (<1s) repository invariant checks for Firebird."""

from __future__ import annotations

import importlib.util
import json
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

VALID_INI_KEYS = {
    "MaxActiveBirds": (1, 256),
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

    # Verify ESL local FormID range (0x800..0xFFF) and JSON <-> ESP FormID sync.
    exported: dict[str, tuple[str, int]] = build_esp.EXPORTED_FORMS
    forms_by_local_id: dict[int, tuple[str, str]] = {}
    for edid, (rec_type, local_id) in exported.items():
        if not (0x800 <= local_id <= 0xFFF):
            errors.append(f"BuildEsp.py FormID {edid}=0x{local_id:06X} outside ESL range 0x800..0xFFF")
        forms_by_local_id[local_id] = (rec_type, edid)

    json_path = ROOT / "config" / "Firebird" / "FirebirdSpell.json"
    if json_path.is_file():
        data = json.loads(json_path.read_text(encoding="utf-8"))
        for idx, item in enumerate(data.get("projectiles", [])):
            proj_spec = item.get("projectile", "")
            match = FORM_SPEC_RE.match(proj_spec)
            if match and match.group(1).lower() == "firebirdspell.esp":
                local_id = int(match.group(2), 16)
                found = forms_by_local_id.get(local_id)
                if not found or found[0] != "PROJ":
                    errors.append(
                        f"FirebirdSpell.json projectiles[{idx}].projectile '{proj_spec}' "
                        f"does not match a PROJ FormID in tools/BuildEsp.py"
                    )
            ft = item.get("fireTrail", {})
            if isinstance(ft, dict) and ft.get("enabled"):
                spell_spec = ft.get("spell", "")
                sm = FORM_SPEC_RE.match(spell_spec)
                if sm and sm.group(1).lower() == "firebirdspell.esp":
                    local_id = int(sm.group(2), 16)
                    found = forms_by_local_id.get(local_id)
                    if not found or found[0] != "SPEL":
                        errors.append(
                            f"FirebirdSpell.json projectiles[{idx}].fireTrail.spell '{spell_spec}' "
                            f"does not match a SPEL FormID in tools/BuildEsp.py"
                        )

    # Run SkyrimTools espscan.py when available in the local environment.
    if SKYRIM_TOOLS_ESPSCAN.is_file():
        found_edids: set[str] = set()
        for prefix in ("Firebird", "FrostOwl"):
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


def check_hawk_nif(errors: list[str]) -> None:
    nif_path = ROOT / "content" / "meshes" / "Firebird" / "FirebirdHawk.nif"
    build_nif = load_module("BuildHawkNif.py", "firebird_build_hawk_nif")
    if build_nif is None:
        errors.append("Cannot import tools/BuildHawkNif.py")
        return
    if not nif_path.is_file():
        errors.append("Missing content/meshes/Firebird/FirebirdHawk.nif (run 'python tools/BuildHawkNif.py')")
        return
    actual = nif_path.read_bytes()
    for err in build_nif.verify_nif_blob(actual):
        errors.append(err)
    if build_nif.DEFAULT_BSA.is_file():
        expected = build_nif.build_hawk_nif(build_nif.DEFAULT_BSA)
        if actual != expected:
            errors.append(
                f"content/meshes/Firebird/FirebirdHawk.nif is out of sync with tools/BuildHawkNif.py "
                f"({len(actual)} vs {len(expected)} bytes)"
            )


def check_owl_nif_and_textures(errors: list[str]) -> None:
    nif_path = ROOT / "content" / "meshes" / "Firebird" / "FrostOwl.nif"
    build_owl = load_module("BuildOwlNif.py", "firebird_build_owl_nif")
    if build_owl is None:
        errors.append("Cannot import tools/BuildOwlNif.py")
        return
    if not nif_path.is_file():
        errors.append("Missing content/meshes/Firebird/FrostOwl.nif (run 'python tools/BuildOwlNif.py')")
    else:
        actual = nif_path.read_bytes()
        for err in build_owl.verify_owl_nif_blob(actual):
            errors.append(err)
        if build_owl.DEFAULT_SRC_NIF.is_file():
            expected = build_owl.build_owl_nif(build_owl.DEFAULT_SRC_NIF)
            if actual != expected:
                errors.append(
                    f"content/meshes/Firebird/FrostOwl.nif is out of sync with tools/BuildOwlNif.py "
                    f"({len(actual)} vs {len(expected)} bytes)"
                )
    for err in build_owl.verify_dds_file(build_owl.DEFAULT_OUT_DIFFUSE):
        errors.append(err)
    for err in build_owl.verify_dds_file(build_owl.DEFAULT_OUT_NORMAL):
        errors.append(err)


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
    errors: list[str] = []
    files = iter_repo_files()
    check_domain_isolation(errors)
    check_encoding_and_eol(files, errors)
    check_configs(errors)
    check_esp_and_formid_sync(errors)
    check_hawk_nif(errors)
    check_owl_nif_and_textures(errors)
    check_xmake_version(errors)

    if errors:
        for err in errors:
            print(f"[INVARIANT FAIL] {err}", file=sys.stderr)
        return 1

    print(
        f"[INVARIANT OK] Checked {len(files)} files: domain isolation, UTF-8/EOL, PS5.1 ASCII, "
        f"configs, ESP/FormID sync, FirebirdHawk.nif, FrostOwl.nif/DDS, xmake version"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
