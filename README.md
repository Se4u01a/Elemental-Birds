# Firebird

SKSE-плагин для **Skyrim SE 1.5.97 / AE 1.6.1170 / VR 1.4.15** (единая DLL на `CommonLibSSE-NG`, C++23 модули `.ixx`): донаводящиеся анимированные снаряды-существа (**Firebird** — огненный ястреб и **Frost Owl** — ледяная сова) с динамическими взмахами крыльев, двухслойным облётом препятствий (Havok + `BSNavmesh`) и удержанием высоты над землёй, стихийной наземной полосой (огонь / мороз), 3D-шлейфом силуэтов крыльев и настройками в SKSE Menu Framework.

Полная спецификация: [`docs/SPEC.md`](docs/SPEC.md).

## Статус проекта

MVP (этапы 1–5) и этап 7 (`7.1` анимация крыльев `FirebirdHawk.nif`, `7.2` двухслойный облёт препятствий, `7.3` полировка навигации, ближний бой, таймаут 3 с без цели, высота `>= 1 м`, замедление крыльев на 30% и меню SKSE Menu Framework, `7.4`–`7.5a` ледяное заклинание **Frost Owl** на базе скиновой SSE-совы `FrostOwl.nif` с ванильным морозным шлейфом и чистым морозным следом без сосулек, `7.5b` плавные фантомы-эхо **SmoothPhantom** в духе `Dreamsleeve` + 2-е варианты заклинаний **`Firebird (Smooth)`** / **`Frost Owl (Smooth)`** + математический облёт **Vertical Vault & Dubins Overshoot**) полностью реализованы и покрыты 4 наборами unit-тестов + авто-инвариантами. Базовый MVP подтверждён в Skyrim SE 1.5.97; обновлённый билд готов к ручной проверке `TEST-07` .. `TEST-14`. Подробности см. в [`docs/STATUS.md`](docs/STATUS.md), дорожная карта — в [`docs/PLAN.md`](docs/PLAN.md).

## Установка и тест в Skyrim (MO2)

1. Выполните деплой в MO2:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy
   ```
   (или установите собранный архив `dist/Firebird-0.1.0-Release.zip`, создаваемый командой `.\tools\Dev.ps1 package`).
2. Активируйте мод `Firebird` и ESL-плагин `FirebirdSpell.esp` в Mod Organizer 2 (при уже открытом MO2 нажмите `F5`).
3. В игре откройте консоль (`~`) и добавьте заклинания:
   ```text
   help Firebird 4
   player.addspell <FormID_FirebirdSpell>

   help "Frost Owl" 4
   player.addspell <FormID_FrostOwlSpell>

   help "Firebird (Smooth)" 4
   player.addspell <FormID_FirebirdSmoothSpell>

   help "Frost Owl (Smooth)" 4
   player.addspell <FormID_FrostOwlSmoothSpell>
   ```
4. При установленном **SKSE Menu Framework** нажмите `F1` в игре -> раздел **Firebird** (4 вкладки с выбором из 4 профилей: `Firebird`, `Frost Owl`, `Firebird (Smooth)`, `Frost Owl (Smooth)`, живым применением и сохранением в `FirebirdSpell.json` / `Firebird.ini`).
5. Лог плагина: `%USERPROFILE%\Documents\My Games\Skyrim Special Edition\SKSE\Firebird.log`.

## Быстрый старт (разработка)

Требования: Windows x64, MSVC 2022+, `xmake` 3.0.8+, `Python` 3.10+, локальный checkout `CommonLibSSE-NG` (`D:\Games\Issen\CommonLibSSE-NG` или переменная `CommonLibSSE_NG`).

```powershell
# Полный pre-commit gate: инварианты (вкл. ESP/NIF/DDS/FormID/espscan) + 4 набора unit-тестов + Firebird.dll + compile_commands.json
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Только быстрые unit-тесты домена (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Проверка детерминированных ассетов (NIF, DDS и ESP)
python .\tools\BuildHawkNif.py --check
python .\tools\BuildOwlNif.py --check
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
- `config/` — `Firebird.ini` (глобальные лимиты) и `Firebird/FirebirdSpell.json` (профили снарядов `Firebird` и `Frost Owl`).
- `content/` — детерминированный ESL-плагин `FirebirdSpell.esp` (`tools/BuildEsp.py`), чистые SSE-меши `meshes/Firebird/FirebirdHawk.nif` (`tools/BuildHawkNif.py`) и `meshes/Firebird/FrostOwl.nif` (`tools/BuildOwlNif.py`), автономные морозные текстуры `textures/Firebird/FrostOwl*.dds`.
- `tools/` — `Dev.ps1` (единый CLI), `BuildEsp.py`, `BuildHawkNif.py`, `BuildOwlNif.py` и `CheckInvariants.py` (авто-инварианты + `.githooks/pre-commit`).
- `docs/` — [`SPEC.md`](docs/SPEC.md), [`PLAN.md`](docs/PLAN.md), [`STATUS.md`](docs/STATUS.md), [`ARCHITECTURE.md`](docs/ARCHITECTURE.md), [`TESTING.md`](docs/TESTING.md), [`JOURNAL.md`](docs/JOURNAL.md).
