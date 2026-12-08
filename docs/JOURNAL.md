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

## 2026-12-02 — Этап 5.1: детерминированный `FirebirdSpell.esp`, `espscan.py` и авто-инвариант FormID

### Контекст и факты
- Проверены реальные бинарные записи и оффсеты из `D:\Games\stb\Data\Skyrim.esm` через `espscan.py` (`Firebolt` `00012FD0`, `FireboltProjectile01` `00012E84`, `FireDamageFFAimed` `00012F03`, `FireBallExp01` `000439C0`, `FireBarrierHazardDropCatapult` `000EE9F5`, `FXSummonHazardPlacer` `00095456`, `fcHawkGO` `00105821`).
- Подтверждено, что `FXbirdOPreyNoNestACT` (`fcHawkNoNest.nif`) имеет огромные границы (`OBND` со сдвигом на >3000 ед. из-за запечённой траектории полёта в небе), тогда как `Critters\fcHawk\fcHawkGO.nif` отцентрирован в `(0, 0, 0)` и идеально подходит для снаряда.
- Подтверждено по `Skyrim.esm` (`CWCatapultExp` -> `FireBarrierHazardDropCatapult`, `FXSummonHazardPlacer` -> `SummonFXLightHazard`), что `EXPL.DATA[0x10]` (`impactPlacedObject`) напрямую ставит `BGSHazard` при попадании снаряда в любую поверхность; для `MGEF.DATA` подтверждён точный оффсет `castingArt = 0x5C` и `dualCastScale = 0x70`.

### Что сделано и принятые решения
- Создан самодостаточный детерминированный генератор `tools/BuildEsp.py` (`--check`) и сгенерирован ESL-плагин `content/FirebirdSpell.esp` (2266 байт, 9 записей: `FirebirdProj` `0x800`, `FirebirdExplosion` `0x801`, `FirebirdEffect` `0x802`, `FirebirdSpell` `0x803`, `FirebirdTrailSpell` `0x810`, `FirebirdTrailEffect` `0x811`, `FirebirdTrailProj` `0x812`, `FirebirdTrailExpl` `0x813`, `FirebirdTrailHazard` `0x814`).
- Расширен `tools/CheckInvariants.py`: проверка байтовой идентичности `content/FirebirdSpell.esp` с `tools/BuildEsp.py`, флага ESL `0x0200`, `FormVersion = 44`, синхронизации FormID между `BuildEsp.py` и `config/Firebird/FirebirdSpell.json`, а также запуск `espscan.py`.
- Финализированы `docs/PLAN.md`, `docs/STATUS.md`, `docs/ARCHITECTURE.md`, `docs/TESTING.md` и `README.md`.

### Фактически запущенные проверки
- `python .\tools\BuildEsp.py` / `python .\tools\BuildEsp.py --check` — `EXIT 0` (`2266 bytes, ESL flag=0x200`).
- `python 'D:\Games\SkyrimTools\scripts\esp\espscan.py' .\content\FirebirdSpell.esp text 'Firebird'` и `dump` для `01000800`/`01000803`/`01000810`/`01000814` — `EXIT 0`, все 9 записей и подзаписи декодируются без ошибок.
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` с проверкой ESP/FormID/espscan, все 3 набора unit-тестов, `Firebird.dll`, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package` — `EXIT 0` (`dist\Firebird-0.1.0-Release.zip`: `Firebird.dll`, `Firebird.ini`, `FirebirdSpell.json`, `FirebirdSpell.esp`, `README.md`).

## 2026-12-02 — Исправление флага AoE в `FirebirdEffect`, настройка тестового спелла и деплой в MO2

### Контекст и факты
- При аудите `FirebirdSpell.esp` перед деплоем в MO2 обнаружено, что `FirebirdEffect` (`MGEF 0x01000802`) унаследовал битовую маску `0x10221805` от одиночного `Firebolt` (`00012F03`), включая бит `EffectSettingData::Flag::kNoArea = 1 << 11` (`0x00000800`), который блокирует площадной урон радиусом `15` футов.
- По `Skyrim.esm` (`MGEF 0001CEA1 FireDamageFFAimedArea`) и `CommonLibSSE-NG/include/RE/E/EffectSetting.h` подтверждена корректная маска `0x10221005` (без `kNoArea`) и поле `spellmakingArea` по смещению `DATA+0x2C`.
- Во время деплоя процесс `ModOrganizer` активен, поэтому `profiles\SBORKA\modlist.txt` и `plugins.txt` не редактировались снаружи (активация выполняется через `F5` в MO2).

### Что сделано и принятые решения
- В `tools/BuildEsp.py` снят флаг `kNoArea` у `FirebirdEffect` (`0x10221005`), добавлен параметр `spellmaking_area = 15`, а тестовое заклинание `FirebirdSpell` (`0x01000803`) настроено для удобного спам-тестирования: `cost = 25` маны, `charge_time = 0.35` с, `min_skill = 0`, `magnitude = 60`, `area = 15`.
- Пересобран `content/FirebirdSpell.esp` (2266 байт, ESL `0x0200`) и пересобран пакет `dist/Firebird-0.1.0-Release.zip`.
- Выполнен деплой в `D:\Games\stb\[F9] Mod Organizer\mods\Firebird` (`FirebirdSpell.esp`, `SKSE\Plugins\Firebird.dll`, `Firebird.pdb`, `Firebird.ini`, `Firebird\FirebirdSpell.json`).

### Фактически запущенные проверки
- `python .\tools\BuildEsp.py` — `EXIT 0` (`2266 bytes, ESL flag=0x200`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 45 файлов, 3 набора unit-тестов, `Firebird.dll`, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy -DeployDir 'D:\Games\stb\[F9] Mod Organizer\mods\Firebird'` — `EXIT 0`.
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package` — `EXIT 0` (`dist\Firebird-0.1.0-Release.zip`).

## 2026-12-02 — Этап 7.1: динамические взмахи крыльев (`FirebirdHawk.nif` + процедурный аниматор в C++)

### Контекст и факты
- Базовый прогон MVP в Skyrim SE 1.5.97 подтверждён пользователем: `Firebird.log` чист (все хуки на месте, 0 предупреждений), заклинание работает.
- При разборе `meshes\critters\fchawk\fchawknonest.nif` из `Skyrim - Meshes0.bsa` подтверждено:
  - поддерево `BirdOPreyBody01` (5 жёстких `BSTriShape`, ванильные текстуры `FXbird01.dds`) уже ориентировано клювом по `+Y` (`Y = [-91.8, +48.2]`) и имеет 4 разделённых узла крыльев (`bopWingR05`/`bopWingR06`, `bopWingL05`/`bopWingL06`);
  - оригинальные ключевые кадры Bethesda вращают крылья строго по оси `Y` на частоте ~2.5 Гц;
  - по `CommonLibSSE-NG/src/RE/N/NiMatrix3.cpp` подтверждён знак `MakeYRotation(a_angle)`: положительный угол поднимает правое крыло (`+X`), отрицательный — опускает (крен вправо при `yawRate > 0` имеет отрицательный угол).

### Что сделано и принятые решения
- Создан детерминированный экстрактор `tools/BuildHawkNif.py` (`--check`), генерирующий чистый SSE NIF `content/meshes/Firebird/FirebirdHawk.nif` (9298 байт, `user=12/user2=100`, 5 `BSTriShape`, масштаб `0.55`, без `NiPathInterpolator`, `NiTransformController`, `EditorMarker` и Havok).
- В `src/domain/FlightMath.ixx` добавлен `WingFlapController` (ускорение взмахов на взлёте/наборе высоты/вираже, фазовое запаздывание кончиков крыльев, затухание в планирование при крутом пикировании, плавный крен корпуса в вираже).
- В `src/domain/Config.ixx` и `config/Firebird/FirebirdSpell.json` добавлена секция `wingAnimation` с настраиваемыми именами узлов крыльев/корпуса.
- В `src/BirdRuntime.ixx` и `src/Plugin.cpp` добавлен `AnimateWings(delta)` с вызовом `rootNode->Update(updateData)` строго до `EmitGhostTrails`, благодаря чему 3D-шлейф фиксирует последовательные фазы взмаха.
- `tools/BuildEsp.py` переключён на `Firebird\FirebirdHawk.nif`, `tools/Dev.ps1` копирует `content/meshes/`, `tools/CheckInvariants.py` проверяет целостность `FirebirdHawk.nif`.

### Фактически запущенные проверки
- `python .\tools\BuildHawkNif.py` / `--check` — `EXIT 0` (`9298 bytes, SSE user2=100, 5 BSTriShape, 4 wing joints`).
- `python .\tools\BuildEsp.py` — `EXIT 0` (`2263 bytes, ESL flag=0x200`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 36 файлов включая `FirebirdHawk.nif`, `FlightMathTests`/`CoverageTests`/`ConfigTests` пройдены, `Firebird.dll` собрана под `/W4 /WX`, `compile_commands.json` обновлён).

## 2026-12-02 — Этап 7.2: двухслойный облёт препятствий (3D Havok Context Steering + `BSNavmesh` A*)

### Контекст и факты
- Проверены реальные заголовки `CommonLibSSE-NG` (`bhkPickData.h`, `bhkWorld.h`, `TESHavokUtilities.h`, `BSNavmesh.h`, `NavMesh.h`, `TESObjectCELL.h`, `CollisionLayers.h`, `hkVector4.h`, `CFilter.h`):
  - `RE::bhkWorld::PickObject` (vtable `0x33`) принимает `bhkPickData` (`0xD0`) в масштабе `bhkWorld::GetWorldScale()` под `RE::BSReadLockGuard{ world->worldLock }`;
  - `RE::BSNavmeshEdgeExtraInfo::type` — `EnumSet<EDGE_EXTRA_INFO_TYPE, uint32_t>`, где `kPortal == 0`, поэтому проверка типа должна сравнивать `underlying()` / значение напрямую, а не `.any(kPortal)`;
  - чтобы исключить любые блокировки внутри шага физики Havok, вся навигация (`UpdateNavigation`) вынесена строго на главный поток в `FrameUpdate`, а `OnProjectileUpdate` только читает кэшированное направление `steeringDir` и применяет его относительно живой позиции `currentPos`.

### Что сделано и принятые решения
- Создан чистый доменный модуль `src/domain/Navigation.ixx`: 13-лучевой 3D Context Steering (`BuildProbeDirections`, `EvaluateContextSteering` с бонусом проёмов, отталкиванием от нормали стены и гистерезисом стороны облёта) и ленивый ограниченный A* по графу треугольников/порталов (`FindNavPath`, `SimplifyWaypoints`, `AdvanceWaypoint`).
- Создан инфраструктурный модуль `src/ObstacleAvoidance.ixx`: raycast-обёртка под единым `BSReadLockGuard` с фильтрацией твёрдых слоёв (`IsSolidObstacleLayer`) и игнорированием птицы/кастера/цели/акторов; поиск ближайших треугольников `BSNavmesh` (с пропуском `kDeleted` и `closedDoors`), обход меж-ячеечных порталов и подъём путевых точек на `navmeshFlightHeight` с проверкой потолка/притолоки верхним лучом.
- В `src/domain/Config.ixx` и `config/Firebird/FirebirdSpell.json` добавлена секция `avoidance`; `flight.turnRateDegPerSec` в `FirebirdSpell.json` повышен до `240.0` для уверенного прохождения дверных проёмов и поворотов в помещениях.
- В `src/BirdRuntime.ixx` и `src/Plugin.cpp` подключён `UpdateNavigation(delta)` в `FrameUpdate` и применение `steeringDir` + `avoidanceTurnBoost` в `OnProjectileUpdate` (при прямой видимости цели вблизи птица пикирует прямо в цель без облёта).
- Добавлен новый набор unit-тестов `tests/NavigationTests.cpp` (8 контрактов), расширен `tests/ConfigTests.cpp`, обновлены `xmake.lua` и `tools/Dev.ps1`.

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 50 файлов, 4 набора unit-тестов `FlightMathTests`/`CoverageTests`/`NavigationTests`/`ConfigTests`, `Firebird.dll` Release без предупреждений под `/W4 /WX`, `compile_commands.json` обновлён).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).
## 2026-12-02 — Этап 7.3: улучшенный поиск пути, мили-логика, удержание высоты >= 1 м, таймаут 3 с без цели, замедление крыльев на 30% и SKSE Menu Framework

### Контекст и факты
- После ручного прогона Этапов 7.1–7.2 в Skyrim SE 1.5.97 пользователь запросил 6 доработок: улучшить надёжность поиска пути до цели, удалять снаряд через 3 с при отсутствии цели, исправить поведение в ближнем бою, удерживать высоту не ниже 1 м над землёй до момента захода на взрыв, замедлить взмахи крыльев на 30% и добавить меню настроек в SKSE Menu Framework.
- По реальным заголовкам и окружению подтверждено:
  - `RE::Projectile::Kill()` (`CommonLibSSE-NG/include/RE/P/Projectile.h:238`, `RELOCATION_ID(42930, 44110)`) чисто уничтожает снаряд без ложного взрыва при вызове с главного потока (отложено через `pendingKills_` + `FlushExpiredKills()` вне `UpdateImpl`).
  - В MO2 пользователя установлен `SKSE Menu Framework` (`ToggleKey = F1`, `EnableCyrillic = true`); из-за алфавитного порядка загрузки DLL (`Firebird.dll` загружается раньше `SKSEMenuFramework.dll`) статический `GetModuleHandle(L"SKSEMenuFramework")` в официальном заголовке может вернуть `nullptr`, поэтому связывание вынесено в ленивый `SettingsMenu::Register()` на `kDataLoaded` по проверенным C-экспортам из `SKSEMenuFramework.h`.
- Выявлены 5 корневых причин неточностей поиска пути в Этапе 7.2: ранний возврат `hit = false` в `CastWorldRayLocked` при попадании в триггер/актора перед твёрдой стеной; поиск `goalNode` по точке торса вместо позиции ног цели на полу; передача `hasDirectLosToTarget = false` вместо видимости активного NavMesh-вейпоинта (`hasLosToGoal`); отсутствие LOS-срезания (string-pulling) вейпоинтов; нехватка широких лучей peel-off (`±108°`) и лимита узлов A* (`512` -> `1536`) + частичного best-progress fallback.

### Что сделано и принятые решения
- `src/domain/FlightMath.ixx`: добавлены `FinishReason::NoTargetTimeout`, `noTargetTimeout = 3.0f`, `meleeEngageDistance = 360.0f`, `meleeTurnMultiplier = 2.5f`, `meleeMinSpeed = 650.0f`, `EngageHomingEarly()`, адаптивное ускорение разворота и сброс скорости на крутых виражах в ближнем бою; базовая частота взмахов крыльев снижена на 30% (`2.8` -> `1.96` Гц).
- `src/domain/Navigation.ixx`: веер расширен до 15 лучей (`±108°`), добавлена чистая политика высоты `ApplyGroundClearance` (`minGroundClearance = 70.0f` ~1 м до `diveDistance = 260.0f` при чистом LOS), раздельная проверка `hasLosToGoal` и частичный best-progress fallback в `FindNavPath`.
- `src/ObstacleAvoidance.ixx`: сквозной raycast (до 3 сегментов) мимо игнорируемых коллайдеров/акторов, нижний луч высоты `ProbeGroundAltitudeLocked` + `UpdateGroundClearanceOnly` для полёта без цели, поиск `goalNode` по позиции ног цели, LOS string-pulling вейпоинтов, прямой удар без обхода при видимой цели в пределах `diveDistance`.
- `src/BirdRuntime.ixx` и `src/Plugin.cpp`: добавлены `pendingKills_` + `FlushExpiredKills()`, пропуск дуги взлёта при спавне рядом с ближним врагом и ранний выход из `Launch`, отказ от хранения сырых `ResolvedProfile*` в `ActiveBird` (безопасно при перезагрузке конфига из UI).
- `src/domain/Config.ixx`, `src/Settings.ixx`, `config/Firebird/FirebirdSpell.json`: добавлены новые поля, чистые сериализаторы `SerializeProfilesJson` / `SerializeGlobalIni`, потокобезопасный `SettingsSnapshot`, живое применение и запись на диск с сохранением неразрешённых профилей.
- `src/SettingsMenu.ixx`: реализовано 4-страничное меню настроек под разделом `Firebird` в `SKSEMenuFramework.dll` с автоопределением кириллицы (`ImFont_FindGlyphNoFallback(0x0410)`) и маршалингом всех мутаций на главный поток через `SKSE::GetTaskInterface()->AddTask`.
- Обновлены unit-тесты `tests/FlightMathTests.cpp`, `tests/NavigationTests.cpp`, `tests/ConfigTests.cpp` и синхронизированы `docs/PLAN.md`, `docs/STATUS.md`, `docs/ARCHITECTURE.md`, `docs/TESTING.md`, `README.md`.

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 51 файл, все 4 набора unit-тестов `FlightMathTests`/`CoverageTests`/`NavigationTests`/`ConfigTests`, `Firebird.dll` Release без предупреждений под `/W4 /WX`, `compile_commands.json` обновлён).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).
## 2026-12-02 — Этап 7.4: ледяное заклинание «Frost Owl» (анимированная SSE-сова из Barn Owls)

### Контекст и факты
- Исследован локальный ассет `barn owls (se-ae)-161267-1-1760188473\Barn Owls (SE)\Data\` (`owl1go.nif`, `owl.dds` 4K DXT5 22 МБ, `owl_n.dds` 2K DXT5 5.5 МБ).
- Бинарный разбор `owl1go.nif` выявил 3 критических факта:
  1. Исходный файл сохранён в формате Skyrim LE (`user=12, user2=83`, `NiTriShape` + LE `NiSkinPartition`), что гарантированно вызывает CTD при загрузке в Skyrim SE/AE;
  2. Кости крыльев в `owl1go.nif` расположены сиблингами (не иерархически), имена левого крыла перепутаны (`BoneLWing02` внутри, `BoneLWing01` снаружи), а веса правого крыла асимметричны (`BoneRWing02` охватывает всего 58 вершин против 466 у `BoneLWing01`);
  3. Исходные текстуры ссылаются на внешний путь `mihail monsters and animals\chicken\owl\*` и имеют размер 28 МБ.
- Проверен формат скинового SSE `BSTriShape` по ванильному `Skyrim - Meshes0.bsa` (`slaughterfish.nif`: `vdesc=0x0005B0007065040A`, 40 Б/верш., `NiSkinInstance` + `NiSkinData` + SSE `NiSkinPartition`) и все ванильные ледяные записи в `Skyrim.esm` (`FrostDamageFFAimedArea 0001CEA3`, `ExplosionRuneFrost01 00044089`, `FrostBarrierHazard01Drop 000590FC`, `HazardWallofFrostSpell 0008F3F5`, `Magic\ExplosionFrost01.nif` и `Magic\FrostBarrier01.nif` в `Skyrim - Meshes1.bsa`).

### Что сделано и принятые решения
- Создан детерминированный конвертер `tools/BuildOwlNif.py` (`--check`), генерирующий:
  - `content/meshes/Firebird/FrostOwl.nif` (562,765 Б, нативный SSE `user=12/user2=100`, ноль LE `NiTriShape`/Havok/`EditorMarker`): скиновый `BSTriShape` `"FrostOwlBody"` (5826 вершин, 10662 треугольника, 5 иерархических костей `OwlBody -> OwlWingLInner -> OwlWingLOuter` / `OwlWingRInner -> OwlWingROuter` с перестроенными симметричными плавными весами и сохранением оригинальной маски тела/хвоста) + жёсткие светящиеся ледяные глаза `BSTriShape` `"FrostOwlEyes"` (662 вершины, 1290 треугольников);
  - автономные текстуры `content/textures/Firebird/FrostOwl.dds` (1024×1024 DXT5 с ледяным перекрасом RGB565-палитры) и `content/textures/Firebird/FrostOwl_n.dds` (1024×1024 DXT5).
- Расширен `tools/BuildEsp.py` и пересобран `content/FirebirdSpell.esp` (4,264 Б, ESL `0x0200`, 18 записей): сохранены без изменений все FormID `Firebird*` (`0x800..0x814`) и добавлен полный ледяной набор `0x820..0x834` (`FrostOwlProj`, `FrostOwlExplosion`, `FrostOwlEffect` с `DualValueModifier` Health+Stamina и `MagicDamageFrost`, `FrostOwlSpell`, `FrostOwlTrailSpell`..`FrostOwlTrailHazard` с `FrostBarrier01.nif` и `HazardWallofFrostSpell`).
- В `config/Firebird/FirebirdSpell.json` добавлен второй профиль `FirebirdSpell.esp|0x000820` с ледяным градиентом 3D-шлейфа, узлами `OwlBody`/`OwlWing*`, `FrostOwlTrailSpell`, облётом препятствий, удержанием высоты `>= 1 м`, таймаутом 3 с и частотой крыльев `1.96` Гц (автоматически подхватывается SKSE Menu Framework).
- Обновлены `tools/CheckInvariants.py` (проверка `FrostOwl.nif`/DDS и всех 18 записей через `espscan.py`), `tools/Dev.ps1` (деплой и упаковка `content/textures/`), `tests/ConfigTests.cpp` (мульти-профильный тест + round-trip) и вся документация.

### Фактически запущенные проверки
- `python tools/BuildOwlNif.py --check` — `EXIT 0` (`562765 bytes, SSE user2=100, skinned BSTriShape + glowing eyes + 1024 DXT5 textures`) + независимый побайтовый аудит блоков NIF и mipmap-цепочек DDS.
- `python tools/BuildEsp.py` и `espscan.py` (`Firebird` + `FrostOwl`) — `EXIT 0` (`4264 bytes, ESL flag=0x200`, все 18 записей подтверждены).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 44 файла, все 4 набора unit-тестов, `Firebird.dll` Release без предупреждений, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).


## 2026-12-02 — Этап 7.5a: Полировка VFX «Frost Owl» (чистый морозный след без сосулек + шлейф мороза на сове) и исследование Dreamsleeve

### Контекст и расследование
- **Наземный след без сосулек:** анализ `Skyrim - Meshes1.bsa` и `Skyrim.esm` показал, что `Magic\FrostBarrier01.nif` содержит блок `IceMesh:0` (выступающие ледяные шипы), тогда как ванильный `Magic\IceHazard01.nif` (используется `HAZD 0x000130F5 IceHazard01`) состоит только из `BSFadeNode -> BSValueNode(AddOnNode26 -> MPS\MPSFrostHazard.nif)` — чистый морозный туман (`MagicIceWisps.dds`) и ледяные искры (`GradIceSparkle.dds`) без сосулек.
- **Шлейф мороза на самой сове:** анализ `meshes\magic\iceprojectile01.nif` и `Skyrim.esm` (`ADDN`) подтвердил, что характерный морозный шлейф ванильных заклинаний холода создаётся через `BSXFlags = 0x11` (`kAnimated | kAddon`) и пару `BSValueNode`: `AddOnNode15` (`MPS\MPSFrostMistTrail01.nif`, холодный пар + снежинки) и `AddOnNode18` (`MPS\MPSFrostMAGIceSpray.nif`, мелкая морозная дымка + искры).
- **Безопасность `SilhouettePool` под CommonLibSSE-NG:** обнаружено, что в `CommonLibSSE-NG` (`RE/B/BSValueNode.h`) `VALUE_NODE_RUNTIME_DATA` не раскрывает `RUNTIME_DATA_CONTENT` в кросс-VR сборке; поэтому в `SilhouettePool::ProjectilePool::Grow` клонированные `RE::BSValueNode` безопасно скрываются и отсоединяются (`DetachChild`) от `ghost.root` после обхода `copied`, полностью исключая дублирование `BSMasterParticleSystem` на 3D-силуэтах и не обращаясь к сырым смещениям.
- **Исследование `D:\projects\Dreamsleeve`:** проверены `Game/Phantom/{Display,Scene}.ixx` и `Core/Phantom/Playback.ixx`: плавное движение фантома реализуется за счёт кольцевого буфера снимков позы + покадровой интерполяции (`lerp` позиции/масштаба, `slerp` вращений, консервативные bounds) с применением прямо на единый живой клон (`previousWorld`/`world`/`local` + сброс `skin->frameID`), что позволяет сделать 2-й вариант заклинания с плавным полётом без дискретных «ступенек».

### Внесённые изменения
- `tools/BuildEsp.py` + `content/FirebirdSpell.esp` (4,263 Б): `FrostOwlTrailHazard` (`0x01000834`) переведён на `Magic\IceHazard01.nif` с `obnd()`.
- `tools/BuildOwlNif.py` + `content/meshes/Firebird/FrostOwl.nif` (563,000 Б): добавлена функция `pack_bs_value_node` (точный 85-байтовый SSE-формат из `iceprojectile01.nif`), `BSXFlags = 0x11`, дочерние `AddOnNode15` и `AddOnNode18`, проверка в `--check`.
- `src/SilhouettePool.ixx`: отсоединение и сокрытие клонированных `RE::BSValueNode` в `ProjectilePool::Grow`.
- Обновлены `docs/PLAN.md`, `docs/STATUS.md`, `docs/ARCHITECTURE.md`, `docs/JOURNAL.md`, `README.md`.

## 2026-12-02 — Этап 7.5b: Плавные фантомы-эхо (Dreamsleeve), 2-е варианты заклинаний и Vertical Vault + Dubins Overshoot

### Контекст и принятые решения
- Пользователь выбрал оба направления для полировки:
  1. **Плавные живые фантомы-эхо (`SmoothPhantom`)** по мотивам `Dreamsleeve` (1–6 фантомов с задержкой по кольцевому буферу поз, без дискретных гост-трейлов) + отдельные 2-е заклинания **`Firebird (Smooth)`** и **`Frost Owl (Smooth)`**;
  2. **Вариант 1 математического облёта препятствий:** потолочный перелёт (**Vertical Vault**) при свободном потолке + кинематический **Dubins Overshoot & Re-Entry** ($R_{\min} = v / \omega_{\max}$) с пролётом вперёд и широким доворотом в цель.
- Ключевая деталь переноса техники `Dreamsleeve` в `SilhouettePool`: перед записью интерполированной матрицы `world` на каждый узел пишется `target.previousWorld = firstPose ? nextWorld : target.world;` (что устраняет строб/шлейф векторов движения TAA), консервативные сферы отсечения (`CoverBound`), `ReconcileLocals()`, сброс `skin->frameID = UINT32_MAX` и плавное пост-ударное долетание и растворение в `SilhouettePoolManager::Tick`.

### Внесённые изменения
- **Чистый домен (`src/domain/`):**
  - `Coverage.ixx`: `GhostTrailMode`, `PoseQuat` (`Mat3ToQuat` по Шепперду, `QuatToMat3`, shortest-arc `SlerpQuat`), `CoverBound`, `PoseSample`, `InterpolatePose`, кольцевой буфер `PoseHistory`, `EchoBirthRamp`, `SampleSmoothPhantomLook`.
  - `Navigation.ixx`: `AvoidanceManeuver`, `VerticalVaultProbe`, `ComputeTurnRadius`, `IsInsideTurningCircle`, `EvaluateVerticalVault`, `EvaluateDubinsOvershoot` и интеграция в `EvaluateContextSteering` с turn-radius padding углов.
  - `Config.ixx`: парсинг, валидация и сериализация новых полей `ghostTrail` (`mode`, `phantomCount`, `phantomBaseDelay`, `phantomDelayStep`, `phantomFadeOut`) и `avoidance` (`verticalVaultEnabled`, `vaultMinCeiling`, `dubinsOvershootEnabled`, `dubinsTurnMargin`).
- **SKSE-интеграция (`src/`):**
  - `SilhouettePool.ixx`: `PhantomOwner`, `GhostSlot::ApplyInterpolatedPose`, `PhantomTrailRecord`, `UpdateSmoothPhantom` и пост-ударное долетание/затухание в `Tick`.
  - `ObstacleAvoidance.ixx` и `BirdRuntime.ixx`: 3 лёгких Havok-луча Vertical Vault под единым `BSReadLockGuard`, передача `turnRateDegPerSec`, покадровое обновление `SmoothPhantom` без `GhostCadence`.
  - `SettingsMenu.ixx`: новые элементы управления для Vertical Vault, Dubins Overshoot и режима `Stepped` / `SmoothPhantom` (с сохранением режимов и имён костей крыльев при сбросе профиля).
- **Контент и конфиги:**
  - `tools/BuildEsp.py` + `content/FirebirdSpell.esp` (6,036 Б, ESL `0x0200`, 24 записи): добавлены `0x01000840..0x01000843` (`Firebird (Smooth)`) и `0x01000850..0x01000853` (`Frost Owl (Smooth)`), все старые FormID `0x800..0x834` не изменены.
  - `config/Firebird/FirebirdSpell.json`: 4 боевых профиля (`0x800`/`0x820` `Stepped`, `0x840`/`0x850` `SmoothPhantom`).
- **Тесты и доки:** расширены `CoverageTests`, `NavigationTests`, `ConfigTests` (включая проверку боевого `FirebirdSpell.json`), синхронизированы `PLAN.md`, `STATUS.md`, `ARCHITECTURE.md`, `TESTING.md`, `README.md`.

## 2026-12-02 — Этап 7.6: UI-пресеты/частота шлейфа, умный приоритет целей и Clairvoyance-навигация в данжах

### Контекст и факты
- После ручного прогона Этапа 7.5b пользователь отметил, что `Smooth` вероятно станет основным режимом, и запросил 3 доработки:
  1. Удобное управление в SKSE Menu Framework для сравнения чистой птицы без Ghost Trails (`enabled = false`) и с меньшим числом силуэтов в секунду;
  2. Умный захват цели: приоритет врагам в бою (`IsInCombat()`) над мирной дичью (условной лисичкой поблизости) и приоритет целям по прямой траектории полёта (`forwardDot`) над чуть более близкими целями, требующими большого доворота;
  3. Применение приёмов ванильного «Ясновидения» (`Clairvoyance` / `BSPathing`) для навигации в данжах.
- По реальным заголовкам `CommonLibSSE-NG` (`RE/P/Pathing.h`, `RE/B/BSPathingLocation.h`, `RE/B/BSPathing.h`, `RE/B/BSNavmesh.h`, `RE/A/Actor.h`) подтверждено:
  - `BSPathBuilder` не имеет релоцированных конструкторов, но нативный движковый резолвер `RE::Pathing::GetSingleton()` + `GetPathingCell` + `RE::BSPathingLocation::ResolveToClosestNavmeshAndTriangle(defaultTriangleFilter)` + `GetNavMeshAndTriangle` полностью релоцирован на SE/AE (с безопасным fallback на `FindNearestNavNode` для VR и высоколетящих птиц);
  - `RE::BSNavmesh::QNavmeshID()` (vtable `01`, не-`const`) возвращает `FormID` `RE::NavMesh`, а `BSNavmeshTriangle::TriangleFlag::kPreferred` (`1 << 6`) помечает приоритетные коридоры данжей.

### Что сделано и принятые решения
- **Умный приоритет целей:**
  - `src/domain/FlightMath.ixx`: добавлены `TargetCandidateInfo`, `TargetScore` и `ScoreTargetCandidate` (Tier 0: активный враг в бою -> Tier 1: враг или в бою -> Tier 2: неагрессивный нейтрал; угловой штраф по `forwardDot` со смягчением в ближнем бою `< 220 u` и бонусом `0.88x` за агрессию на кастера).
  - `src/Targeting.ixx` и `src/BirdRuntime.ixx`: `FindTarget` принимает `forwardDir`, сканирует полный `radiusSq` и ранжирует кандидатов через `ScoreTargetCandidate` по `IsInCombat()`, `IsHostileRelation()`, `currentCombatTarget`/`IsAngryWithPlayer()` и `forwardDot`.
- **Clairvoyance-навигация в данжах:**
  - `src/domain/Navigation.ixx`: добавлены `NavPortal`, поля `portalLeft`/`portalRight`/`hasPortals`/`preferred` в `NavTriangleInfo`, алгоритм «Воронки» `FunnelSmoothCorridor` с автовыравниванием обхода порталов и отступом `wallMargin` от косяков/стен, а также весовой коэффициент `kPreferredStepFactor = 0.78` (`kHeuristicFactor = 0.75`) в `FindNavPath`.
  - `src/ObstacleAvoidance.ixx`: добавлен `ResolveNavNodeClairvoyance` (нативный `RE::Pathing` + `BSPathingLocation` на SE/AE с fallback на `FindNearestNavNode`), заполнение `preferred` и 3D-порталов в `lookupTri` и буст бюджета A* до `>= 3072` узлов в интерьерах (`IsInteriorCell()`).
- **SKSE Menu Framework (`src/SettingsMenu.ixx`):**
  - На вкладке `Wings & Trails` добавлены 4 быстрых 1-кликовых пресета (`Без шлейфа (0)`, `Smooth (3)`, `Редкий (4/с)`, `Частый (18/с)`), слайдер частоты `Силуэтов в секунду (0.5..40 /с)` (синхронизирован с `interval = 1 / rate`) и расширен диапазон `interval` до `2.00 s`.
- **Тесты и документация:** добавлены 3 новых BDD-теста в `tests/FlightMathTests.cpp` и `tests/NavigationTests.cpp`, синхронизированы `docs/PLAN.md`, `docs/STATUS.md`, `docs/ARCHITECTURE.md`, `docs/TESTING.md`, `docs/JOURNAL.md` и `README.md`.

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 44 файла, все 4 набора unit-тестов `FlightMathTests`/`CoverageTests`/`NavigationTests`/`ConfigTests`, `Firebird.dll` Release без предупреждений под `/W4 /WX`, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build` + `deploy` + `package` — `EXIT 0` (`D:\Games\stb\[F9] Mod Organizer\mods\Firebird` и `dist\Firebird-0.1.0-Release.zip`).

## 2026-12-02 — Этап 7.7: `FrostBird` и `LightningBird`, архивация совы, ровный полёт, непрерывный наземный след и исправление UX частоты шлейфа

### Контекст и расследование
- После ручного прогона Этапа 7.6 пользователь сообщил о 4 наблюдениях/запросах:
  1. Смена частоты Ghost Trails в SKSE Menu Framework «как будто почти ничего не меняла» — корневая причина: в меню по умолчанию был открыт профиль #0 (`Firebird 0x800`), а игрок тестировал дублирующее заклинание `Firebird (Smooth) 0x840` (у которого был собственный отдельный профиль в режиме `SmoothPhantom`, игнорирующем `interval`);
  2. Создать стихийных ястребов `FrostBird` и `LightningBird`, а прототип совы (`Frost Owl`) перенести в архив;
  3. Птица сама набирала высоту — причины: стартовый угол `launchPitchOffsetDeg = -18.0` (задирал нос на 18° вверх) и односторонний floor-only `ApplyGroundClearance` (поднимал при просадке, но не удерживал круизный уровень сверху);
  4. Наземный след обрывался на полпути — причины: жёсткий лимит `maxDrops = 24` на птицу в домене/JSON и `HAZD.DATA.limit = 24` при `lifetime = 5.0` с в `FirebirdSpell.esp`.

### Что сделано и принятые решения
- **Архивация совы и 3 стихийных ястреба:**
  - `tools/BuildOwlNif.py`, `content/meshes/Firebird/FrostOwl.nif`, `content/textures/Firebird/FrostOwl*.dds` перенесены в `archive/owl/` (`git mv`), пустой `content/textures/` удалён, `tools/Dev.ps1` очищает устаревшие `FrostOwl.*` из MO2 при деплое.
  - `tools/BuildHawkNif.py` расширен на 3 детерминированных SSE-варианта: `FirebirdHawk.nif`, `FrostBirdHawk.nif` (ледяное свечение + `AddOnNode15/18`, `BSXFlags=0x11`) и `LightningBirdHawk.nif` (электрическое свечение + `AddOnNode33/72`, `BSXFlags=0x11`).
  - `tools/BuildEsp.py` + `content/FirebirdSpell.esp` (6,397 Б, ESL `0x0200`, 27 записей): консолидирован до 3 чистых заклинаний (`Firebird` `0x800..0x814`, `FrostBird` `0x860..0x863` + `0x830..0x834`, `LightningBird` `0x870..0x884`), убраны дубликаты `(Smooth)`; у всех 3 `HAZD` выставлены `limit = 80` и `lifetime = 3.5` с.
- **Ровный круизный полёт vs намеренный бросок в небо:**
  - `src/domain/FlightMath.ixx`: дефолты `launchPitchOffsetDeg = 0.0f`, `launchDelay = 0.12f`.
  - `src/domain/Navigation.ixx`: `IsSkywardCast` (`kSkywardCastMinZ = 0.37f` / ~22°), двусторонний `ApplyGroundClearance(..., skyCast, hasLockedTarget)` с `minGroundClearance = 100.0f` (~1.4 м): при обычном касте птица удерживает заданный уровень над землёй (поднимается ниже порога и плавно гасит подъём/возвращается к круизной высоте выше порога, если нет погони за высокой целью или `VerticalVault`), а при броске в небо (`skyCast == true`) летит вверх свободно (защищается только от пола).
  - `src/ObstacleAvoidance.ixx` и `src/BirdRuntime.ixx`: проброс `bird.skyCast` и углублённый нижний луч (`max(700, clearance * 5)`).
- **Непрерывный наземный след:**
  - `src/domain/FlightMath.ixx` (`FireTrailTracker::Advance`) и `src/domain/Config.ixx`: `maxDrops == 0` трактуется как безлимит (допустимый диапазон `0..1024`, дефолт `0`), старые наземные пятна плавно угасают через `3.5` с, а новые стелятся до самого конца полёта.
- **UX частоты шлейфа в SKSE Menu Framework:**
  - `src/Settings.ixx` + `src/BirdRuntime.ixx` + `src/SettingsMenu.ixx`: lock-free трекинг последнего применённого игроком заклинания (`RecordLastCast` / `LastCastProjectileId`) с автовыбором этого профиля в `SettingsMenu::EnsureDraftSynced()`, добавлена кнопка **«Применить шлейф ко всем птицам»** (копирует режим/частоту/параметры фантомов во все 3 профиля с сохранением стихийных цветов).
  - `src/SilhouettePool.ixx` + `src/BirdRuntime.ixx`: добавлен `DetachPhantomsForBird(birdHandle)` для мгновенного отключения активных фантомов при переключении в `Off` или `Stepped`.
- **Тесты и инварианты:** расширены `FlightMathTests` (безлимитный `maxDrops == 0`, ровный вылет), `NavigationTests` (`TestCruiseAltitudeHoldAndSkywardCast`), `ConfigTests` (3 стихийных профиля `0x800`/`0x860`/`0x870`) и `tools/CheckInvariants.py` (3 NIF, 27 записей ESP, пропуск `archive/`).

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 42 файла, все 4 набора unit-тестов `FlightMathTests`/`CoverageTests`/`NavigationTests`/`ConfigTests`, `Firebird.dll` Release без предупреждений под `/W4 /WX`, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build` + `deploy` + `package` — `EXIT 0` (`D:\Games\stb\[F9] Mod Organizer\mods\Firebird` и `dist\Firebird-0.1.0-Release.zip`).

## 2026-12-02 — Этап 7.8: Плавное наведение и «фаербольный» полёт со скольжением над землёй (Ground Skim)

### Контекст и расследование
- После ручного прогона Этапа 7.7 пользователь дал 2 точных замечания по динамике полёта:
  1. У птиц слишком агрессивная донаводка — разворот к цели ощущается слишком резким;
  2. Из-за двустороннего удержания круизной высоты из Этапа 7.7 возникал эффект «магнита к земле»: при касте сверху или с возвышенности птица тянулась вниз к земле. Требуемое поведение — лететь как обычный проджектайл (типа фаербола) по направлению выстрела, но при приближении к поверхности не взрываться об землю, а плавно выравниваться и скользить над ней.

### Что сделано и принятые решения
- **Плавное наведение без резких рывков:**
  - `src/domain/FlightMath.ixx`: снижены базовые дефолты скорости доворота (`turnRateDegPerSec`: `240 -> 125` град/с, `launchDelay`: `0.12 -> 0.22` с, `meleeEngageDistance`: `360 -> 260` u, `meleeTurnMultiplier`: `2.5 -> 1.60`, `meleeMinSpeed`: `650 -> 620` u/s).
  - Добавлена smoothstep-рампа входа в хоминг (`0.35` с после отложенного старта `launchDelay > 0`, обходится в ближнем бою и при экстренном облёте/выходе от земли) и мягкое сглаживание доворота при малых углах до цели (`< 20°`), что даёт кинематографичную дугу без дёргания и сохраняет точность прямых unit-тестов (`launchDelay == 0`).
  - `src/domain/Navigation.ixx`: снижен `avoidanceTurnBoost` (`1.85 -> 1.45`) и синхронизирован дефолт `turnRateDegPerSec = 125.0f` в `EvaluateContextSteering`.
- **«Фаербольный» полёт + односторонняя подушка скольжения над землёй (Ground Skim):**
  - `src/domain/Navigation.ixx`: `ApplyGroundClearance` переведена в односторонний режим (только снизу вверх): убрано любое притягивание сверху вниз (`ground magnet` полностью устранен). При полёте горизонтально или вверх на высоте `>= minGroundClearance` вектор скорости не модифицируется (`outEnforced = false`). При снижении к поверхности включается динамическая подушка выравнивания (`baseBuffer + sin^2 * 190` u), квадратично гасящая `velocity.z -> 0` к уровню `minGroundClearance`; при просадке ниже порога птица плавно поднимается обратно и выставляет флаг `outUrgentPullUp` / `SteeringOutput::urgentGroundPullUp`.
  - `src/domain/FlightMath.ixx` и `src/BirdRuntime.ixx`: защита Ground Skim работает даже во время фазы `FlightPhase::Launch` (`allowSteerInLaunch`), а при `urgentGroundPullUp` гарантируется ускоренный доворот (`>= 320` град/с), чтобы бросок вниз у самой земли выводил птицу в скольжение вместо взрыва о пол.
  - `src/ObstacleAvoidance.ixx`: в `ProbeGroundAltitudeLocked` добавлен 2-точечный пробоотбор с упреждением вперёд (короткий горизонтальный луч + луч вниз впереди, плюс детекция восходящего склона `normal.z > 0.35`, объединение через `std::min`, чтобы обрывы никогда не тянули вниз) и ускоренное зондирование (`0.02` с) в `UpdateGroundClearanceOnly` при снижении или близости к поверхности.
- **Конфиг, меню, тесты и документация:**
  - `config/Firebird/FirebirdSpell.json`: все 3 стихийных профиля (`0x800`, `0x860`, `0x870`) обновлены на плавные дефолты (`launchDelay: 0.22`, `turnRateDegPerSec: 125.0`, `meleeEngageDistance: 260.0`, `meleeTurnMultiplier: 1.60`, `meleeMinSpeed: 620.0`, `avoidanceTurnBoost: 1.45`).
  - `src/SettingsMenu.ixx`: обновлены подписи/подсказки высоты скольжения над землёй (Ground Skim) и кнопка `Reset Active Profile Defaults`.
  - `tests/FlightMathTests.cpp`, `tests/NavigationTests.cpp`, `tests/ConfigTests.cpp`: добавлены/обновлены BDD-тесты (`TestSmoothHomingRampAndLaunchGroundSkim`, `TestFireballFlightAndGroundSkimNoTopMagnet`, обновлён `TestGroundClearancePriorityAndTerminalDive` и проверки конфига).
  - Синхронизированы `docs/PLAN.md`, `docs/STATUS.md`, `docs/ARCHITECTURE.md`, `docs/TESTING.md`, `docs/JOURNAL.md` и `README.md`.

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 42 файла, все 4 набора unit-тестов `FlightMathTests`/`CoverageTests`/`NavigationTests`/`ConfigTests`, `Firebird.dll` Release без предупреждений под `/W4 /WX`, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build` + `deploy` + `package` — `EXIT 0` (`D:\Games\stb\[F9] Mod Organizer\mods\Firebird` и `dist\Firebird-0.1.0-Release.zip`).
## 2026-12-02 — Этап 7.9: Двухфазный Ground Skim, прогрессивный доворот вблизи и пресеты «Классический / Только GhostTrails»

### Контекст и расследование
- После ручного прогона Этапа 7.8 пользователь подтвердил улучшение плавности и подушки выравнивания и сформулировал 3 точечных требования:
  1. После срабатывания подушки выравнивания должно включаться притягивание к земле, чтобы птица следовала рельефу на спусках, но до касания подушки по-прежнему летела как обычный фаербол;
  2. Способность доворачивать должна прогрессивно усиливаться по мере приближения к цели, чтобы птица не могла промахнуться или уйти в орбиту;
  3. Вернуть в SKSE Menu Framework возможность включить самый первый удачный вариант «только GhostTrails».
- Проверка `src/SilhouettePool.ixx` показала, что `NodeSlot::ignoreSourceHidden = (source == &liveRoot)` уже реализован и для `Stepped`, и для `SmoothPhantom` — значит выставление `Flag::kHidden` на живом `rootNode` снаряда чисто скрывает твёрдую модель ястреба, сохраняя полную видимость светящихся 3D-силуэтов GhostTrails.

### Что сделано и принятые решения
- **Двухфазный Ground Skim с защёлкой следования рельефу (`groundSkimLatched`):**
  - `src/domain/Navigation.ixx`: `ApplyGroundClearance` получила параметр `bool* ioGroundSkimLatched = nullptr` (проброшен через `EvaluateContextSteering`, `ObstacleAvoidance::UpdateGroundClearanceOnly` / `UpdateBirdNavigation` и `ActiveBird::groundSkimLatched`). Пока флаг `false`, притягивание сверху полностью выключено (чистый фаербол); как только срабатывает нижний подъём или подушка выравнивания (не при `skyCast`), флаг защёлкивается в `true`, после чего на спусках/гребнях холмов (вне мёртвой зоны `10 u`) включается мягкое притягивание вниз (`desiredHugZ = -0.42 * pullFrac`, без флага `urgentPullUp`), уступающее финальному пикированию, `VerticalVault` и набору высоты к высокой цели.
  - `src/ObstacleAvoidance.ixx`: при защёлкнутом `groundSkimLatched` глубина нижнего луча увеличивается до `max(900, minGroundClearance * 6)`, а плавное следование рельефу отделено от `avoidanceTurnBoost` (`boostTurn` активируется только при обходе препятствий или `urgentGroundPullUp`, кэшируемом в `AvoidanceState::cachedUrgentGround`).
- **Прогрессивное усиление доворота + геометрический анти-промах:**
  - `src/domain/FlightMath.ixx`: на дистанции `>= 3 * meleeEngageDistance` (`780 u`) сохраняется плавная базовая дуга `125°/с` с smoothstep-входом и мягким `< 20°` затуханием; в зоне `260..780 u` темп доворота непрерывно растёт до `meleeTurnMultiplier`, а внутри `meleeEngageDistance` (`< 260 u`) — до `meleeTurnMultiplier * 3.8x`.
  - Первая попытка 60 Гц регрессионной симуляции против быстро стрейфящей боковой цели выявила пролёт мимо на `1400 u/s` при стандартном замедлении `1800 u/s^2` и потолке `2.8x`. Добавлены: геометрический порог анти-промаха $\omega_{\text{geom}} = 2.1\text{–}2.2 \cdot v \sin\theta / d$ (обеспечивающий радиус виража $R < d / (2\sin\theta)$), плавное снятие far-range демпфирования при сближении и ускоренное `2.2x` аэродинамическое торможение (`brakingForTightTurn`) на резком вираже вблизи — после чего 60 Гц симуляция перехвата стабильно даёт прямое попадание (`dist <= 35 u`).
- **Классический GhostTrails и «Только GhostTrails» (`hideBaseMesh`) в SKSE Menu Framework:**
  - `src/domain/Config.ixx`: добавлено опциональное поле `GhostTrailConfig::hideBaseMesh` (дефолт `false`) с поддержкой JSON-парсинга и `SerializeProfilesJson`.
  - `src/BirdRuntime.ixx`: `EmitGhostTrails` выставляет `Flag::kHidden` на живом `rootNode` при `enabled && hideBaseMesh` и снимает его в остальных режимах.
  - `src/SettingsMenu.ixx`: вкладка `Wings & Trails` реорганизована в 2 компактных ряда 1-кликовых пресетов без обрезки справа (`Классический GhostTrails (18/с)` — исходный `Stepped` `0.055s`/`0.45s`/`16` слотов, `Только GhostTrails (без меша)` с `hideBaseMesh = true`, `Плавный Smooth (3)`, `Редкий (4/с)`, `Без шлейфа (0)`), добавлен чекбокс `Скрыть базовую модель (только силуэты GhostTrails)`, комбобокс `Stepped` переименован в `Классический GhostTrails (Stepped)`, а «Применить шлейф ко всем птицам» синхронизирует также `hideBaseMesh` и `poolSlots`.
- **Тесты и документация:** добавлен `TestProgressiveProximityHomingCannotMiss` в `tests/FlightMathTests.cpp`, расширены `tests/NavigationTests.cpp` (5 новых проверок двухфазного Ground Skim) и `tests/ConfigTests.cpp` (round-trip `hideBaseMesh`), обновлены все 6 проектных документов и `README.md`.

### Фактически запущенные проверки
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0` (`[INVARIANT OK]` 42 файла, все 4 набора unit-тестов `FlightMathTests`/`CoverageTests`/`NavigationTests`/`ConfigTests`, `Firebird.dll` Release без предупреждений под `/W4 /WX`, `compile_commands.json`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics` — `EXIT 0` (диагностическая сборка `FIREBIRD_DIAGNOSTICS` без предупреждений под `/W4 /WX`).
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build` + `deploy` + `package` — `EXIT 0` (`D:\Games\stb\[F9] Mod Organizer\mods\Firebird` и `dist\Firebird-0.1.0-Release.zip`).

## 2026-12-03 — Этап 7.10: Вылет при касте LightningBird

- Пользователь подтвердил вылет при касте. По `RunicInfusion.log`, очередной `LightningBird` (`FE051873`) запущен в 01:58:13.868. Профиль заклинания использовал `Stepped`. Отчёт WER `8b23badf-0255-41ea-804c-b3dad5b42ef6` фиксирует сбой в 01:58:14.957 (МСК), исключение `0xC0000005` в `clr.dll` 4.8.9363.0. Сопоставление RVA `0x28F27` с PDB Microsoft даёт `ThreadSuspend::SuspendRuntime+0xFB`. Инструкция читает память по `r15+8`; стек и регистры исходного вылета отсутствуют. Источник некорректного указателя пока неизвестен.
- В активной сборке одновременно загружались .NET Script Framework 15 с crash log, Trainwreck и Crash Logger SSE 1.25.0. Ни один не записал стек этого вылета. Падение от 2026-12-02 в `SSEDisplayTweaks.dll` относится к другому сеансу.
- В MO2 пакета `STB` файлы Trainwreck и побайтово идентичный дубль `NetScriptFramework.SkyrimSE.dll` из `NetScriptFramework/Plugins` скрыты с суффиксом `.mohidden`. Дубль ранее вызывал `InvalidOperationException` при сканировании плагинов. В конфиге .NET Script Framework выставлено `Debug.CrashLog.Enabled = 0`, исходник сохранён с суффиксом `.bak-firebird-ctd-20261203`. Единственный настроенный логгер — Crash Logger SSE с PDB.
- Проверен повторный запуск `SBORKA` через SKSE. Firebird загрузил 3 профиля, а .NET Script Framework — 5 плагинов без ошибки сканирования. При повторном быстром касте процесс завершился в 02:09:02.711. WER `cf9780fc-e0f5-4eca-b0ca-5004b45e2bb4` указал `ntdll!RtlpCoalesceFreeBlocks+0x116` (`0xC0000005`), в операции слияния свободных блоков кучи.
- ProcDump перехватил первое исключение следующего воспроизведения в 02:12:24. Стек с PDB ведёт из `BSJobs__JobThread::ExecuteJobQueueSlot` через `UpdateImpl::Thunk`, `BirdRuntime::OnProjectileUpdate` и `QueueFireTrailDrops` в перераспределение `std::vector<PendingFireDrop>`. Состояние полёта и очереди были общими для рабочих потоков и `FrameUpdate`, а записи выполнялись без синхронизации.
- Убрали хук `UpdateImpl`. `UpdateFlight` копирует хендлы из `Projectile::Manager` под `projectileLock` и обновляет уникальные ракеты на главном потоке. `FrameUpdate` очищает очереди после обхода. Хуки гравитации и ориентации читают атомарный снимок, который очищается вместе с игровой сессией.
- `.\tools\Dev.ps1 check` — `EXIT 0` при повторном запуске с доступом к каталогу CommonLibSSE-NG. Прошли инварианты (42 файла), `FlightMathTests`, `CoverageTests`, `NavigationTests` и `ConfigTests`. Собран `Firebird.dll` под `/W4 /WX`, сгенерирован `compile_commands.json`. Первый запуск под песочницей прошёл инварианты и остановился на `os.cd` при подключении CommonLibSSE-NG.
- После исправления `.\tools\Dev.ps1 check` — `EXIT 0` (43 файла, 4 набора тестов, сборка DLL под `/W4 /WX`, `compile_commands.json`). `TestProjectileModePublication` проверяет независимые режимы активных снарядов, дефолт движка, смену профиля и очистку снимка.
- В MO2 установлены свежие `Firebird.dll` и `Firebird.pdb`, хеши совпадают с локальной сборкой, хеш пользовательского `FirebirdSpell.json` совпадает до и после установки.
- Стресс-прогон в Skyrim SE 1.5.97 (MO2 `SBORKA`): не менее 63 кастов `LightningBird` без вылета. Профиль `Stepped`, наземный след включён, минимальная зарегистрированная пауза между запусками — 0,547 с. `Reflyem.log` подтвердил попадания. ProcDump сохранил два снимка стартового исключения в `SkyrimSE.exe+0x12F3127`, после которого игра продолжила запуск. Во время серии кастов новых дампов и отчётов WER не появилось.

## 2026-12-04 — Этап 7.11. Общая анимация управляемых снарядов

- Общий полёт уже применялся к любому `MissileProjectile` с профилем. В отдельный `ProjectileAnimator` перенесено обновление позы крыльев и добавлен необязательный массив `nodeAnimations` для вращения и качания дочерних узлов NIF.
- Аниматор использует время полёта конкретного снаряда, обновляет текущий 3D один раз после применения позы, до захвата силуэтов. Список дополнительных анимаций копируется при регистрации. Сырые ссылки на 3D между кадрами не хранятся.
- `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — `EXIT 0`. Инварианты и четыре набора unit-тестов прошли, `Firebird.dll` собран под `/W4 /WX`, `compile_commands.json` сгенерирован. Игровой прогон `TEST-24` ожидается.

## 2026-12-04 — Этап 7.12. Переиспользование расчётов взмахов

- `ResolvedProfile` преобразует параметры взмахов при загрузке и изменении конфига. `AnimateProjectiles` готовит коэффициенты сглаживания один раз на кадр и передаёт их всем активным аниматорам крыльев. Фаза, углы и крен по-прежнему зависят от состояния каждого снаряда.
- `Dev.ps1 test` с исходным контроллером — `EXIT 0`. Его результаты зафиксированы как эталон для `TestWingFlapReferenceSequence`. Новый расчёт точно совпал с эталоном при взлёте, наборе высоты, развороте, пикировании, длинном и нулевом кадре и смене параметров.
- `Dev.ps1 check` — `EXIT 0`. Прошли инварианты и четыре набора unit-тестов, `Firebird.dll` собран под `/W4 /WX`, `compile_commands.json` сгенерирован. Игровой прогон `TEST-07` ожидается.

## 2026-12-04 — Этап 7.13. Интеграция заклинаний птиц с Разрушением

- В `Skyrim.esm` проверены списки эффектов Fireball, Ice Storm и Chain Lightning. Их Impact, Intense Flames, Frost Slow, Deep Freeze и Disintegrate подключены к соответствующим боевым `SPEL` Firebird. В трёх основных `MGEF` минимальный навык задан как 25, что соответствует существующему перку стоимости `DestructionApprentice25`. По выбору пользователя сохранён текущий способ получения через `player.addspell`.
- В Skyrim SE 1.5.97 обе ветви `MagicItem::CalculateCost` сходятся к обработке `kModSpellCost` при заданном кастере, включая ветвь с `CostOverride`. Базовая стоимость сохранена в записи `SPIT`. Наземный след запускается с исходным кастером и использует эффекты ванильных стен.
- `BuildEsp.py --check` подтвердил 6 593 байта. Сравнение бинарных записей сохранило все 27 FormID и обнаружило изменения только в трёх боевых `SPEL` и их `MGEF`. Все пять ссылок на эффекты разрешились в `Skyrim.esm`. Новый инвариант нашёл 6 расхождений в прежнем ESP и 0 в новом.
- `Dev.ps1 check` — `EXIT 0`. Прошли инварианты, четыре набора unit-тестов и сборка DLL, сгенерирован `compile_commands.json`. Игровой прогон `TEST-25` ожидается.

## 2026-12-04 — Этап 7.14. Ember Drake

- Добавлены `EmberDrakeProj` (`0x890`), `EmberDrakeEffect` (`0x891`) и `EmberDrakeSpell` (`0x892`). Бинарное сравнение с предыдущим ESP подтвердило совпадение всех 27 существовавших записей. Дракон переиспользует огненный взрыв и наземный след Firebird и использует те же эффекты Разрушения.
- Оригинальный SSE NIF сгенерирован из восьми жёстких мешей, 1 186 треугольников и двух сгибов крыла с каждой стороны. PyNifly 30.4.0 прочитал геометрию, родительские узлы, цвета и материалы. Предпросмотр нейтральной позы проверен с трёх ракурсов. Общий размах составляет около 116 игровых единиц. Узел `AddOnNode05` сверён с `FireballProjectile01.nif` и `Skyrim.esm`.
- `BuildEsp.py --check`, `BuildHawkNif.py --check`, `BuildDrakeNif.py --check` и полный `Dev.ps1 check` — `EXIT 0`. Прошли инварианты, четыре набора unit-тестов и сборка DLL, сгенерирован `compile_commands.json`.
- В MO2 `SBORKA` установлены ESP, DLL/PDB, NIF и `EmberDrake.json` со сверкой SHA-256. Хеши пользовательских `Firebird.ini` и `FirebirdSpell.json` совпадают до и после установки. `espscan.py` нашёл все три формы Ember Drake в установленном ESP. Первый игровой каст `TEST-26` ожидается.

## 2026-12-04 — Фабрика заклинаний и цикл полёта Ember Drake

У дракона использовался контроллер ястреба, а два сегмента хвоста синхронно качались с частотой 1,75 Гц. Семь угловых дорожек задают взмах, складывание внешней секции крыла, движение корпуса и запаздывание кончика хвоста. В генераторе удлинена шея и расширена внешняя часть перепонки. При бинарном сравнении с предыдущим FirebirdSpell.esp изменились три байта в OBND снаряда дракона. По NIF и профилю отрендерен цикл из 32 кадров.

Общий runtime и пакет Firebird собираются отдельно. Arc Ring собран фабрикой из самостоятельного описания; espscan прочитал ArcRingProj, ArcRingEffect и ArcRingSpell. Остаток игровой приёмки описан в TEST-26 и TEST-27.

## 2026-12-04 — Вылет Scaleform в SBORKA и редактор заклинаний

- Отчет от 16:37:54 фиксирует падение Skyrim SE 1.5.97 внутри распределителя Scaleform при SetHealthMeterPercent. SmoothCam находится в цепочке GFx Invoke, TooManyNotifications в цепочке HUDMenu. Последние записи Firebird.log относятся к пакетному сохранению профилей. По последовательности событий причинную связь с Firebird установить нельзя.
- Лог d3dx9_42 за этот запуск фиксирует Initialize для EngineFixes.dll 7.0.20 и EngineFixesMemoryPatch.dll 1.1. Основной патч настроен заменять глобальный распределитель и распределитель Scaleform. Отдельный патч памяти входит в основной мод с v5.2.0. Для проверки гипотезы двум файлам отдельного патча в моде SSE Fixes добавлен суффикс .mohidden. [Журнал выпусков Engine Fixes](https://www.nexusmods.com/skyrimspecialedition/mods/17230?tab=logs)
- Новый редактор получает список из связей SPEL/MGEF/PROJ, меняет только выбранный профиль, отображает Е/е и сохраняет дорожки и параметры соседних профилей. Обновленная DLL и символы скопированы в Firebird в SBORKA со сверкой SHA-256. Пользовательские INI и JSON сверены с резервными копиями. Полный Dev.ps1 check завершился кодом 0. Прогон TEST-28 не завершен после остановки управления Windows по Esc.

## 2026-12-04 — Наведение после переходов и обновление Ember Drake в SBORKA

- В запуске с 16:59 до 17:02 Firebird загрузил четыре профиля. RunicInfusion записал каст Ember Drake и семь кастов Firebird. У ястребов действовали `NearestHostile`, радиус 3 000 и доворот 125°/с. Журнал релизной DLL не фиксирует захват цели.
- Проверка изменений выявила две точки отказа. Кадровый обработчик мог пропускать все обновления на основании текущего состояния игрока. Снаряд мог навсегда сохранить пустой хендл кастера при раннем обнаружении в очереди движка. Очистка перенесена на события смерти и смены локации, хендл теперь обновляется из записи летящего снаряда. Атомарный снимок режимов снова публикуется сразу после шага полёта, перед выпуском наземного следа и захватом силуэтов.
- В MO2 оставались ESP и NIF прототипа дракона, а его JSON использовал процедурные крылья и две синусоиды хвоста. Установлены ESP с новыми границами модели, новый NIF и семь запечённых дорожек. Настройки полёта, наземного следа и GhostTrails перенесены из установленного профиля. Хеши сверены, прежние файлы сохранены для отката.
- `Dev.ps1 check` вернул 0. Прошли четыре набора C++-тестов, тест фабрики и сборка DLL. `BuildEsp.py --check`, `BuildDrakeNif.py --check`, espscan и валидатор установленного профиля вернули 0. Новые DLL и PDB установлены в SBORKA со сверкой SHA-256. Проверка траекторий и анимации в Skyrim ведётся по TEST-29.

## 2026-12-05 — Свечение Firebird и плавный шлейф ястребов

- Все пять частей огненного ястреба использовали серое свечение с множителем 1.0. Новый янтарный материал близок к FrostBird и LightningBird по расчётной яркости эмиссии. Узел искр `AddOnNode05` сверён с `FireballProjectile01.nif` из Skyrim - Meshes1.bsa.
- В установленном JSON все три ястреба использовали `Stepped`, поэтому силуэты оставались на местах захвата и затухали. В SBORKA восстановлен `SmoothPhantom` с интерполяцией поз и запаздыванием каждого силуэта. Обновлённая огненная модель установлена вместе с JSON, предыдущие файлы сохранены для отката.
- Полный `Dev.ps1 check` вернул 0. `BuildHawkNif.py --check` подтвердил три установленных NIF, а валидатор принял обновлённый профиль SBORKA. Сверка SHA-256 подтвердила установку модели и профиля. Результат сравнения яркости и движения в Skyrim отслеживается в TEST-30.

## 2026-12-05 — Наземный след под траекторией птиц

- Точки наземного следа смещались на 32 единицы по новому курсу птицы, даже если относились к ранее пройденному отрезку. Конструктор `Projectile::LaunchData` в CommonLib назначал каждой капле ячейку исходного кастера.
- Очередь хранит исходные пройденные точки. После обхода менеджера луч Havok помогает выпустить каплю ближе к поверхности. Нативный запуск использует ячейку полёта и исходного кастера. Исправление применяется ко всем профилям с включённым `fireTrail`.
- Полный `Dev.ps1 check` вернул 0. Прошли проверка инвариантов, четыре набора C++-тестов, тест фабрики и сборка DLL. Непрерывность пятен в SBORKA проверяется по TEST-31.

## 2026-12-07 — Птицы продолжают полёт и поиск цели в бою

- Ранее поиск начинался от летящей птицы, а полёт завершали таймеры `noTargetTimeout` и `maxFlightTime`. У Missile PROJ также есть движковая дальность. Сравнение `distanceMoved` и `range` сверено с реализацией продления полёта в STB_ProjectileControl и полями CommonLibSSE-NG.
- Для профилей с `continueInPlayerCombat` во время боя снаряд игрока сохраняется после обоих таймеров. Движковая дальность расширяется на экземпляре и восстанавливается после боя или сброса сессии. Пустой поиск от снаряда запускает поиск ближайшего врага вокруг игрока с тем же радиусом. Если оба поиска пусты, снаряд летит вокруг игрока. Попадания остаются штатными.
- Полный `Dev.ps1 check` вернул 0. В SBORKA установлены DLL, символы и JSON с включённым флагом у трёх ястребов. SHA-256 установленных файлов проверен, два JSON прошли валидатор. Результат захвата цели в Skyrim отслеживается по TEST-32.

## 2026-12-07 — Патруль ястребов и боевой захват во всей загруженной области

- Добавлены `Timed`, `Combat` и `Patrol` в профиле полёта и Firebird / Spells. Три ястреба используют `Patrol`. Старый булев параметр читается с совместимым завершением полёта вне боя.
- При начале боя захват переключается на ближайшего к игроку врага в активных ячейках Skyrim. Общий обход `TES::ForEachReference` обслуживает новые боевые захваты за кадр. Пока цели нет, птица кружит поблизости. Во время мирного ожидания временно прекращается выпуск наземных пятен, а воздушный шлейф виден по профилю.
- Полный `Dev.ps1 check` вернул 0. Прошли четыре набора C++-тестов, тест фабрики, инварианты и сборка. DLL, символы и мигрированный JSON установлены в SBORKA со сверкой SHA-256. Оба JSON прошли валидатор. Реальный переход с патруля на атаку проверяется по TEST-33.

## 2026-12-07 — Переполнение очереди прозрачной геометрии и ограничение патруля

- В `crash-2026-12-07-18-20-11.log` Skyrim SE 1.5.97 упал в задаче `BSAccumProcess::DoSceneListAccumRegisterJob` по цепочке `StartGroupingAlphas → ClearGeometryGroupPasses → ClearAllRenderPasses`. По коду движка и регистрам `RDI` указывал на `SkyrimSE.exe+3495BD0` при начале массива `+3490BD0` и размере группы `0x28`. Это индекс 512. Инициализатор `+F45B0` создаёт 512 групп. Очистка передала значение `1` как адрес `BSBatchRenderer`, поэтому обращение с `RCX = 0x29` к `[RCX + 0x20]` упало на адресе `0x49`.
- Runic Infusion записал 32 запуска Firebird с 24 различными идентификаторами в логе. Последний запуск был в 18:20:10.448. Журнал отдельного GhostTrails за это же время фиксирует подготовку силуэтов актёра. Пул общий для рендера Skyrim. Эти записи позволяют связать сбой с нагрузкой сцены, а число одновременно живых птиц и вклад каждого источника из журнала не восстанавливаются.
- Старый `MaxActiveBirds` ограничивал трекинг, а снаряды сверх него продолжали нативный полёт. `MaxPlayerPatrols = 6` добавляет замену старейшего ожидающего экземпляра с завершением на главном потоке. Снаружи цель патруля поднята со 160 до 560 единиц. На открытом воздухе защита от столкновения с землёй действует без обратного притягивания к земле.
- Полный `Dev.ps1 check` вернул 0. В SBORKA установлены DLL, символы и INI с лимитом. Хеши сверены, два профиля прошли валидатор. Повтор серии кастов и игровой прогон высоты отслеживаются по TEST-34.

## 2026-12-08 — Стихийные стражи и общая квота

- Добавлены три 30-секундных усиления на себя. Страж появляется каждые три секунды и ищет ближайшего врага в пределах 1200 единиц от заклинателя. Полёт, попадание и визуальные эффекты используют боевое заклинание своей стихии и его профиль. Служебные PROJ различают стражей и обычные снаряды, в том числе при очистке после загрузки.
- `FirebirdBirdLimit` с начальным значением 6 управляет общими слотами стражей и патруля игрока. Запуски стражей резервируют слот до регистрации. При заполненной квоте такт пропускается. Исходный `MaxPlayerPatrols` используется как резерв для конфигураций без GLOB.
- Полный `Dev.ps1 check` вернул 0. Прошли четыре набора C++-тестов, тест фабрики, инварианты и сборка. Проверка генератора ESP и сравнение с предыдущим файлом подтвердили сохранение всех 30 старых записей. ESP, DLL и символы установлены в SBORKA со сверкой SHA-256. Оба JSON прошли валидатор. Игровая приёмка отслеживается по TEST-35.
## 2026-12-08 — Developer API v1 (C-ABI, C++ Builder SDK, Papyrus и живой редактор форм)

- Заложен фундамент публичного Developer API v1 для сторонних SKSE-плагинов и Papyrus без привязки к версии CommonLibSSE и без создания нестабильных runtime-форм в сейвах: постоянные записи `SPEL`/`MGEF`/`PROJ` продолжают собираться офлайн через `BuildSpell.py`, а в рантайме доступно живое обратимое редактирование любых загруженных форм (`SPEL`, `MGEF`, `PROJ`, `EXPL`), динамическая регистрация и патчинг профилей, произвольные стражи, программный запуск с оверрайдами и подписка на события (`Tracked`, `TargetChanged`, `Finished`).
- В чистый домен выделен `src/domain/Json.ixx` (парсер + `MergeObjects`), добавлен `src/domain/SpellPatch.ixx`, а `src/domain/Config.ixx` получил поддержку `schemaVersion: 2` (`presets` + `extends` с глубоким слиянием и защитой от циклов, `guardians[]`). На первом прогоне `ConfigTests` выявил два реальных краевых случая в `SpellPatch.ixx`: чтение алиаса `"effect"` рядом с `"mgef"` и обязательность префикса `0x` для голых runtime FormID (чтобы слова вроде `"bad"` не разбирались как `0xBAD`). Оба исправлены до интеграции.
- Опубликованы `include/Firebird/FirebirdAPI.h` (чистый C11/C++17+ ABI), `include/Firebird/FirebirdBuilder.hpp` (fluent SDK) и `scripts/source/FirebirdAPI.psc` (21 native-функция, все мутации маршалятся на главный поток через `AddTask` по `FormID`). В `tools/CheckInvariants.py` добавлен авто-инвариант `check_public_api_abi`. Написано подробное руководство с примерами `docs/DEVELOPER_API.md`.
- Факты проверок: полный `Dev.ps1 check` вернул 0 (инварианты, 5 наборов C++ unit-тестов вкл. standalone `Firebird.ApiTests`, `Firebird.ValidateProfile`, `SpellFactoryTests.py`, `Firebird.dll` под `/W4 /WX`, `compile_commands.json`); таблица экспортов `Firebird.dll` подтвердила экспорт `Firebird_GetApiV1`; `papyrusc.py compile scripts/source/FirebirdAPI.psc --check` подтвердил компиляцию скрипта (`checked 1 of 1: FirebirdAPI`). Игровая приёмка отслеживается в `TEST-36`.
## 2026-12-08 — Релизная упаковка v0.2.0

- Версия плагина поднята с `0.1.0` до `0.2.0` (`xmake.lua`, `src/Plugin.cpp`, `src/PluginApi.ixx`, `tests/ApiHeaderTests.cpp`, `README.md`, `docs/TESTING.md`).
- Конвейер упаковки (`tools/Dev.ps1 package` + `tools/SplitPackage.py`) дополнен компиляцией `scripts/source/FirebirdAPI.psc` в `Scripts/FirebirdAPI.pex` (через `papyrusc.py`) и включением `Scripts/Source/FirebirdAPI.psc`, `SDK/include/Firebird/FirebirdAPI.h`, `SDK/include/Firebird/FirebirdBuilder.hpp` и `SDK/DEVELOPER_API.md` в `ProjectileRuntime-0.2.0-Release.zip` и `Firebird-0.2.0-Release.zip`.
- Факты проверок: `Dev.ps1 check` — код 0 (инварианты по 139 файлам, 5 наборов C++ unit-тестов, `Firebird.ValidateProfile`, `SpellFactoryTests.py`, `Firebird.dll` v0.2.0 под `/W4 /WX`, `compile_commands.json`); `Dev.ps1 package` — код 0 (`compiled 1 of 1: FirebirdAPI`); `BuildSpell.py examples/ArcRing/ArcRing.json dist/ArcRing.zip --check` — код 0.
## 2026-12-08 — Исправление LNK2001 для `PluginApi::detail::g_host` в C++23-модуле на сторонних версиях MSVC

- На другой версии компилятора MSVC линковка `Firebird.dll` падала с `PluginApi.ixx.obj : error LNK2001: unresolved external symbol Firebird::PluginApi::detail::g_host`. Причина: нетривиальная глобальная переменная `inline Host g_host{}` и таблица `inline const FirebirdApiV1 g_table` (берущая адреса `inline`-колбэков) находились внутри `export namespace Firebird::PluginApi`, из-за чего компилятор эмитил в `PluginApi.ixx.obj` внешнюю ссылку на `g_host` без COMDAT-определения.
- Исправление: в `src/PluginApi.ixx` пространство `Firebird::PluginApi::detail` вынесено за пределы `export namespace`, а с `g_host`, `g_table` и всех функций реализации модуля снят спецификатор `inline`, так что `PluginApi.ixx.obj` всегда эмитит сильные определения символов (`section != 0`), а потребители видят только 5 экспортируемых функций.
- Проверки: `Dev.ps1 check` — код 0 (инварианты, 5 наборов unit-тестов, `Firebird.ValidateProfile`, `SpellFactoryTests.py`, `Firebird.dll`), разбор COFF-таблицы `PluginApi.ixx.obj` подтвердил сильные определения `g_host` и `g_table`, таблица экспортов `Firebird.dll` сохранила `Firebird_GetApiV1`.
## 2026-12-08 — Настраиваемая орбита, подавление коллизий до попадания и `ActorCause` для `Hazard` (Этап 9.2)

- Проведён бинарный аудит `SkyrimSE.exe` (1.5.97) и заголовков `CommonLibSSE-NG` для двух задач:
  1. **Подавление коллизий до взрыва:** проверка `MissileProjectile::AddImpact` (vtable `0xBD` SE/AE, `0xBE` VR) показала, что функция в движке возвращает `ImpactData*` (результат используется сразу в `HandleHits` по адресу `0x7524B8`), поэтому безопаснее и чище перехватывать `Projectile::HandleHits(RE::Projectile*, RE::hkpCollidable*)` (vtable `0xBE` SE/AE, `0xBF` VR, `0x1407521F0`): возврат `true` (`0x7525E5: mov al, 1`) сигнализирует `UpdateImpl`, что фатального столкновения не произошло, и снаряд продолжает полёт без вмешательства во внутренние коллекторы Havok.
  2. **Гарантия `ActorCause` для `Hazard`:** разбор `Projectile::Explode` (`0x74C925`) и `Explosion` (`0x73803C`) подтвердил цепочку передачи `projectile->GetActorCause() -> explosion->SetActorCause(...) -> hazard->SetActorCause(...)`, причём `Hazard::SetActorCause` (`0x1407411D0`) заполняет как `ownerActor`, так и `ExtraActorCause`. Разбор деструктора `ActorCause` (`0x3E04E0` / `0x3E0760`) подтвердил, что при `actorCauseID == 0xFFFFFFFFu` движок пропускает обращение к глобальной таблице и освобождает структуру через `RE::free` при обнулении `refCount`.
- Реализация:
  - В домен (`FlightMath.ixx`, `Guardian.ixx`, `ProjectileModes.ixx`, `Config.ixx`) добавлены настраиваемые радиусы и высоты орбиты (`patrolOrbitRadius`, `guardianOrbitRadius`, `patrolOutdoorHeight`, `patrolIndoorHeight` + опциональные оверрайды в `guardians[]`), чистая политика `ShouldSuppressCollision(ignoreCollisionUntilImpact, hasLockedTarget, targetDistance, collisionEnableDistance)` и lock-free флаг `ignoreCollisions` в `ProjectileModeSnapshot`.
  - В `ProjectileHooks.ixx` установлены vtable-хуки `MissileProjectile::HandleHits` (`0xBE`/`0xBF`) и страховочный `Hazard::Initialize` (`0xA2`/`0xA3`), а также `EnsureActorCause` (вызывается при `FlushFireTrail`, `LaunchGuardian`, `LaunchGuided`, `TryTrack` и как fallback в `Hazard::Initialize`). Пространство `detail` вынесено за пределы `export namespace` по образцу фикса LNK2001.
  - Настройки выведены в SKSE Menu Framework (`SettingsMenu.ixx`) и `FirebirdBuilder.hpp` (`ProfileBuilder`).
- Проверки: добавлены unit-тесты `TestConfigurablePatrolOrbitAndCollisionSuppression`, `TestOrbitAndCollisionConfigRoundTrip` и расширен `TestProfileBuilder`; полный `Dev.ps1 check` прошёл с кодом 0. Игровая проверка зафиксирована в `TEST-37`.
## 2026-12-08 — Режим «только NavMesh» (`avoidance.havokEnabled`) и адаптивное кружение у стен (Этап 9.3)

- Ранее в `ObstacleAvoidance::UpdateBirdNavigation` навигация по `BSNavmesh` была жёстко привязана к Havok: без `bhkWorld` функция выходила сразу, а `BuildNavWaypoints` запускался только после того, как Havok-луч прямой видимости упирался в стену. Кроме того, `ComputePlayerPatrolPoint` жёстко ставил точку на `+45°` фиксированного радиуса без учёта стен и потолков, из-за чего при приближении игрока к стене птицы тянулись в точку за стеной.
- Реализован независимый флаг `avoidance.havokEnabled` (по умолчанию `true` — JSON, SKSE Menu `Firebird / Spells`, `FirebirdBuilder.hpp`): при `havokEnabled = false` и `navmeshEnabled = true` навигация не делает ни одного вызова `bhkWorld::PickObject` / `worldLock` (ни в `UpdateGroundClearanceOnly`, ни в `UpdateBirdNavigation`, ни в `ComputeSafePatrolPoint`), строя маршруты исключительно через Clairvoyance `BSPathing` + A* + Funnel по `BSNavmesh` с прямым пикированием на дистанции `diveDistance`.
- Реализовано адаптивное кружение у стен (`ComputeSafePatrolPoint`, связка A+B+C):
  - **A (NavMesh BFS):** ограниченный обход (до 96 треугольников) по смежным рёбрам/порталам от треугольника игрока (`CollectReachableNavOrbitArea`) — никогда не перепрыгивает сквозь глухие стены в соседнюю комнату и сдвигает опорные точки внутрь треугольника от граничных стеновых рёбер.
  - **B (Сдвиг центра + разворот на свободную полудугу):** `ComputeAdaptiveNavOrbitPoint` смещает центр орбиты от стены к открытой части комнаты и при блокировке передней дуги инвертирует `orbitDirection` (`+1 <-> -1`, с гистерезисом `0.75` с).
  - **C (Опциональный Havok-контроль стен и потолка):** при `havokEnabled = true` `ApplyHavokOrbitWallAndCeiling` ограничивает якорь и итоговую точку под реальным потолком (луч снизу вверх от уровня пола, чтобы не промахиваться мимо низкого потолка), откатывает точку от декораций/колонн на `wallMargin` и при тесной стене разворачивает дугу на открытую сторону.
- Проверки: добавлены unit-тесты `TestWallAwareNavOrbitAndHavokClamp` (`NavigationTests`), проверка `orbitDirection = -1` (`FlightMathTests`), round-trip `havokEnabled = false` (`ConfigTests`) и `ProfileBuilder` (`ApiTests`); полный `Dev.ps1 check` прошёл с кодом 0. Игровая проверка зафиксирована в `TEST-38`.
## 2026-12-08 — Дистанция прямого возврата к игроку (`flight.patrolReturnDistance`, Этап 9.4)

- По результатам полевого теста добавлена настраиваемая дистанция прямого возврата `flight.patrolReturnDistance` (по умолчанию `1800.0` u, диапазон `[0, 15000]`, `0` = выкл.) в `FlightMath.ixx`, `Config.ixx`, `SettingsMenu.ixx` и `FirebirdBuilder.hpp`.
- Чистая функция `EvaluatePatrolReturnToPlayer` реализует защёлку с гистерезисом: при удалении патрулирующей птицы/стража от точки над игроком (`ComputePatrolReturnAnchor`) на расстояние `>= patrolReturnDistance` включается `ActiveBird::returningToPlayer`, обход Havok/NavMesh пропускается, страж снимает лимит `waitingSpeed`, и птица летит строго по прямой обратно к игроку до входа внутрь `min(patrolReturnDistance * 0.65, max(orbitRadius * 0.85, 160))`, после чего плавно возобновляет кружение.
- Проверки: расширены `FlightMathTests`, `ConfigTests` и `ApiHeaderTests`; полный `Dev.ps1 check` прошёл с кодом 0. Игровая проверка зафиксирована в `TEST-39`.

## 2026-12-08 — Три стихийных роя бабочек с запечённой анимацией, посадкой и отложенным взрывом (Этап 9.5)

- Проведён бинарный анализ ванильных бабочек/мотыльков в `Skyrim - Meshes0.bsa` (`crittermothmonarch.nif`, `crittermothblue.nif`, `dlc01\critters\ancestormoth.nif`): крылья деформируются скиннингом (`NiSkinInstance` на 2 костях), где анимация взмахов и полётного покачивания задаётся ключевыми кадрами трансляции `NiTransformData` (`FlightLoop` и `LandingLoop`), а не поворотом.
- Создан детерминированный генератор `tools/BuildButterflyNif.py`, собирающий `FireButterfly.nif`, `FrostButterfly.nif` и `LightningButterfly.nif` со скиннингом, нормализованными костями `ButterflyBody` / `ButterflyWingFlap`, стихийным свечением и `AddOnNode05` / `15` / `33`, и экспортирующий точные запечённые дорожки (`--dump-tracks`).
- Реализована полноценная система роёв и посадки со взрывом:
  - В чистом домене создан модуль `src/domain/Swarm.ixx` (`ComputeSiblingLaunch`, `ComputeBonePerchPose`, `ComputeFallbackPerchPose`, `StepPerchGroup`), в `FlightMath.ixx` добавлены `SampleBakedScalar`, `SampleBakedTranslation`, `SampleNodeScalar` и `AdvanceClockOnly`, а `Config.ixx` и `FirebirdBuilder.hpp` получили секции `swarm`, `perch` и `translate`-дорожки с фильтром состояния (`all`/`flight`/`perched`/`armed`).
  - В `ProjectileRuntime.ixx` добавлен спавн веера из 4 сиблингов (`FlushSwarmBursts`, немедленный трекинг на том же кадре с подавлением коллизий), привязка севших бабочек к костям врага с fallback-распределением по золотому углу, независимый подсчёт стеков по `(targetFormId, projectileBaseId)` с 1-секундным таймером (`armed`) и отложенная детонация (`FlushPerchDetonations`: `PlaceObjectAtMe` взрыва с `ActorCause` + `CastSpellImmediate` контактного стихийного заклинания по цели и врагам в радиусе `320` u).
  - В `tools/ButterflyRecords.py` и `tools/BuildEsp.py` добавлены 15 новых записей (`0x8B0..0x8D4`) в `FirebirdSpell.esp` (всего 55 записей), создан `config/Firebird/Butterflies.json`, поднят `MaxActiveBirds = 48` в `config/Firebird.ini`, добавлена секция «Рой и посадка со взрывом» в `Firebird / Spells`.
- Факты проверок: `python tools/BuildButterflyNif.py --check` (0), `python tools/BuildEsp.py --check` (0), полный `Dev.ps1 check` — код 0 (инварианты по 146 файлам вкл. `check_butterfly_spells` и `check_butterfly_nifs`, 5 наборов unit-тестов, `Firebird.ValidateProfile`, `SpellFactoryTests.py`, `Firebird.dll` с `/W4 /WX`, `compile_commands.json`); выполнен деплой в MO2 `SBORKA`. Игровая приёмка отслеживается в `TEST-40`.
## 2026-12-08 — Этап 9.5b: исправление рекурсивного спавна роя бабочек (~40 -> ровно 5) и хаотичный 3D-полёт
- **Проблема из ручной проверки:** при одном касте заклинания бабочек спавнилось ~40–48 бабочек вместо 5, и они летели излишне синхронно и симметрично.
- **Подтверждённая первопричина рекурсии:** `FlushSwarmBursts()` вызывал `RE::Projectile::Launch()` для 4 сиблингов, добавлял их в `pendingSwarmSiblings_` и сразу же вызывал `TryTrack()` в том же кадре. У только что созданного снаряда Skyrim ещё не успевает проинициализировать `runtime.linearVelocity` (оно равно `{0, 0, 0}`), поэтому `FlightController::Initialize()` возвращал `init.Finished() == true`, а `TryTrack()` **удалял сиблинга из `pendingSwarmSiblings_`** и выходил без добавления в `birds_`. На следующем кадре движок заполнял скорость сиблингов, `UpdateFlight()` снова передавал их в `TryTrack()`, где `pendingSwarmSiblings_` уже был пуст (`isSwarmSibling == false`), и каждый из 4 сиблингов ставил новый `PendingSwarmBurst` — каскад `1 -> 5 -> 21 -> 48` (упираясь в `MaxActiveBirds = 48`).
- **Исправление рекурсии (3 уровня защиты в `src/ProjectileRuntime.ixx`):**
  1. Постоянная карта `knownSwarmSiblings_` хранит хендлы всех выпущенных сиблингов до их фактического уничтожения (очистка в `Reset()` и `PruneInvalid()`).
  2. `PendingSwarmSibling` передаёт `shooter` и расчётную `fallbackVelocity` из угла и базовой скорости `BGSProjectile`, так что `TryTrack()` успешно ставит сиблинга на учёт уже на кадре 0 с немедленной публикацией `suppressCollisions = true`.
  3. При раннем возврате `init.Finished()` записи `pendingSwarmSiblings_` и `pendingGuided_` больше не удаляются, а постановка `PendingSwarmBurst` дополнительно защищена `!knownSwarmSiblings_.contains(handle.native_handle())`.
- **Хаотичный 3D-полёт и рассинхронизация (`src/domain/Swarm.ixx`, `Config.ixx`, `ProjectileRuntime.ixx`, `ProjectileAnimation.ixx`, `SettingsMenu.ixx`, `FirebirdBuilder.hpp`, `config/Firebird/Butterflies.json`):**
  - Добавлены настраиваемые `swarm.flutterAmplitude` (`[0..300]`, `105.0` в `Butterflies.json`) и `swarm.flutterFrequencyHz` (`[0.2..6.0]`, `1.45` в `Butterflies.json`), слайдеры в `Firebird / Spells` и опциональные аргументы `ProfileBuilder::Swarm(...)`.
  - По-кастовый `castSeed` в `ComputeSiblingLaunch` нарушает зеркальную симметрию веера (`spreadYawDeg = 75`, `spreadPitchDeg = 32`, `spawnOffsetRadius = 28`, `speedJitter = 0.22`), разводит выход в наведение (`launchDelayOffset` `0.04..0.32` с) и частоты взмахов (`animationSpeedScale` `0.86..1.16`).
  - Во время `Homing` (когда нет срочного уклонения от стен/земли) `StepProjectile` добавляет к look-ahead точке (`280` u) 3D-виляние `ComputeSwarmFlutterOffset` (некратные частоты с золотым сечением, smoothstep-затухание к 0 на дистанции `attachDistance + 25` u для чёткой посадки) и асинхронную модуляцию скорости `ComputeSwarmSpeedWave`.
- **Проверки:** добавлен `TestChaoticSwarmScatterAndFlutter` (`FlightMathTests`) и расширены `ConfigTests`/`ApiHeaderTests`; полный `Dev.ps1 check` (код 0) и деплой в MO2 `SBORKA`. Ручная проверка в Skyrim отслеживается в `TEST-40`.
## 2026-12-08 — Этап 9.5c: облако из 12 медленных бабочек, калибровка стихийных цветов без артефактов, защита от 2x-удвоения и триггер от 3 стаков
- **Наблюдения из ручной проверки (скриншот `Fire Butterflies`):**
  1. На крыльях видны размазанные жёлтые двойники: у всех трёх ванильных мешей бабочек отсутствует `NiAlphaProperty` (`alpha = -1`), поэтому `Materials.ixx` назначал клонам `SmoothPhantom` белую текстуру `fxwhite.dds` (`startIntensity: 3.0`), накладывая яркие непрозрачные силуэты позади медленных бабочек; кроме того, у `ancestormoth.nif` отсутствовал флаг `SLSF2_Double_Sided`, а на всех трёх моделях стоял `SLSF2_Back_Lighting`.
  2. Насыщение текстуры `FXmothMonarch.dds` + агрессивный жёлтый `emissive` давали неоново-жёлтый пересвет на огненных бабочках, а на серо-белой `AncestorMoth.dds` грозовая бабочка выглядела бледной.
  3. Иногда после каста количество бабочек удваивалось: первичный снаряд не заносился в `knownSwarmSiblings_`, и при кратковременном падении скорости ниже `minSpeedThreshold` (`50` u/s) `StepProjectile` снимал первичный снаряд с учёта (`FinishReason::Stopped`) без уничтожения, после чего на следующем кадре он снова попадал в `TryTrack()` и выпускал повторный залп сиблингов.
  4. Пожелание по геймплею: призывать 10–15 бабочек (выбрано 12) вокруг себя, чтобы они медленно и живо порхали вокруг игрока, периодически слетаясь и садясь на врагов, а детонация срабатывала от 3 бабочек вместо 5.
- **Реализация:**
  - **Материалы и NIF (`tools/BuildButterflyNif.py`):** по фактическим средним RGB текстур из BSA откалиброваны материалы в тон ястребам (`Fire`: `emissive=(1.00, 0.24, 0.02)*2.50`, `Frost`: `(0.25, 0.85, 1.00)*3.50`, `Lightning`: `(0.36, 0.52, 1.00)*2.80`), нормализованы масштабы (`1.05` / `0.78` / `1.45`), принудительно выставлен `SHADER_FLAG2_DOUBLE_SIDED` (`0x10`) и снят `SHADER_FLAG2_BACK_LIGHTING` (`0x08000000`) с автопроверкой в `verify_butterfly_nif`. В `Butterflies.json` отключён `ghostTrail` (`enabled: false`).
  - **Устранение 2x-удвоения (`src/ProjectileRuntime.ixx`):** карта переименована в `swarmBurstHandled_` и хранит хендлы **и первичного снаряда, и всех сиблингов** до их уничтожения; в `StepProjectile()` для живых снарядов с `perch.enabled || playerFlight.keepFlying` добавлено восстановление скорости при падении ниже `minSpeedThreshold`.
  - **12-бабочковое облако и поочерёдная посадка (`src/domain/Swarm.ixx`, `Config.ixx`, `Targeting.ixx`, `ProjectileRuntime.ixx`, `SettingsMenu.ixx`, `tools/ButterflyRecords.py`, `config/Firebird/Butterflies.json`, `config/Firebird.ini`):**
    - `spreadYawDeg` расширен до `360°`, `spawnOffsetRadius` — до `240` u; `ComputeSiblingLaunch` при `spreadYawDeg >= 300°` строит 360°-облако вокруг груди игрока; добавлены `ComputeSwarmAmbientOrbit` (смешанные CW/CCW направления, дышащий радиус и плавание по высоте), `ComputeSwarmEngageCooldown` и `ComputeSwarmReengageCooldown`.
    - Рои бабочек выведены из общей квоты ястребов `FirebirdBirdLimit` (`6`), управляются независимой квотой (`36` на кастера) и вытесняют старейшую свободную бабочку при достижении `MaxActiveBirds = 64`.
    - `Targeting::FindTargetFiltered` отсекает цели, на которые уже нацелено/село `>= detonateCount` (`3`) бабочек этой стихии; межпрофильный интервал выпуска `0.30` с гарантирует плавный поочерёдный отлёт даже после мирного кружения; при погоне скорость повышается (`1.55x`), при догоне убегающего игрока — `1.90x`. В `FirebirdSpell.esp` снижена стартовая `PROJ.speed` до `240` и обновлены описания 3 заклинаний.
- **Проверки и деплой:**
  - `python tools/BuildButterflyNif.py --check` и `python tools/BuildEsp.py --check` — код 0.
  - Полный `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check` — код 0 (инварианты по 146 файлам, 5 наборов C++ unit-тестов включая `TestAmbientSwarmCloudAndPacedPerch`, `Firebird.ValidateProfile`, `SpellFactoryTests.py`, `Firebird.dll` с `/W4 /WX`, `compile_commands.json`).
  - Деплой `Dev.ps1 deploy` в MO2 `SBORKA` с проверкой SHA-256 всех 8 артефактов (`Firebird.dll`, `Firebird.pdb`, `Firebird.ini`, `Butterflies.json`, `FirebirdSpell.esp`, 3 `*Butterfly.nif`) и проверкой `Firebird.ValidateProfile.exe` на установленных JSON. Игровая приёмка отслеживается в `TEST-40`.

## 2026-12-08 — Этап 9.5d. Призыв, материалы и звук бабочек

- У старых `PROJ` каждого элемента был активный звуковой цикл. В `MGEF` были циклы экипировки и готовности. Цвет крыльев определялся ванильным DDS поверх локальных источников света и частиц. В новых формах остались звуки зарядки и выпуска, взрыв использует свои прежние звуки. Каждая бабочка получила свой DDS, более слабое свечение и форму без `AddOnNode`. Скиннинг, прозрачность и mip-уровни сохранены.
- Раньше `Reset()` сбрасывал карту выпущенных снарядов, оставляя живые рои в списках движка. Движок мог предъявить прежний снаряд как новый для рантайма. Теперь сброс сессии удаляет снаряды роя до очистки карты. Первичный снаряд может дождаться данных заклинания, а выпущенный снаряд сразу помечается учтённым. Учитываются ожидающие снаряды при проверке квот. Слой `L_NONCOLLIDABLE` проверен по `Skyrim.esm` и `CommonLibSSE-NG` и задан на `PROJ`, чтобы носитель переживал первый кадр у стены или актёра.
- Отсчёт детонации начинается при достижении порога посадок, поэтому время кадра до посадки больше не сокращает задержку. Детонации могут повторно наносить урон одной цели. Формы и профили сохраняют прежние FormID.
- `BuildButterflyNif.py --check` и `BuildEsp.py --check` завершились кодом 0. `espscan.py` прочитал 55 записей. Сверка DDS с архивами подтвердила прозрачность и три разные палитры, сверка `NiSkin*` с предыдущими NIF подтвердила сохранность скиннинга. Полный `Dev.ps1 check` завершился кодом 0 с доступом к CommonLibSSE-NG после отказа `xmake` на `os.cd` в песочнице.
- `Dev.ps1 deploy` установил исправление в MO2 `SBORKA`. Совпало 11 хешей SHA-256, три установленных JSON прошли `Firebird.ValidateProfile.exe`. Игровой прогон `TEST-40` ожидается.

## 2026-12-08 — Этап 9.6. Сохранение коллизий и шлейфа птиц в MO2

- `Firebird.log` зафиксировал четыре отказа `Access is denied` при замене `FirebirdSpell.json`. При таком отказе меню сохраняет черновик, а полёт продолжает читать действующий профиль. Лог USVFS подтвердил, что временный файл создавался в `overwrite`, тогда как профиль лежал в `mods/Firebird`. [Перенаправление при перемещении в USVFS 0.5.6.1](https://github.com/ModOrganizer2/usvfs/blob/v0.5.6.1/src/usvfs_dll/hooks/kernel32.cpp#L637-L658)
- `ProfileFile::Replace` разрешает физический путь исходного профиля и создаёт временный файл рядом с оригиналом. После записи выполняется атомарная замена. Ошибка сохраняет оригинал и действующий профиль в памяти.
- В изолированной копии USVFS 0.5.6.1 прежнее сохранение без блокировки проходило. При контролируемой блокировке временного файла в `overwrite` оно возвращало `ERROR_SHARING_VIOLATION`. Новое сохранение прошло дважды и перечиталось по виртуальному пути. Прогон проверял копии файлов в рабочей папке.
- Полный `Dev.ps1 check` завершился кодом 0. В `SBORKA` обновлены DLL и PDB, оба файла сверены по SHA-256. Хеши четырёх установленных конфигов совпали до и после. Игровые проверки `TEST-21` и `TEST-37` ожидаются.

## 2026-12-08 — Этап 9.7. Ревью кодовой базы

- Проверены рантайм SKSE, SDK и Papyrus, домен, меню, генераторы, релиз и тесты на базе `28caa87`. [REVIEW.md](REVIEW.md) содержит 26 находок и критерии проверки предложенных исправлений.
- Стенд C++ подтвердил потерю `guardians`, `presets` и `extends` при записи профиля, ошибки JSON в локали `de-DE` и на UTF-16-суррогатах, заполнение пройденного участка следом и сброс направления орбиты. Деплой в отдельный тестовый каталог подтвердил замену изменённых пользовательских конфигов штатными.
- Фабрика приняла NIF с укороченным футером. Проверенные отсчёты анимации бабочек совпали с BSA. Прямая проверка архивной совы вернула 1 из-за импорта, проверка с явными путями вернула 0. Штатный `Dev.ps1 check` завершился кодом 0. Выводы, связанные с движком, ожидают игрового прогона.

## 2026-12-08 — Этап 9.8. Независимый аудит и устранение всех 26 находок REVIEW.md + USVFS fallback

- **Вердикт независимого аудита:** все 26 находок из [docs/REVIEW.md](REVIEW.md) (8 P1, 12 P2, 6 P3) подтвердились по исходному коду как реальные дефекты без ложных срабатываний. Дополнительно проверка боевого Firebird.log выявила реальную ошибку Access is denied при std::filesystem::rename поверх MO2 USVFS при сохранении FirebirdSpell.json — в src/ProfileFile.h добавлен безопасный in-place fallback записи после отказа переименования.
- **Ключевые исправления:**
  - **Сохранность данных и конфигов (P1-01, P1-02, P2-07, P2-12):** UpdateProfileJson переведён на AST-редактирование (Json.ixx / Config.ixx), сохраняющее schemaVersion, presets, guardians, extends, пользовательские ключи и соседние профили; добавлена поддержка UTF-16 суррогатных пар и локале-независимое форматирование чисел (FormatDouble и <charconv> в FirebirdBuilder.hpp); SettingsStore и SettingsMenu получили оптимистичный контроль ревизий (SaveProfileStatus::Conflict); Dev.ps1 deploy по умолчанию сохраняет существующие Firebird.ini и Firebird/*.json (перезапись только с -OverwriteConfigs и резервными копиями .bak).
  - **Жизненный цикл, потокобезопасность и атомарность SDK (P1-03, P1-04, P1-05, P1-06, P1-07, P1-08, P2-08):** создан доменный модуль src/domain/EventBus.ixx (DeferredEventBus с отложенной FIFO-доставкой в конце кадра и синхронной внешней отпиской без дедлока при самоотписке); GetActiveBirdCount/GetBirdLimit переведены на lock-free атомики (ctiveBirdCount_, cachedBirdLimit_), а PluginApi защищён std::shared_mutex; SpellEditor::ApplyPatchDocument и SpellEditorBuilder::Apply стали атомарными с откатом (TransactionGuard), а изменения эффектов SPEL пересчитывают hostileCount и vEffectSetting; введены SetSessionScope/ResetSessionEdits/ResetSessionRegistrations и SessionGeneration для очистки сессионных runtime-правок и отбрасывания устаревших AddTask-задач Papyrus на границах сессии; проверка supportedRuntime в Plugin.cpp теперь закрывает все точки входа, хуки и экспорт Firebird_GetApiV1.
  - **Поведение снарядов, навигации, роёв и шлейфов (P2-01–P2-06, P2-09, P3-01, P3-02):** lock-free InitialSuppressRule защищает снаряды с ignoreCollisionUntilImpact в стартовом окне livingTime < 0.25f; hideBaseMesh скрывает меш только при наличии видимого силуэта (HasVisibleGhostForBird + RestoreBaseMeshVisibility); CanReachDirectly блокирует пикирование и посадку сквозь стены в режиме без Havok; снято завышение 
avmeshMaxNodes в интерьерах и покадровый перепоиск недостижимых путей (hasAttemptedPath); активный страж сохраняет quotaGlobalId; детонация роя берёт кастера и силу согласованно через SelectPerchDetonationAttribution; при выключенном наземном следе вызывается ireTrail.SkipTo(currentPos); AvoidanceState::Reset(true) сохраняет orbitDirection; PoseHistory не теряет длительность окна при высоком FPS, а SmoothPhantom соблюдает profilePoolSlots.
  - **Инструментарий, ABI и архив (P2-10, P2-11, P3-03–P3-06):** BuildHawkNif.py строго валидирует футер и индексы корней NIF; Dev.ps1 package и SplitPackage.py требуют Scripts/FirebirdAPI.pex и атомарно публикуют все 3 проверенных 	estzip() архива; добавлен C11 ABI-тест 	ests/ApiC11Test.c и проверка PE-экспорта Firebird_GetApiV1 (CheckInvariants.py --check-dll); ValidateProfile.exe по умолчанию использует ParseProfileBundleJson + --ini и встроен в Dev.ps1 check; CheckInvariants.py численно сверяет дорожки Butterflies.json с BuildButterflyNif.extract_baked_tracks; починен rchive/owl/BuildOwlNif.py --check.
- **Факты проверок:**
  - powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check — код 0 (инварианты по 153 файлам, 5 наборов C/C++ unit-тестов включая ApiC11Test.c, Firebird.ValidateProfile.exe на Firebird.ini и Firebird/*.json, SpellFactoryTests.py, Release Firebird.dll с /W4 /WX, PE-экспорт Firebird_GetApiV1, compile_commands.json).
  - powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics и python tools\CheckInvariants.py --check-dll build\diagnostics\windows\x64\releasedbg\Firebird.dll — код 0.
  - powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package — код 0 (compiled 1 of 1: FirebirdAPI, все 3 ZIP проверены 	estzip(), PACKAGE_TEST_OK).
  - python -B archive/owl/BuildOwlNif.py --check (из корня и из rchive/owl) — код 0.
  - Изолированный тест Dev.ps1 deploy (DEPLOY_TEST_OK) и реальный деплой в MO2 SBORKA: все 4 существующих пользовательских конфига сохранены побайтово и прошли Firebird.ValidateProfile.exe, установленные Firebird.dll (53F3271E...166C) и Firebird.pdb (BB48BD35...35A) сверены по SHA-256. Игровая приёмка отслеживается в TEST-41.
