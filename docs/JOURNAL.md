# Инженерный журнал — Firebird

Хронологический журнал исследований, причин сложных багов, принятых и отклонённых решений, а также фактически выполненных проверок. Новые записи добавлять строго **в конец** файла.

<!-- Шаблон записи:
## YYYY-MM-DD — Этап X.Y: краткое название

### Контекст и факты
- ...

### Что сделано и принятые решения
- ...

### Фактически запущенные проверки
- `<команда>` — `<точный результат>`
-->

## 2026-12-02 — Инициализация проекта

### Контекст
- Создана базовая структура проектной документации (`AGENTS.md`, `docs/`, `.editorconfig`, `.gitattributes`) через Zed task `Template: Init AGENTS.md + docs/`.

### Следующие шаги
- Определить требования, декомпозицию этапов в `docs/PLAN.md` и стек проверок в `docs/TESTING.md`.

## 2026-12-02 — Этап 1.1: инженерный каркас, чистый домен, автотесты и инварианты

### Контекст и факты
- Изучены реальные исходники референсных проектов (`GhostTrails`, `STB_ProjectileControl`, `SkywindProjectiles`) и заголовки `CommonLibSSE-NG` (`Projectile.h`, `MissileProjectile.h`, `Actor.h`, `SKSE/API.h`).
- Подтверждено по `CommonLibSSE-NG`:
  - vtable-слоты `MissileProjectile` сдвигаются на `+1` в VR (`UpdateImpl`: SE/AE `0xAB` / VR `0xAC`; `GetGravity`: `0xB5` / `0xB6`; `Unk_C3`: `0xC3` / `0xC4`);
  - `SKSE::Init(skse, false)` помечен `[[deprecated]]` в пользу `SKSE::Init(skse, { .log = false })`;
  - в MSVC 14.44 повторный `#include <expected>` в потребителе C++23-модуля, экспортирующего `std::expected`, вызывает ICE `C2028` (избегается отказом от дублирующего `#include <expected>` в потребителях, аналогично `GhostTrails`).

### Что сделано и принятые решения
- Инициализирован Git (`main`), настроены `.gitignore`, `.gitattributes` (добавлен `*.ixx` и бинарники Skyrim), `.githooks/pre-commit` (`core.hooksPath = .githooks`).
- Настроен `xmake.lua` (C++23 модули, SE/AE/VR, `/W4 /WX`, флаг `diagnostics`, 3 нативных тестовых таргета).
- Реализован чистый домен (`src/domain/`): `Firebird.FlightMath`, `Firebird.Coverage` (с `SurfacePolicy::Projectile` и `SampleCoolingGradient`), `Firebird.Config` (собственный RFC-8259 JSON-парсер на `std::expected` без внешних пакетов и исключений + парсер `Firebird.ini`).
- Созданы unit-тесты `FlightMathTests`, `CoverageTests`, `ConfigTests`, каркас плагина (`PCH.h`, `Logger.ixx`, `Plugin.cpp`), стартовые конфиги (`config/Firebird.ini`, `config/Firebird/FirebirdSpell.json`), `tools/CheckInvariants.py` и `tools/Dev.ps1`.
- Синхронизированы `AGENTS.md` §0, `README.md`, `docs/PLAN.md`, `docs/STATUS.md`, `docs/ARCHITECTURE.md`, `docs/TESTING.md`.

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0`: `[INVARIANT OK]`, `FlightMathTests`/`CoverageTests`/`ConfigTests` пройдены, `Firebird.dll` собрана без предупреждений (`/W4 /WX`), `compile_commands.json` сгенерирован.

## 2026-12-02 — Этап 2.1: конфигурация, vtable-хуки MissileProjectile, поиск цели и управляемый полёт

### Контекст и факты
- Проверены реальные сигнатуры `RE::TESDataHandler::LookupForm`, `RE::TES::ForEachReferenceInRange` (принимает `RE::TESObjectREFR*`), `RE::NiAVObject::GetObjectByName`, `RE::TESObjectREFR::GetHandle` (не-`const`) и `RE::ObjectRefHandle::get()`.
- Убран `#include <expected>` из `src/PCH.h` для чистой работы с `import Firebird.Config` в MSVC 14.44.

### Что сделано и принятые решения
- Реализованы модули `src/Settings.ixx`, `src/Targeting.ixx`, `src/BirdRuntime.ixx`, `src/ProjectileHooks.ixx` и полная проводка жизненного цикла в `src/Plugin.cpp`.
- Поиск цели использует `ForEachReferenceInRange` + быстрый путь для NPC (`currentCombatTarget`) + троттлинг повторного сканирования (`0.15` с) при отсутствии цели.
- Все ссылки между кадрами хранятся строго в `RE::ObjectRefHandle` / `RE::ActorHandle`.
- Хуки `FrameUpdate` и `Shutdown` защищены гейтом аудированных рантаймов (SE 1.5.97 / AE 1.6.1170 / VR 1.4.15) и проверкой опкода `0xE8`.

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]`, 3 набора unit-тестов, сборка `Firebird.dll` Release, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка с `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).

## 2026-12-02 — Этап 3.1: отложенная огненная полоса (`FireTrail`)

### Контекст и факты
- По `CommonLibSSE-NG/src/RE/P/Projectile.cpp` подтверждено, что `RE::Projectile::LaunchSpell` конструирует `LaunchData` через `a_spell->GetAVEffect()->data.projectileBase` и `a_shooter->GetParentCell()`, поэтому оба поля проверяются перед спавном.

### Что сделано и принятые решения
- В `src/domain/FlightMath.ixx` добавлена функция `ComputeFireTrailOrigin` (смещает точку спавна на `32` ед. горизонтально позади птицы без занижения координаты Z, чтобы капля не спавнилась под землёй и не пересекалась с фантомом птицы).
- В `src/BirdRuntime.ixx` добавлена ограниченная очередь `pendingDrops_` (макс. `64`) и `FlushFireTrail()` с `swap` буфера, RAII-защитой от реентрантности `spawningFireTrail_` и вызовом строго из `FrameUpdate` в `src/Plugin.cpp`.
- Расширен `tests/FlightMathTests.cpp` (тесты смещения позади, вертикального полёта и переменной скорости).

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]`, все 3 набора unit-тестов, `Firebird.dll` без предупреждений, `compile_commands.json`).

## 2026-12-02 — Этап 4.1: 3D-шлейф силуэтов крыльев (`Materials.ixx` + `SilhouettePool.ixx`)

### Контекст и факты
- Изучены реальные реализации `GhostTrails/src/Materials.ixx`, `GhostTrails/src/Geometry.ixx`, `GhostTrails/src/Plugin.cpp`, а также заголовки `CommonLibSSE-NG` (`RE::Main::QFrameAnimTime()`, `RE::TESObjectREFR::Get3D(bool)`, `RE::NiObject::AsParticlesGeom()`, `RE::NiParticles`, `RE::NiBillboardNode`).
- Для исключения конфликта C++23-модулей MSVC 14.44 с `<expected>` модули `Materials.ixx` и `SilhouettePool.ixx` возвращают value-result структуры (`FadeControlResult`, `SurfaceResult`) без исключений.

### Что сделано и принятые решения
- Расширен чистый домен `src/domain/Coverage.ixx` (`GhostCadence`, `CloneBudget`, `IsPoolIdleExpired`) и добавлены unit-тесты в `tests/CoverageTests.cpp`.
- Реализован `src/Materials.ixx`: клонирование `BSFadeNode` (`unk154 = 0`), создание уникального `BSLightingShaderProperty` + `NiAlphaProperty` для `BSLightingShaderProperty` и `BSEffectShaderProperty` (с безопасным fallback на `fxwhite.dds` при отсутствии `sourceTexture` у эффект-материала), сохранением alpha-выреза текстуры и преднастроенным `kRimLighting`.
- Реализован `src/SilhouettePool.ixx`: хуки `ObjectNetCopy`/`ObjectNetProcess` под гейтом аудированных версий, `NormalizeBoneTree`, `BindSkin`, `ReconcileLocals()`, отсечение частиц/билбордов (`AsParticlesGeom` / предок `NiBillboardNode`), пул по `BGSProjectile::formID` с без-указательной сигнатурой `NodeSignature` и DFS-индексами `sourceIndex` (нуль удерживаемых живых `NiNode*`), `visibleStep = 1/255` дедупликацией, бюджетированием `ClonesPerFrame`/`CloneBudgetMs`, очисткой по `IdlePoolSeconds` и градиентом остывания `SampleCoolingGradient`.
- Выполнена интеграция в `src/BirdRuntime.ixx` (`EmitGhostTrails`) и `src/Plugin.cpp` (`FrameUpdate` + `ResetSession`).

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 32 файла, 3 набора unit-тестов включая новые тесты `CoverageTests`, `Firebird.dll` Release без предупреждений, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).
