# Firebird

SKSE-плагин для **Skyrim SE 1.5.97 / AE 1.6.1170 / VR 1.4.15** (единая DLL на `CommonLibSSE-NG`, C++23 модули `.ixx`): донаводящиеся анимированные снаряды-существа с огненной полосой и 3D-шлейфом силуэтов крыльев.

Полная спецификация: [`docs/SPEC.md`](docs/SPEC.md).

## Статус проекта

MVP (этапы 1–5) полностью реализован и покрыт автотестами + авто-инвариантами; ручной прогон в игре (`TEST-01..TEST-06`) готов к выполнению. Подробности см. в [`docs/STATUS.md`](docs/STATUS.md), дорожная карта — в [`docs/PLAN.md`](docs/PLAN.md).

## Установка и тест в Skyrim (MO2)

1. Выполните деплой в MO2:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy
   ```
   (или установите собранный архив `dist/Firebird-0.1.0-Release.zip`, создаваемый командой `.\tools\Dev.ps1 package`).
2. Активируйте мод `Firebird` и ESL-плагин `FirebirdSpell.esp` в Mod Organizer 2.
3. В игре откройте консоль (`~`) и добавьте заклинание:
   ```text
   help Firebird 4
   player.addspell <FormID_FirebirdSpell>
   ```
4. Лог плагина: `%USERPROFILE%\Documents\My Games\Skyrim Special Edition\SKSE\Firebird.log`.

## Быстрый старт (разработка)

Требования: Windows x64, MSVC 2022+, `xmake` 3.0.8+, `Python` 3.10+, локальный checkout `CommonLibSSE-NG` (`D:\Games\Issen\CommonLibSSE-NG` или переменная `CommonLibSSE_NG`).

```powershell
# Полный pre-commit gate: инварианты (вкл. ESP/FormID/espscan) + unit-тесты + Firebird.dll + compile_commands.json
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Только быстрые unit-тесты домена (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Перегенерация / проверка детерминированного ESP
python .\tools\BuildEsp.py
python .\tools\BuildEsp.py --check

# Сборка диагностической версии с подробными DEBUG-логами
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics

# Деплой в MO2 (по умолчанию D:\Games\stb\[F9] Mod Organizer\mods\Firebird)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy

# Сборка релизного архива в dist/
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package
```

## Структура проекта

- `src/domain/` — чистая доменная логика (C++23 модули `Firebird.FlightMath`, `Firebird.Coverage`, `Firebird.Config`) без зависимостей от `RE::*`, `SKSE::*`, `REL::*`, `PCH.h` и `Windows.h`.
- `src/` — инфраструктурный слой SKSE (`PCH.h`, `Logger.ixx`, `Settings.ixx`, `Targeting.ixx`, `Materials.ixx`, `SilhouettePool.ixx`, `BirdRuntime.ixx`, `ProjectileHooks.ixx`, `Plugin.cpp`).
- `tests/` — нативные C++23 unit-тесты (`FlightMathTests`, `CoverageTests`, `ConfigTests`).
- `config/` — `Firebird.ini` (глобальные лимиты) и `Firebird/FirebirdSpell.json` (профили снарядов).
- `content/` — детерминированный ESL-плагин `FirebirdSpell.esp` (генерируется `tools/BuildEsp.py`).
- `tools/` — `Dev.ps1` (единый CLI), `BuildEsp.py` (генератор ESP + `--check`) и `CheckInvariants.py` (авто-инварианты + `.githooks/pre-commit`).
- `docs/` — [`SPEC.md`](docs/SPEC.md), [`PLAN.md`](docs/PLAN.md), [`STATUS.md`](docs/STATUS.md), [`ARCHITECTURE.md`](docs/ARCHITECTURE.md), [`TESTING.md`](docs/TESTING.md), [`JOURNAL.md`](docs/JOURNAL.md).
