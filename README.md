# Firebird

SKSE-плагин для **Skyrim SE 1.5.97 / AE 1.6.1170 / VR 1.4.15** (единая DLL на `CommonLibSSE-NG`, C++23 модули `.ixx`): донаводящиеся анимированные снаряды-существа с огненной полосой и 3D-шлейфом силуэтов крыльев.

Полная спецификация: [`docs/SPEC.md`](docs/SPEC.md).

## Статус проекта

Текущий снимок прогресса и разделение автотестов / ручных проверок см. в [`docs/STATUS.md`](docs/STATUS.md), дорожная карта — в [`docs/PLAN.md`](docs/PLAN.md).

## Быстрый старт (разработка)

Требования: Windows x64, MSVC 2022+, `xmake` 3.0.8+, `Python` 3.10+, локальный checkout `CommonLibSSE-NG` (`D:\Games\Issen\CommonLibSSE-NG` или переменная `CommonLibSSE_NG`).

```powershell
# Полный pre-commit gate: инварианты + все unit-тесты + сборка Firebird.dll + compile_commands.json
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Только быстрые unit-тесты домена (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Сборка диагностической версии с подробными логами
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics

# Деплой в MO2 (по умолчанию D:\Games\stb\[F9] Mod Organizer\mods\Firebird)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy

# Сборка релизного архива в dist/
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package
```

## Структура проекта

- `src/domain/` — чистая доменная логика (C++23 модули `Firebird.FlightMath`, `Firebird.Coverage`, `Firebird.Config`) без зависимостей от `RE::*`, `SKSE::*`, `REL::*`, `PCH.h` и `Windows.h`.
- `src/` — инфраструктурный слой SKSE (`PCH.h`, `Logger.ixx`, `Plugin.cpp`, и в следующих этапах — `Settings.ixx`, `ProjectileHooks.ixx`, `Targeting.ixx`, `BirdRuntime.ixx`, `Materials.ixx`, `SilhouettePool.ixx`).
- `tests/` — нативные C++23 unit-тесты (`FlightMathTests`, `CoverageTests`, `ConfigTests`).
- `config/` — `Firebird.ini` (глобальные лимиты) и `Firebird/FirebirdSpell.json` (профили снарядов).
- `tools/` — `Dev.ps1` (единый CLI) и `CheckInvariants.py` (авто-инварианты + `.githooks/pre-commit`).
- `docs/` — [`SPEC.md`](docs/SPEC.md), [`PLAN.md`](docs/PLAN.md), [`STATUS.md`](docs/STATUS.md), [`ARCHITECTURE.md`](docs/ARCHITECTURE.md), [`TESTING.md`](docs/TESTING.md), [`JOURNAL.md`](docs/JOURNAL.md).
