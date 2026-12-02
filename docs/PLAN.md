# План разработки — Firebird

Единый источник правды по этапам, задачам, критериям приёмки и статусам (`TODO`, `IN_PROGRESS`, `BLOCKED`, `DONE`).
Полная спецификация: [`docs/SPEC.md`](SPEC.md).

---

## Этап 1 — Инициализация проекта и инженерный каркас

### 1.1. Базовая структура, сборка, чистый домен, автотесты и инварианты
- **Статус:** `DONE`
- **Цель:** инициализировать Git-репозиторий, воспроизводимую сборку `xmake` + `CommonLibSSE-NG` (SE/AE/VR), чистый доменный слой (`src/domain/`), нативные C++23 unit-тесты, единый CLI `.\tools\Dev.ps1 check`, быстрые авто-инварианты и `.githooks/pre-commit`.
- **Изменения:**
  - инициализировать Git, `.gitignore`, `.gitattributes` (включая `*.ixx`), `.githooks/pre-commit`;
  - настроить `xmake.lua` (C++23 модули `.ixx`, `CommonLibSSE-NG`, SE/AE/VR, флаг `diagnostics`, строгие предупреждения `/W4 /WX`, 3 тестовых таргета);
  - реализовать чистые доменные модули без зависимостей от движка:
    - `src/domain/FlightMath.ixx` (математика полёта, конечный автомат `Launch -> Homing -> Finished`, разворот с ограничением `turnRateDegPerSec`, углы модели, аккумулятор шагов огненной полосы);
    - `src/domain/Coverage.ixx` (политики фильтрации поверхностей `Actor`/`Projectile`, `ObjectFadeOpacity`, цветовой градиент «остывания»);
    - `src/domain/Config.ixx` (RFC-8259 JSON-парсер на `std::expected`, валидация профилей снарядов, парсер `Firebird.ini`);
  - реализовать unit-тесты (`tests/FlightMathTests.cpp`, `tests/CoverageTests.cpp`, `tests/ConfigTests.cpp`);
  - создать минимальный компилируемый каркас плагина (`src/PCH.h`, `src/Logger.ixx`, `src/Plugin.cpp`) и стартовые конфиги (`config/Firebird.ini`, `config/Firebird/FirebirdSpell.json`);
  - создать `tools/CheckInvariants.py` и `tools/Dev.ps1` (`check`, `test`, `build`, `invariants`, `compile-commands`, `deploy`, `package`);
  - заполнить `AGENTS.md` §0, `README.md`, `docs/ARCHITECTURE.md`, `docs/TESTING.md`, `docs/STATUS.md`, `docs/JOURNAL.md`.
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` проходит с кодом 0 (инварианты + сборка `Firebird.dll` + все 3 набора unit-тестов без ошибок и предупреждений в коде проекта);
  - авто-инвариант подтверждает нулевые зависимости `src/domain/` от `RE::*`/`SKSE::*`/`REL::*`/`PCH.h`/`Windows.h`;
  - `AGENTS.md`, `README.md` и `docs/` синхронизированы с кодом.

---

## Этап 2 — Каркас плагина и управляемый полёт (MVP-1)

### 2.1. Загрузка конфигов, Vtable-хуки `MissileProjectile`, поиск цели и полёт (`Launch -> Homing`)
- **Статус:** `DONE`
- **Зависимости:** `1.1`
- **Цель:** подключить загрузку INI/JSON с разрешением `Plugin.esp|0xFormID` на `kDataLoaded`, установить 3 NG vtable-хука `MissileProjectile` (`UpdateImpl`, `GetGravity`, `CanReorient`), реализовать поиск цели (`NearestHostile` / `Nearest`) и управляемый полёт птицы.
- **Изменения:**
  - `src/Settings.ixx`: чтение `Data/SKSE/Plugins/Firebird.ini` и `Data/SKSE/Plugins/Firebird/*.json`, разрешение `BGSProjectile`/`SpellItem` через `RE::TESDataHandler`;
  - `src/Targeting.ixx`: поиск ближайшего живого враждебного актора в `searchRadius` с учётом `casterFilter`, защитой союзников и точкой прицеливания в торс (`NPC Spine2` / `height * 0.6`);
  - `src/BirdRuntime.ixx`: реестр активных птиц по `RE::ObjectRefHandle` (с лимитом `MaxActiveBirds`), управление фазами полёта, коррекция `linearVelocity`, `velocity` и `data.angle.x/z`, детекция `kProcessedImpacts` / `kDestroyed` / остановки / таймаута;
  - `src/ProjectileHooks.ixx`: NG vtable-хуки на `RE::VTABLE_MissileProjectile[0]` с корректными слотами SE/AE и VR;
  - `src/Plugin.cpp`: хуки `FrameUpdate`/`Shutdown` (под гейтом аудированных версий SE 1.5.97 / AE 1.6.1170 / VR 1.4.15) и полная save-safe очистка на `kPreLoadGame`, `kNewGame`, `kPostLoadGame`, `Revert`, `MainMenu`, `Shutdown`.
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` зелёный;
  - в коде нет хранения сырых `RE::Projectile*`/`RE::Actor*` между кадрами;
  - все жизненные события SKSE синхронно очищают состояние.

---

## Этап 3 — Огненная полоса (MVP-2)

### 3.1. Очередь отложенного спавна огненной полосы (`FireTrail`)
- **Статус:** `DONE`
- **Зависимости:** `2.1`
- **Цель:** выпускать капли огненной полосы вниз с шагом `stepDistance` (до `maxDrops`) строго на главном потоке из `FrameUpdate` без рекурсии внутри `MissileProjectile::UpdateImpl`.
- **Изменения:**
  - добавить чистый расчёт смещения капли позади птицы (`ComputeFireTrailOrigin`) в `src/domain/FlightMath.ixx` и расширить `tests/FlightMathTests.cpp`;
  - расширить `src/BirdRuntime.ixx`: постановка `PendingFireDrop` в ограниченную очередь по срабатыванию `FireTrailTracker` и сброс очереди в `FrameUpdate` через `RE::Projectile::LaunchSpell` (с валидацией `GetAVEffect()->data.projectileBase`, `GetParentCell()` и защитой от реентрантности/самозахвата капель);
  - вызвать `FlushFireTrail()` из `FrameUpdate` в `src/Plugin.cpp`.
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` зелёный;
  - `LaunchSpell` вызывается исключительно из `FrameUpdate`, никогда из `UpdateImpl`;
  - спавн капель ограничен `maxDrops` на птицу и защищён от невалидных ссылок/заклинаний.

---

## Этап 4 — 3D-шлейф силуэтов крыльев (MVP-3)

### 4.1. `Materials.ixx` и `SilhouettePool.ixx` с пулом по `BGSProjectile` и градиентом «остывания»
- **Статус:** `DONE`
- **Зависимости:** `3.1`
- **Цель:** перенести и адаптировать технологию клонирования и материалов `GhostTrails` под снаряды (`TESObjectREFR` / `Projectile`), пулить клоны по `FormID` базового `BGSProjectile` без удержания ссылок на живые снаряды и интерполировать цвет/интенсивность «остывания».
- **Изменения:**
  - `src/domain/Coverage.ixx`: добавить чистые правила ритма спавна (`GhostCadence`), кадрового бюджета клонирования (`CloneBudget`) и вытеснения простаивающих пулов (`IsPoolIdleExpired`);
  - `src/Materials.ixx`: клонирование `BSFadeNode` и создание уникального `BSLightingShaderProperty` с поддержкой `BSLightingShaderProperty` и `BSEffectShaderProperty` по политике `SurfacePolicy::Projectile`;
  - `src/SilhouettePool.ixx`: хуки `NiObjectNET` под гейтом рантайма, нормализация `BSFlattenedBoneTree`, перепривязка `NiSkinInstance`, `ReconcileLocals`, пул клонов по `BGSProjectile::formID` с копированием поз по DFS-индексам (поддержка множества одновременно летящих птиц одного типа без выделений памяти), бюджетирование `ClonesPerFrame` / `CloneBudgetMs`, очистка простаивающих пулов `IdlePoolSeconds` и градиент `startColor -> endColor` / `startIntensity -> endIntensity`;
  - интеграция в `BirdRuntime.ixx` / `Plugin.cpp` (`FrameUpdate` + `ResetSession`) и расширение `tests/CoverageTests.cpp`.
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` зелёные под `/W4 /WX`;
  - пул не удерживает указателей на `RE::Projectile` или живые `NiNode` после кадра спавна;
  - все ресурсы освобождаются на `kPreLoadGame`, `kNewGame`, `kPostLoadGame`, `Revert`, `MainMenu`, `Shutdown` и по `IdlePoolSeconds`.

---

## Этап 5 — Контент-пак (`FirebirdSpell.esp`) и полировка

### 5.1. Детерминированный генератор `FirebirdSpell.esp`, проверка `espscan.py` и авто-инвариант FormID
- **Статус:** `DONE`
- **Зависимости:** `4.1`
- **Цель:** сгенерировать детерминированный ESL-flagged `FirebirdSpell.esp` (`FirebirdProj`, `FirebirdExplosion`, `FirebirdEffect`, `FirebirdSpell`, `FirebirdTrailSpell` + `FirebirdTrailEffect`/`FirebirdTrailProj`/`FirebirdTrailExpl`/`FirebirdTrailHazard`), синхронизировать его FormID с `config/Firebird/FirebirdSpell.json` и закрепить это авто-инвариантом + прогоном `espscan.py`.
- **Изменения:**
  - `tools/BuildEsp.py` (`--check` и генерация `content/FirebirdSpell.esp`);
  - проверка `BuildEsp.py --check`, `espscan.py` и синхронизации FormID между `BuildEsp.py` и `config/Firebird/FirebirdSpell.json` в `tools/CheckInvariants.py`;
  - финализация `docs/TESTING.md`, `docs/ARCHITECTURE.md`, `README.md` и проверка `.\tools\Dev.ps1 package`.
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` зелёный, включая `BuildEsp.py --check`, `espscan.py` и синхронизацию FormID;
  - пакет собирается через `.\tools\Dev.ps1 package` и содержит DLL, INI, JSON, `FirebirdSpell.esp` и `README.md`.

---

## Этап 6 — Опциональный V2 (после MVP)

### 6.1. Ручной режим полёта от третьего лица и горячая перезагрузка JSON
- **Статус:** `TODO`
- **Зависимости:** `5.1`
- **Цель:** добавить опциональный ручной режим полёта (`FreeCameraState` с креном по образцу `STB_ProjectileControl`) и горячую перезагрузка JSON в диагностической сборке.

---

## Этап 7 — Динамический полёт: взмахи крыльев и облёт препятствий

### 7.1. Анимация взмахов крыльев (`FirebirdHawk.nif` + процедурный аниматор в C++)
- **Статус:** `DONE`
- **Зависимости:** `5.1`
- **Цель:** обеспечить реалистичные динамические взмахи крыльев и крен корпуса в вираже на чистом SSE-меше ванильного ястреба (`meshes/Firebird/FirebirdHawk.nif`) с настраиваемыми в JSON узлами крыльев (`wingAnimation`) и автоматическим захватом фазы взмаха 3D-шлейфом силуэтов.
- **Изменения:**
  - `tools/BuildHawkNif.py`: детерминированный экстрактор/сборщик `content/meshes/Firebird/FirebirdHawk.nif` из ванильного `Skyrim - Meshes0.bsa` (`BirdOPreyBody01` + `bopWingR05`/`bopWingR06`/`bopWingL05`/`bopWingL06`, без кругового сплайна, `EditorMarker` и `NiTransformController`, масштаб `0.55`, SSE `user2=100`);
  - `tools/BuildEsp.py`: перевести `FirebirdProj` на `Firebird\FirebirdHawk.nif` (попадает в `meshes\Firebird\FirebirdHawk.nif`);
  - `src/domain/FlightMath.ixx`: чистая кинематика `WingFlapController` (фаза, динамическая частота на взлёте/наборе высоты/вираже, планирование при пикировании, углы плеча и кончика крыла с фазовым лагом, плавный крен корпуса `bodyBankRad`);
  - `src/domain/Config.ixx` и `config/Firebird/FirebirdSpell.json`: секция `wingAnimation` (`enabled`, `axis`, `frequencyHz`, `climbFrequencyBoost`, `innerAmplitudeDeg`, `outerAmplitudeDeg`, `outerBiasDeg`, `outerPhaseLagDeg`, `glideDivePitchDeg`, `bankMaxDeg`, `leftInnerNode`, `leftOuterNode`, `rightInnerNode`, `rightOuterNode`, `bodyNode`);
  - `src/BirdRuntime.ixx` и `src/Plugin.cpp`: применение процедурных углов крыльев и крена к 3D-графу снаряда (`Update`) в `FrameUpdate` строго до `EmitGhostTrails`;
  - `tools/Dev.ps1` и `tools/CheckInvariants.py`: копирование `content/meshes/` при `deploy`/`package` и инвариант целостности `FirebirdHawk.nif` (заголовок SSE `user2=100`, наличие всех 5 узлов);
  - `tests/FlightMathTests.cpp`, `tests/ConfigTests.cpp`: unit-тесты кинематики взмаха, планирования, крена и парсинга `wingAnimation`.
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` зелёный, все unit-тесты и авто-инварианты проходят;
  - `content/meshes/Firebird/FirebirdHawk.nif` валидный SSE NIF (`user2=100`, `BSTriShape`, без `NiPathInterpolator`/`EditorMarker`), развёрнут в MO2 вместе с обновлённым `FirebirdSpell.esp` и `Firebird.dll`;
  - крылья машут на каждом кадре, а 3D-силуэты за птицей фиксируют последовательные фазы взмаха.

### 7.2. Двухслойный облёт препятствий (3D Havok Context Steering + A* по `BSNavmesh`)
- **Статус:** `DONE`
- **Зависимости:** `7.1`
- **Цель:** научить птицу облетать стены, колонны, деревья и потолок, пролетать через дверные проёмы и находить маршрут в соседние комнаты по `BSNavmesh`, когда цель скрыта за глухой стеной.
- **Изменения:**
  - `src/domain/Navigation.ixx`: чистый доменный слой навигации без зависимостей от движка — 3D Context Steering (13-лучевой веер + оценка проёмов + отталкивание от нормали + гистерезис стороны облёта) и ограниченный A* по графу треугольников/порталов NavMesh с упрощением точек (`SimplifyWaypoints`) и продвижением по маршруту (`AdvanceWaypoint`);
  - `src/domain/Config.ixx` и `config/Firebird/FirebirdSpell.json`: секция `avoidance` (`enabled`, `probeDistance`, `clearanceRadius`, `probeInterval`, `avoidanceTurnBoost`, `navmeshEnabled`, `navmeshFlightHeight`, `navmeshRepathInterval`, `navmeshMaxNodes`) и повышение `turnRateDegPerSec` до `240.0`;
  - `src/ObstacleAvoidance.ixx`: тонкая прослойка движка — безопасные raycast-запросы через `RE::bhkWorld::PickObject` (под единым `BSReadLockGuard` в `FrameUpdate`, с фильтрацией твёрдых слоёв и игнорированием птицы/кастера/цели/акторов) и чтение графа `RE::BSNavmesh` (с пропуском `kDeleted` и `closedDoors`, поддержкой меж-ячеечных порталов и подъёмом путевых точек с проверкой потолка);
  - `src/BirdRuntime.ixx` и `src/Plugin.cpp`: вызов `UpdateNavigation(delta)` в `FrameUpdate` (вне шага Havok) и применение `steeringDir` + `avoidanceTurnBoost` в `OnProjectileUpdate` без помех прямому финальному пикированию при наличии LOS;
  - `tests/NavigationTests.cpp`, `tests/ConfigTests.cpp`, `xmake.lua`, `tools/Dev.ps1`: unit-тесты облёта стены, пролёта в проём, анти-осцилляции, перелёта низкой стены, A* через L-образный коридор и меж-мешевые порталы, лимита узлов и `AdvanceWaypoint`.
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` зелёные под `/W4 /WX`, включая `Firebird.NavigationTests` и проверку чистоты `src/domain/`;
  - при прямой видимости цели поведение идентично прямому наведению (без лишних виляний);
  - при стене/колонне птица уходит в свободный проём или облетает препятствие, а при цели за глухой стеной в помещении с NavMesh — строит маршрут через проход/дверь.
