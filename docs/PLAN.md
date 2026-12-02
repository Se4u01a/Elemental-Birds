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
- **Цель:** добавить опциональный ручной режим полёта (`FreeCameraState` с креном по образцу `STB_ProjectileControl`) и горячую перезагрузка JSON по хоткею/событию (кнопка перезагрузки уже доступна в SKSE Menu Framework).

---

## Этап 7 — Динамический полёт: взмахи крыльев, облёт препятствий и SKSE Menu

### 7.1. Анимация взмахов крыльев (`FirebirdHawk.nif` + процедурный аниматор в C++)
- **Статус:** `DONE`
- **Зависимости:** `5.1`
- **Цель:** обеспечить реалистичные динамические взмахи крыльев и крен корпуса в вираже на чистом SSE-меше ванильного ястреба (`meshes/Firebird/FirebirdHawk.nif`) с настраиваемыми в JSON узлами крыльев (`wingAnimation`) и автоматическим захватом фазы взмаха 3D-шлейфом силуэтов.

### 7.2. Двухслойный облёт препятствий (3D Havok Context Steering + A* по `BSNavmesh`)
- **Статус:** `DONE`
- **Зависимости:** `7.1`
- **Цель:** научить птицу облетать стены, колонны, деревья и потолок, пролетать через дверные проёмы и находить маршрут в соседние комнаты по `BSNavmesh`, когда цель скрыта за глухой стеной.

### 7.3. Полировка навигации, мили-логика, удержание высоты ≥ 1 м, таймаут без цели, замедление крыльев и SKSE Menu Framework
- **Статус:** `DONE`
- **Зависимости:** `7.2`
- **Цель:** устранить сбои поиска пути и ближнего боя, автоматически убирать снаряд через 3 с без цели, удерживать высоту не ниже 1 м над землёй до финального пикирования, замедлить взмахи крыльев на 30% (`1.96` Гц) и добавить живые настройки мода в SKSE Menu Framework с сохранением в JSON/INI.
- **Изменения:**
  - `src/domain/FlightMath.ixx`: таймаут без цели (`noTargetTimeout = 3.0f`, `FinishReason::NoTargetTimeout`), адаптивный ближний бой (`meleeEngageDistance`, `meleeTurnMultiplier`, `meleeMinSpeed`, `EngageHomingEarly()`), замедление крыльев по умолчанию (`frequencyHz = 1.96f`);
  - `src/domain/Navigation.ixx`: 15-лучевой веер с широкими углами `±108°`, приоритетное удержание высоты `minGroundClearance = 70.0f` (~1 м) до `diveDistance = 260.0f` (`ApplyGroundClearance`), отдельный флаг видимости активного вейпоинта (`hasLosToGoal`) и частичный best-progress fallback в `FindNavPath`;
  - `src/ObstacleAvoidance.ixx`: сквозной raycast мимо игнорируемых коллайдеров/акторов (до 3 сегментов), нижний луч измерения высоты над землёй (включая фазу поиска без цели `UpdateGroundClearanceOnly`), использование позиции ног цели для поиска NavMesh-треугольника, LOS-срезание вейпоинтов (string-pulling) и увеличение лимита `navmeshMaxNodes` до `1536`;
  - `src/BirdRuntime.ixx` & `src/Plugin.cpp`: безопасное удаление исчезнувшего по таймауту снаряда через `pendingKills_` + `FlushExpiredKills()` (`RE::Projectile::Kill()`) на главном потоке, мгновенный мили-выход из `Launch` (включая пропуск дуги взлёта при спавне рядом с врагом) и отказ от кэширования сырых `ResolvedProfile*`;
  - `src/domain/Config.ixx`, `src/Settings.ixx`, `config/Firebird/FirebirdSpell.json`: новые поля + чистые сериализаторы `SerializeProfilesJson` / `SerializeGlobalIni` + потокобезопасные снимки, живое применение и сохранение/перезагрузка на главном потоке;
  - `src/SettingsMenu.ixx`: интеграция с `SKSEMenuFramework.dll` (ленивое `GetModuleHandleW` на `kDataLoaded`, устойчивое к алфавитному порядку загрузки, авто-выбор RU/EN по глифам шрифта, 4 страницы настроек, маршалинг изменений через `SKSE::GetTaskInterface()->AddTask`);
  - `tests/FlightMathTests.cpp`, `tests/NavigationTests.cpp`, `tests/ConfigTests.cpp`: автотесты на все новые требования и round-trip сериализацию.
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` проходят без предупреждений под `/W4 /WX`;
  - автотесты подтверждают таймаут 3 с без цели, плотный разворот в мили без орбитирования, удержание высоты ≥ 1 м до дистанции взрыва, частичный fallback A*, `1.96` Гц и round-trip сериализацию JSON/INI;
  - SKSE Menu Framework регистрирует раздел `Firebird` даже при загрузке `Firebird.dll` раньше `SKSEMenuFramework.dll`, а без SMF плагин работает штатно.
