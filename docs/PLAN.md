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

## Этап 7 — Динамический полёт: взмахи крыльев, облёт препятствий, SKSE Menu и Frost Owl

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

### 7.4. Ледяное заклинание «Frost Owl» (анимированная сова из Barn Owls, SSE NIF, ледяная полоса и 3D-шлейф)
- **Статус:** `DONE`
- **Зависимости:** `7.3`
- **Цель:** добавить ледяной аналог заклинания `Firebird` на базе меша совы из локального ассета `barn owls` (`owl1go.nif` + `owl.dds`/`owl_n.dds`): конвертировать LE-меш (`user2=83`) в нативный скиновый SSE `BSTriShape` (`user=12, user2=100`, симметричные плавные веса крыльев, иерархические суставы `OwlBody -> OwlWingLInner -> OwlWingLOuter` / `OwlWingRInner -> OwlWingROuter`, морозная палитра текстур и свечение), добавить набор ледяных записей `0x01000820..0x01000834` в `FirebirdSpell.esp` (без изменения существующих FormID `0x800..0x814`), подключить профиль в `config/Firebird/FirebirdSpell.json` (ледяной градиент 3D-шлейфа, ледяной наземный след `FrostBarrier01.nif` + `HazardWallofFrostSpell`, облёт препятствий, таймаут 3 с, высота ≥ 1 м, крылья `1.96` Гц) и обеспечить автоматическую доставку текстур в `Dev.ps1` и проверку в `CheckInvariants.py`.
- **Изменения:**
  - `tools/BuildOwlNif.py` (`--check`): детерминированный конвертер LE `owl1go.nif` + DXT5-текстур в автономные `content/meshes/Firebird/FrostOwl.nif` (SSE `user2=100`, скиновый `BSTriShape` с `NiSkinInstance`/`NiSkinData`/`NiSkinPartition` + жёсткие светящиеся глаза `BSTriShape`), `content/textures/Firebird/FrostOwl.dds` (1024×1024 DXT5 с ледяным перекрасом) и `content/textures/Firebird/FrostOwl_n.dds` (1024×1024 DXT5);
  - `tools/BuildEsp.py` и `content/FirebirdSpell.esp`: добавлены 9 ледяных записей (`FrostOwlProj` `0x820`, `FrostOwlExplosion` `0x821` `Magic\ExplosionFrost01.nif`, `FrostOwlEffect` `0x822` `DualValueModifier` Health+Stamina / `MagicDamageFrost` / `FrostResist=43`, `FrostOwlSpell` `0x823`, `FrostOwlTrailSpell` `0x830` .. `FrostOwlTrailHazard` `0x834` `Magic\FrostBarrier01.nif` + `HazardWallofFrostSpell` + `MAGFrostWallNodeLP`);
  - `config/Firebird/FirebirdSpell.json`: добавлен профиль `FirebirdSpell.esp|0x000820` с ледяным шлейфом, узлами `OwlBody`/`OwlWing*`, облётом препятствий и `FrostOwlTrailSpell`;
  - `tools/CheckInvariants.py`, `tools/Dev.ps1`, `tests/ConfigTests.cpp`: авто-инвариант для `FrostOwl.nif`/DDS и всех 18 записей ESP, деплой/упаковка `content/textures/`, мульти-профильный round-trip тест.
- **Критерии приёмки:**
  - `FrostOwl.nif` валиден как нативный SSE NIF (`user=12, user2=100`, ноль LE `NiTriShape`/`NiPathInterpolator`/`bhkCollisionObject`, скиновый `BSTriShape` с 5 иерархическими костями, автономные текстуры `textures\Firebird\FrostOwl*.dds`);
  - `FirebirdSpell.esp` сохраняет без изменений все FormID `Firebird*` (`0x800..0x814`), проходит `BuildEsp.py --check` и `espscan.py` по всем 18 записям;
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` проходят с кодом 0, а `deploy` и `package` включают меши и текстуры совы;
  - в SKSE Menu Framework отображаются оба профиля (`Firebird` и `Frost Owl`) без изменений C++-кода.

### 7.5a. Полировка морозных эффектов «Frost Owl» (чистый морозный наземный след без сосулек + шлейф мороза на сове)
- **Статус:** `DONE`
- **Зависимости:** `7.4`
- **Цель:** заменить наземный след из сосулек (`Magic\FrostBarrier01.nif`) на чистый морозный туман с искрами без торчащих ледяных шипов (`Magic\IceHazard01.nif` -> `AddOnNode26` `MPSFrostHazard.nif`) и добавить самой сове характерный для ванильных заклинаний холода морозный шлейф (`BSValueNode` `AddOnNode15` `MPSFrostMistTrail01.nif` + `AddOnNode18` `MPSFrostMAGIceSpray.nif`, `BSXFlags = 0x11`), безопасно отсекая клонированные `BSValueNode` в `SilhouettePool`.
- **Изменения:**
  - `tools/BuildEsp.py` и `content/FirebirdSpell.esp`: `FrostOwlTrailHazard` (`0x01000834`) переведён с `Magic\FrostBarrier01.nif` на `Magic\IceHazard01.nif` (чистый морозный туман + искры, нулевой `OBND` по образцу ванильного `HAZD 0x000130F5 IceHazard01`);
  - `tools/BuildOwlNif.py` и `content/meshes/Firebird/FrostOwl.nif`: `BSXFlags` обновлён на `0x00000011` (`kAnimated | kAddon`), к корню `FrostOwl` добавлены два ванильных `BSValueNode` (`AddOnNode15` и `AddOnNode18` с проверенными матрицами из `iceprojectile01.nif`), усилена валидация `--check`;
  - `src/SilhouettePool.ixx`: в `ProjectilePool::Grow` клонированные `RE::BSValueNode` скрываются и отсоединяются от клонированного графа `ghost.root`, чтобы 3D-силуэты шлейфа не дублировали `BSMasterParticleSystem`-эмиттеры.
- **Критерии приёмки:**
  - `FrostOwl.nif` содержит `BSXFlags = 0x11` и ровно 2 `BSValueNode` (`AddOnNode15`, `AddOnNode18`), проходит `BuildOwlNif.py --check`;
  - `FirebirdSpell.esp` содержит `MODL = Magic\IceHazard01.nif` в `0x01000834`, проходит `BuildEsp.py --check` и `espscan.py`;
  - `.\tools\Dev.ps1 check` проходит с кодом 0 (нуль предупреждений `/W4 /WX`, все авто-инварианты и 4 набора тестов).

### 7.5b. Плавные фантомы-эхо (в духе `Dreamsleeve`), 2-е варианты заклинаний и математический облёт (Vertical Vault + Dubins Overshoot)
- **Статус:** `DONE`
- **Зависимости:** `7.5a`
- **Цель:** реализовать второй режим 3D-шлейфа — непрерывные плавные фантомы-эхо с кольцевым буфером поз и покадровой интерполяцией (`lerp`/`slerp`, консервативные bounds, `previousWorld` без строба TAA, мягкое рождение и пост-ударное растворение), добавить 2-е игровые заклинания (`Firebird (Smooth)` и `Frost Owl (Smooth)`) и усилить математику облёта препятствий двумя слоями: потолочным перелётом (**Vertical Vault**) при свободном потолке и кинематическим **Dubins Overshoot & Re-Entry** по радиусу разворота $R_{\min} = v / \omega_{\max}$.
- **Изменения:**
  - `src/domain/Coverage.ixx`: `GhostTrailMode` (`Stepped` / `SmoothPhantom`), `PoseQuat` (`Mat3ToQuat` по Шепперду, `QuatToMat3`, shortest-arc `SlerpQuat`), `CoverBound`, `PoseSample`, `InterpolatePose`, кольцевой буфер `PoseHistory`, `EchoBirthRamp`, `SampleSmoothPhantomLook`;
  - `src/domain/Navigation.ixx`: `AvoidanceManeuver`, `VerticalVaultProbe`, `ComputeTurnRadius`, `IsInsideTurningCircle`, `EvaluateVerticalVault`, `EvaluateDubinsOvershoot`, интеграция в `EvaluateContextSteering` + turn-radius padding углов;
  - `src/domain/Config.ixx`: поля `ghostTrail.{mode,phantomCount,phantomBaseDelay,phantomDelayStep,phantomFadeOut}` и `avoidance.{verticalVaultEnabled,vaultMinCeiling,dubinsOvershootEnabled,dubinsTurnMargin}` с парсингом, валидацией и сериализацией;
  - `src/SilhouettePool.ixx`: `PhantomOwner`, `GhostSlot::ApplyInterpolatedPose`, `PhantomTrailRecord`, `UpdateSmoothPhantom` и пост-ударное долетание/затухание в `Tick`;
  - `src/ObstacleAvoidance.ixx` и `src/BirdRuntime.ixx`: 3 лёгких луча Vertical Vault под единым `BSReadLockGuard`, передача `turnRateDegPerSec`, ветвление `SmoothPhantom` (каждый кадр без `GhostCadence`) vs `Stepped`;
  - `src/SettingsMenu.ixx`: секция `Vertical Vault & Dubins Overshoot` и переключатель `Stepped` / `SmoothPhantom` с ползунками фантомов в SKSE Menu Framework;
  - `tools/BuildEsp.py` + `content/FirebirdSpell.esp` (24 записи, ESL `0x0200`): добавлены `FirebirdSmoothProj`/`Effect`/`Spell` (`0x01000840..0x01000843`, «Firebird (Smooth)») и `FrostOwlSmoothProj`/`Effect`/`Spell` (`0x01000850..0x01000853`, «Frost Owl (Smooth)») без изменения `0x800..0x834`;
  - `config/Firebird/FirebirdSpell.json` + unit-тесты (`CoverageTests`, `NavigationTests`, `ConfigTests`).
- **Критерии приёмки:**
  - Все 4 набора нативных unit-тестов (`FlightMathTests`, `CoverageTests`, `NavigationTests`, `ConfigTests`, включая проверку боевого `FirebirdSpell.json` на 4 профиля) проходят с кодом 0;
  - `FirebirdSpell.esp` (24 записи, ESL `0x0200`) проходит `BuildEsp.py --check`, `espscan.py` и `CheckInvariants.py`;
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` проходят с кодом 0 под `/W4 /WX`.

### 7.6. UI пресеты/частота шлейфа, умный приоритет целей (бой + курс) и Clairvoyance-навигация в данжах
- **Статус:** `DONE`
- **Зависимости:** `7.5b`
- **Цель:**
  1. Добавить в SKSE Menu Framework удобное управление 3D-шлейфом для быстрого сравнения: быстрые пресеты (`Без шлейфа (0)`, `Smooth (3)`, `Редкий (4/с)`, `Частый (18/с)`), слайдер частоты `Силуэтов в секунду (0.5..40 /с)` в режиме `Stepped` и расширенный диапазон `interval` до `2.0` с;
  2. Перевести выбор цели на чистую доменную функцию скоринга `ScoreTargetCandidate`: приоритет активным врагам в бою (`IsInCombat()`) над мирными/неагрессивными целями (условной лисичкой поблизости) + приоритет целям по прямой траектории полёта (угловой штраф `forwardDot`) над чуть более близкими целями сбоку/сзади;
  3. Усилить навигацию в данжах приёмами ванильного «Ясновидения» (`Clairvoyance` / `BSPathing`): нативный движковый резолвер треугольников `RE::Pathing` + `BSPathingLocation` (с fallback на `FindNearestNavNode`), учёт `TriangleFlag::kPreferred` в A*, алгоритм «Воронки» (`FunnelSmoothCorridor`) по реальным портальным рёбрам с отступом от косяков/стен и расширенный бюджет узлов A* в интерьерах.
- **Изменения:**
  - `src/domain/FlightMath.ixx`: `TargetCandidateInfo`, `TargetScore` (`tier` 0/1/2 + `effectiveDistance`), `ScoreTargetCandidate` (приоритет боя, угловой штраф `forwardDot` со смягчением в мили `< 220 u`, бонус за агрессию на кастера);
  - `src/Targeting.ixx` и `src/BirdRuntime.ixx`: передача `forwardDir` в `FindTarget`, полный проход по `radiusSq`, скоринг кандидатов по `IsInCombat()`, `IsHostileRelation()`, `currentCombatTarget`/`IsAngryWithPlayer()` и `forwardDot`;
  - `src/domain/Navigation.ixx`: `NavPortal`, поля `portalLeft`/`portalRight`/`hasPortals`/`preferred` в `NavTriangleInfo`, алгоритм «Воронки» `FunnelSmoothCorridor` с автовыравниванием обхода порталов и inward-отступом `wallMargin`, весовой коэффициент `kPreferredStepFactor = 0.78` в `FindNavPath`;
  - `src/ObstacleAvoidance.ixx`: `ResolveNavNodeClairvoyance` через `RE::Pathing::GetSingleton()` + `GetPathingCell` + `BSPathingLocation::ResolveToClosestNavmeshAndTriangle` + `GetNavMeshAndTriangle` (SE/AE с fallback на `FindNearestNavNode`), передача `kPreferred` и 3D-порталов в `FindNavPath`, буст лимита узлов A* до `>= 3072` в интерьерах (`IsInteriorCell()`);
  - `src/SettingsMenu.ixx`: 4 быстрых пресета 3D-шлейфа в 1 клик, слайдер `Силуэтов в секунду (0.5..40 /с)` (синхронизирован с `interval = 1 / rate`) и расширенный диапазон `interval` (`0.015..2.00 s`);
  - `tests/FlightMathTests.cpp` и `tests/NavigationTests.cpp`: 3 новых BDD-теста (`TestTargetPriorityCombatAndForwardCone`, `TestClairvoyanceFunnelPullsStraightThroughWideCorridorAndRoundsCorners`, `TestNavMeshPreferredCorridorTakesCenterPath`).
- **Критерии приёмки:**
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` проходят с кодом 0 под `/W4 /WX`, все 4 набора unit-тестов и авто-инварианты зелёные;
  - Деплой в MO2 и релизный архив обновлены (`deploy` + `package`).
