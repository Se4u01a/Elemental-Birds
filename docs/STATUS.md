# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 3 завершён (`3.1` = `DONE`), готов переход к Этапу 4 (`4.1`)
- **Активная задача:** `4.1` (`TODO`)
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этап 1 (`1.1`):** инженерный каркас, `xmake.lua`, чистый домен (`FlightMath`, `Coverage`, `Config`), 3 набора нативных unit-тестов, `CheckInvariants.py`, `Dev.ps1`, `.githooks/pre-commit`.
- **Этап 2 (`2.1`):** `Settings.ixx`, `Targeting.ixx`, `BirdRuntime.ixx`, `ProjectileHooks.ixx`, `FrameUpdate`/`Shutdown` в `Plugin.cpp`, проверены Release и Diagnostics сборки под `/W4 /WX`.
- **Этап 3 (`3.1`):**
  - `ComputeFireTrailOrigin` в `src/domain/FlightMath.ixx` + расширенные тесты в `tests/FlightMathTests.cpp` (смещение капли позади птицы без занижения Z, переменная скорость, лимит `maxDrops`).
  - Отложенная очередь `PendingFireDrop` (лимит `64`) и `FlushFireTrail()` в `src/BirdRuntime.ixx` с вызовом `RE::Projectile::LaunchSpell` строго в `FrameUpdate`, валидацией кастера/ячейки/спелла и RAII-защитой от реентрантности.

## Подтверждено в реальной / ручной проверке
- Пока нет (ручной прогон в Skyrim SE/AE запланирован после MVP-3 / этапа 5).

## Ожидает реальной / ручной проверки
- `TEST-01`, `TEST-02`, `TEST-03` — готовы к тесту после сборки контента.
- `TEST-04..TEST-06` — ожидают завершения этапов 4–5.

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, чтобы избежать ICE `C2028` при импорте `Firebird.Config`.

## Следующие шаги
1. Выполнить задачу `4.1`: `Materials.ixx` и `SilhouettePool.ixx` (адаптация `GhostTrails` под снаряды с пулом по `BGSProjectile::formID` и градиентом остывания).
2. Выполнить задачу `5.1`: детерминированный генератор `FirebirdSpell.esp` + `espscan.py`.
