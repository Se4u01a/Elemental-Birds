# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 4 завершён (`4.1` = `DONE`), готов переход к Этапу 5 (`5.1`)
- **Активная задача:** `5.1` (`TODO` — детерминированный генератор `FirebirdSpell.esp` + `espscan.py` + инвариант FormID)
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этап 1 (`1.1`):** инженерный каркас, `xmake.lua`, чистый домен (`FlightMath`, `Coverage`, `Config`), 3 набора нативных unit-тестов, `CheckInvariants.py`, `Dev.ps1`, `.githooks/pre-commit`.
- **Этап 2 (`2.1`):** `Settings.ixx`, `Targeting.ixx`, `BirdRuntime.ixx`, `ProjectileHooks.ixx`, `FrameUpdate`/`Shutdown` в `Plugin.cpp`, проверены Release и Diagnostics сборки под `/W4 /WX`.
- **Этап 3 (`3.1`):** `ComputeFireTrailOrigin` в `src/domain/FlightMath.ixx`, ограниченная очередь `PendingFireDrop` и `FlushFireTrail()` в `src/BirdRuntime.ixx` + `FrameUpdate`.
- **Этап 4 (`4.1`):**
  - `GhostCadence`, `CloneBudget`, `IsPoolIdleExpired` в `src/domain/Coverage.ixx` + расширенные тесты в `tests/CoverageTests.cpp`.
  - `src/Materials.ixx` (`CreateFadeControl`, `MakeSurface` с поддержкой `BSLightingShaderProperty` и `BSEffectShaderProperty`, сохранением alpha-выреза текстуры, `silhouetteCutoutReference = 0` и `kRimLighting`).
  - `src/SilhouettePool.ixx` (хуки `ObjectNetCopy`/`ObjectNetProcess` под гейтом аудированных рантаймов, `NormalizeBoneTree`, `BindSkin`, `ReconcileLocals`, пул по `BGSProjectile::formID` с DFS-индексами без удержания живых `NiNode*`, бюджетирование `ClonesPerFrame`/`CloneBudgetMs`, очистка по `IdlePoolSeconds` и градиент остывания).
  - Интеграция в `BirdRuntime::EmitGhostTrails` и `Plugin.cpp` (`FrameUpdate` + `ResetSession`); проверены Release и Diagnostics сборки под `/W4 /WX`.

## Подтверждено в реальной / ручной проверке
- Пока нет (ручной прогон в Skyrim SE/AE запланирован после завершения этапа 5).

## Ожидает реальной / ручной проверки
- `TEST-01..TEST-06` — будут полностью готовы к прогону в Skyrim после генерации `content/FirebirdSpell.esp` в этапе 5.1.

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, а `Materials.ixx` и `SilhouettePool.ixx` используют легковесные value-result структуры вместо `std::expected`, чтобы избежать ICE `C2028` при совместном импорте с `Firebird.Config`.

## Следующие шаги
1. Выполнить задачу `5.1`: `tools/BuildEsp.py` (`--check` + генерация `content/FirebirdSpell.esp`), подключить `espscan.py` и проверку синхронизации FormID в `tools/CheckInvariants.py`, финализировать `docs/TESTING.md` и `README.md`, проверить `Dev.ps1 package`.
