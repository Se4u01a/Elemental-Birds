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
