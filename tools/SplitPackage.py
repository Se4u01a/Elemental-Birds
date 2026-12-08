"""Split the regular release staging tree into independently installable MO2 archives."""
from pathlib import Path
import sys
import zipfile


def split(stage: Path, version: str):
    required_runtime = {
        "SKSE/Plugins/Firebird.dll",
        "SKSE/Plugins/Firebird.ini",
        "Scripts/Source/FirebirdAPI.psc",
        "SDK/include/Firebird/FirebirdAPI.h",
        "SDK/include/Firebird/FirebirdBuilder.hpp",
    }
    optional_runtime = {
        "Scripts/FirebirdAPI.pex",
        "SDK/DEVELOPER_API.md",
    }
    files = {path.relative_to(stage).as_posix(): path for path in stage.rglob("*") if path.is_file()}
    if not required_runtime <= files.keys() or "FirebirdSpell.esp" not in files:
        raise ValueError(f"incomplete release stage: {stage}")
    runtime_files = required_runtime | (optional_runtime & files.keys())
    for label, names in (("ProjectileRuntime", runtime_files), ("FirebirdSpells", files.keys() - runtime_files)):
        target = stage.parent / f"{label}-{version}-{stage.name}.zip"
        with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as archive:
            for name in sorted(names):
                archive.write(files[name], name)
        print(target)


if __name__ == "__main__":
    split(Path(sys.argv[1]), sys.argv[2])
