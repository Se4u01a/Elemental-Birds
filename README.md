# Firebird

SKSE-плагин для **Skyrim SE 1.5.97 / AE 1.6.1170 / VR 1.4.15** (единая DLL на `CommonLibSSE-NG`, C++23 модули `.ixx`): донаводящиеся анимированные снаряды-существа с динамическими взмахами крыльев, двухслойным облётом препятствий (Havok + `BSNavmesh`) и удержанием высоты над землёй, огненной полосой, 3D-шлейфом силуэтов крыльев и настройками в SKSE Menu Framework.

Полная спецификация: [`docs/SPEC.md`](docs/SPEC.md).

## Статус проекта

MVP (этапы 1–5) и этап 7 (`7.1` анимация взмахов крыльев `FirebirdHawk.nif`, `7.2` двухслойный облёт препятствий, `7.3` улучшенный поиск пути, ближний бой, исчезновение через 3 с без цели, удержание высоты `>= 1 м`, замедление крыльев на 30% и меню настроек в SKSE Menu Framework) полностью реализованы и покрыты 4 наборами unit-тестов + авто-инвариантами. Базовый MVP подтверждён в Skyrim SE 1.5.97; обновлённый билд готов к ручной проверке `TEST-07` .. `TEST-11`. Подробности см. в [`docs/STATUS.md`](docs/STATUS.md), дорожная карта — в [`docs/PLAN.md`](docs/PLAN.md).

## Установка и тест в Skyrim (MO2)

1. Выполните деплой в MO2:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy
   ```
   (или установите собранный архив `dist/Firebird-0.1.0-Release.zip`, создаваемый командой `.\tools\Dev.ps1 package`).
2. Активируйте мод `Firebird` и ESL-плагин `FirebirdSpell.esp` в Mod Organizer 2 (при уже открытом MO2 нажмите `F5`).
3. В игре откройте консоль (`~`) и добавьте заклинание:
   ```text
   help Firebird 4
   player.addspell <FormID_FirebirdSpell>
   ```
4. При установленном **SKSE Menu Framework** нажмите `F1` в игре -> раздел **Firebird** (4 вкладки с живым применением и сохранением в `FirebirdSpell.json` / `Firebird.ini`).
5. Лог плагина: `%USERPROFILE%\Documents\My Games\Skyrim Special Edition\SKSE\Firebird.log`.

## Быстрый старт (разработка)

Требования: Windows x64, MSVC 2022+, `xmake` 3.0.8+, `Python` 3.10+, локальный checkout `CommonLibSSE-NG` (`D:\Games\Issen\CommonLibSSE-NG` или переменная `CommonLibSSE_NG`).

```powershell
# Полный pre-commit gate: инварианты (вкл. ESP/NIF/FormID/espscan) + 4 набора unit-тестов + Firebird.dll + compile_commands.json
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Только быстрые unit-тесты домена (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Перегенерация / проверка детерминированных ассетов (NIF и ESP)
python .\tools\BuildHawkNif.py --check
python .\tools\BuildEsp.py --check

# Сборка диагностической версии с подробными DEBUG-логами
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics

# Деплой в MO2 (по умолчанию D:\Games\stb\[F9] Mod Organizer\mods\Firebird)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy

# Сборка релизного архива в dist/
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package
```

## Структура проекта

- `src/domain/` — чистая доменная логика (C++23 модули `Firebird.FlightMath`, `Firebird.Navigation`, `Firebird.Coverage`, `Firebird.Config`) без зависимостей от `RE::*`, `SKSE::*`, `REL::*`, `PCH.h` и `Windows.h`.
- `src/` — инфраструктурный слой SKSE (`PCH.h`, `Logger.ixx`, `Settings.ixx`, `SettingsMenu.ixx`, `Targeting.ixx`, `ObstacleAvoidance.ixx`, `Materials.ixx`, `SilhouettePool.ixx`, `BirdRuntime.ixx`, `ProjectileHooks.ixx`, `Plugin.cpp`).
- `tests/` — нативные C++23 unit-тесты (`FlightMathTests`, `CoverageTests`, `NavigationTests`, `ConfigTests`).
- `config/` — `Firebird.ini` (глобальные лимиты) и `Firebird/FirebirdSpell.json` (профили снарядов, включая `flight`, `wingAnimation`, `avoidance`, `fireTrail`, `ghostTrail`).
- `content/` — детерминированный ESL-плагин `FirebirdSpell.esp` (`tools/BuildEsp.py`) и чистый SSE-меш `meshes/Firebird/FirebirdHawk.nif` (`tools/BuildHawkNif.py`).
- `tools/` — `Dev.ps1` (единый CLI), `BuildEsp.py`, `BuildHawkNif.py` и `CheckInvariants.py` (авто-инварианты + `.githooks/pre-commit`).
- `docs/` — [`SPEC.md`](docs/SPEC.md), [`PLAN.md`](docs/PLAN.md), [`STATUS.md`](docs/STATUS.md), [`ARCHITECTURE.md`](docs/ARCHITECTURE.md), [`TESTING.md`](docs/TESTING.md), [`JOURNAL.md`](docs/JOURNAL.md).
