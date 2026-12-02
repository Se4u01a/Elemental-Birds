# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 2 завершён (`2.1` = `DONE`), готов переход к Этапу 3 (`3.1`)
- **Активная задача:** `3.1` (`TODO`)
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этап 1 (`1.1`):** инженерный каркас, `xmake.lua`, чистый домен (`FlightMath`, `Coverage`, `Config`), 3 набора нативных unit-тестов, `CheckInvariants.py`, `Dev.ps1`, `.githooks/pre-commit`.
- **Этап 2 (`2.1`):**
  - `src/Settings.ixx` — чтение `Firebird.ini` и `Firebird/*.json`, разрешение `BGSProjectile`/`SpellItem` через `RE::TESDataHandler` на `kDataLoaded`.
  - `src/Targeting.ixx` — `NearestHostile`/`Nearest` через `ForEachReferenceInRange`, `casterFilter`, защита союзников, прицеливание в `NPC Spine2` / `height * 0.6`.
  - `src/BirdRuntime.ixx` — реестр активных птиц по `RE::ObjectRefHandle` (лимит `MaxActiveBirds`), `Launch -> Homing -> Finished`, синхронизация `linearVelocity`/`velocity`/`angle.x/z`, детекция `kProcessedImpacts`/`kDestroyed`.
  - `src/ProjectileHooks.ixx` — NG vtable-хуки `VTABLE_MissileProjectile[0]` (`UpdateImpl`, `GetGravity`, `CanReorient`) с учётом смещения слотов VR.
  - `src/Plugin.cpp` — хуки `FrameUpdate`/`Shutdown` под гейтом аудированных версий SE 1.5.97 / AE 1.6.1170 / VR 1.4.15 и save-safe очистка на всех переходах сессии.
  - Проверены обе сборки (`Release` и `-Diagnostics`) под `/W4 /WX` + все 3 набора unit-тестов.

## Подтверждено в реальной / ручной проверке
- Пока нет (ручной прогон в Skyrim SE/AE запланирован после MVP-3 / этапа 5).

## Ожидает реальной / ручной проверки
- `TEST-01`, `TEST-02` (управляемый полёт и хоминг на SE/AE) — готовы к тесту после сборки контента.
- `TEST-03..TEST-06` — ожидают завершения этапов 3–5.

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, чтобы избежать ICE `C2028` при импорте `Firebird.Config`.

## Следующие шаги
1. Выполнить задачу `3.1`: отложенная очередь спавна огненной полосы (`FireTrail` / `LaunchSpell`) в `FrameUpdate`.
2. Выполнить задачу `4.1`: `Materials.ixx` и `SilhouettePool.ixx` (адаптация `GhostTrails`).
3. Выполнить задачу `5.1`: детерминированный генератор `FirebirdSpell.esp` + `espscan.py`.
