# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 1 завершён (`1.1` = `DONE`), готов переход к Этапу 2 (`2.1`)
- **Активная задача:** `2.1` (`TODO`)
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этап 1 (`1.1`):**
  - Git-репозиторий, `.gitignore`, `.gitattributes`, `.githooks/pre-commit`, `tools/CheckInvariants.py`, `tools/Dev.ps1`.
  - Сборка `xmake.lua` (C++23 модули `.ixx`, `CommonLibSSE-NG` SE/AE/VR, `/W4 /WX`, `compile_commands.json`).
  - Чистый доменный слой (`src/domain/`): `Firebird.FlightMath`, `Firebird.Coverage`, `Firebird.Config`.
  - Нативные unit-тесты: `Firebird.FlightMathTests`, `Firebird.CoverageTests`, `Firebird.ConfigTests` — все пройдены.
  - Каркас плагина (`src/PCH.h`, `src/Logger.ixx`, `src/Plugin.cpp`) собирается в `Firebird.dll` без предупреждений.
  - Стартовые конфиги `config/Firebird.ini` и `config/Firebird/FirebirdSpell.json`.

## Подтверждено в реальной / ручной проверке
- Пока нет (ручной прогон в Skyrim SE/AE запланирован после MVP-1 / MVP-3).

## Ожидает реальной / ручной проверки
- `TEST-01..TEST-06` в [`docs/TESTING.md`](TESTING.md) — ожидают завершения функциональных этапов 2–5.

## Известные ограничения
- MSVC 14.44 C++23 modules: потребители модуля, экспортирующего `std::expected`, не должны повторно включать `<expected>` до `import` во избежание ICE `C2028`.

## Следующие шаги
1. Выполнить задачу `2.1`: `Settings.ixx`, `Targeting.ixx`, `BirdRuntime.ixx`, `ProjectileHooks.ixx` и lifecycle/frame hooks в `Plugin.cpp`.
2. Выполнить задачу `3.1`: отложенная очередь `FireTrail` в `FrameUpdate`.
3. Выполнить задачу `4.1`: `Materials.ixx` и `SilhouettePool.ixx` (адаптация `GhostTrails`).
4. Выполнить задачу `5.1`: детерминированный генератор `FirebirdSpell.esp` + `espscan.py`.
