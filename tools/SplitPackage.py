"""Build and atomically publish the full, runtime-only, and spell-pack MO2 archives."""
import os
from pathlib import Path
import sys
import zipfile


def _write_and_verify_zip(tmp_path: Path, entries: list[tuple[str, Path]]) -> None:
    with zipfile.ZipFile(tmp_path, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, src in entries:
            archive.write(src, name)
    with zipfile.ZipFile(tmp_path, "r") as archive:
        bad = archive.testzip()
        if bad is not None:
            raise ValueError(f"corrupt zip member '{bad}' in {tmp_path.name}")
        if len(archive.namelist()) != len(entries):
            raise ValueError(f"unexpected member count in {tmp_path.name}")


def split(stage: Path, version: str):
    required_runtime = {
        "SKSE/Plugins/Firebird.dll",
        "SKSE/Plugins/Firebird.ini",
        "Scripts/Source/FirebirdAPI.psc",
        "Scripts/FirebirdAPI.pex",
        "SDK/include/Firebird/FirebirdAPI.h",
        "SDK/include/Firebird/FirebirdBuilder.hpp",
    }
    optional_runtime = {
        "SDK/DEVELOPER_API.md",
    }
    files = {path.relative_to(stage).as_posix(): path for path in stage.rglob("*") if path.is_file()}
    missing = sorted((required_runtime | {"FirebirdSpell.esp"}) - files.keys())
    if missing:
        raise ValueError(f"incomplete release stage {stage}: missing {', '.join(missing)}")

    runtime_files = required_runtime | (optional_runtime & files.keys())
    content_files = files.keys() - runtime_files
    if not content_files:
        raise ValueError(f"release stage {stage} has no Firebird content files")

    plan = [
        (stage.parent / f"Firebird-{version}-{stage.name}.zip", sorted(files.keys())),
        (stage.parent / f"ProjectileRuntime-{version}-{stage.name}.zip", sorted(runtime_files)),
        (stage.parent / f"FirebirdSpells-{version}-{stage.name}.zip", sorted(content_files)),
    ]

    staged: list[tuple[Path, Path]] = []
    try:
        for target, names in plan:
            tmp = target.with_name(target.name + f".{os.getpid()}.tmp")
            _write_and_verify_zip(tmp, [(name, files[name]) for name in names])
            staged.append((tmp, target))
        for tmp, target in staged:
            os.replace(tmp, target)
            print(target)
    except Exception:
        for tmp, _ in staged:
            tmp.unlink(missing_ok=True)
        raise


if __name__ == "__main__":
    split(Path(sys.argv[1]), sys.argv[2])
