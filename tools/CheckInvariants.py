#!/usr/bin/env python3
"""Fast (<1s) repository invariant checks for Firebird."""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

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

FORM_SPEC_RE = re.compile(r"^[^|]+\.(?:esp|esm|esl)\|(?:0[xX])?[0-9a-fA-F]{1,6}$", re.IGNORECASE)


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


def check_xmake_version(errors: list[str]) -> None:
    xmake_path = ROOT / "xmake.lua"
    if not xmake_path.is_file():
        errors.append("Missing xmake.lua")
        return
    text = xmake_path.read_text(encoding="utf-8")
    versions = re.findall(r'set_version\("([0-9]+\.[0-9]+\.[0-9]+)"\)', text)
    if len(versions) != 1:
        errors.append(f"xmake.lua must declare exactly one set_version(\"x.y.z\"), found {len(versions)}")


def main() -> int:
    errors: list[str] = []
    files = iter_repo_files()
    check_domain_isolation(errors)
    check_encoding_and_eol(files, errors)
    check_configs(errors)
    check_xmake_version(errors)

    if errors:
        for err in errors:
            print(f"[INVARIANT FAIL] {err}", file=sys.stderr)
        return 1

    print(f"[INVARIANT OK] Checked {len(files)} files: domain isolation, UTF-8/EOL, PS5.1 ASCII, configs, xmake version")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
