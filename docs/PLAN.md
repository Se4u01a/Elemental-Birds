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

## Этап 7 — Динамический полёт: взмахи крыльев, облёт препятствий, SKSE Menu и стихийные ястребы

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
- **Статус:** `DONE` (архивировано в `archive/owl/` на этапе `7.7`)
- **Зависимости:** `7.3`
- **Цель:** добавить ледяной аналог заклинания `Firebird` на базе меша совы из локального ассета `barn owls` (`owl1go.nif` + `owl.dds`/`owl_n.dds`) с конвертацией в нативный скиновый SSE `BSTriShape`, морозной полосой и профилем в JSON.

### 7.5a. Полировка морозных эффектов «Frost Owl» (чистый морозный наземный след без сосулек + шлейф мороза на сове)
- **Статус:** `DONE`
- **Зависимости:** `7.4`
- **Цель:** заменить наземный след из сосулек (`Magic\FrostBarrier01.nif`) на чистый морозный туман с искрами (`Magic\IceHazard01.nif`) и добавить ванильные `BSValueNode` (`AddOnNode15` + `AddOnNode18`) с безопасным отсечением в `SilhouettePool`.

### 7.5b. Плавные фантомы-эхо (в духе `Dreamsleeve`), 2-е варианты заклинаний и математический облёт (Vertical Vault + Dubins Overshoot)
- **Статус:** `DONE`
- **Зависимости:** `7.5a`
- **Цель:** реализовать второй режим 3D-шлейфа — непрерывные плавные фантомы-эхо с кольцевым буфером поз и покадровой интерполяцией (`lerp`/`slerp`, консервативные bounds, `previousWorld` без строба TAA, мягкое рождение и пост-ударное растворение), и усилить математику облёта препятствий двумя слоями: потолочным перелётом (**Vertical Vault**) и кинематическим **Dubins Overshoot & Re-Entry** по радиусу разворота $R_{\min} = v / \omega_{\max}$.

### 7.6. UI пресеты/частота шлейфа, умный приоритет целей (бой + курс) и Clairvoyance-навигация в данжах
- **Статус:** `DONE`
- **Зависимости:** `7.5b`
- **Цель:** добавить 1-кликовые пресеты и слайдер частоты шлейфа в SKSE Menu Framework, перевести выбор цели на чистую доменную функцию скоринга `ScoreTargetCandidate` (враги в бою + курс полёта) и усилить навигацию в данжах через `RE::Pathing` + `BSPathingLocation` + `kPreferred` + `FunnelSmoothCorridor`.

### 7.7. `FrostBird` и `LightningBird`, архивация совы, ровный полёт на заданной высоте, непрерывный наземный след и исправление UX частоты шлейфа
- **Статус:** `DONE`
- **Зависимости:** `7.6`
- **Цель:**
  1. Устранить причину «не меняющейся частоты Ghost Trails» (расхождение редактируемого профиля `0x800` и кастуемого дубликата `0x840`): консолидировать активный набор до 3 чистых стихийных заклинаний (`Firebird`, `FrostBird`, `LightningBird`, по умолчанию `SmoothPhantom`, с живым переключением в `Off` / `Stepped` / `SmoothPhantom` в SMF), добавить автовыбор последнего применённого игроком заклинания в SMF, мгновенный сброс активных фантомов при переключении режима и кнопку «Применить шлейф ко всем птицам»;
  2. Создать `FrostBird` (ледяной ястреб `FrostBirdHawk.nif` с ледяным свечением и ванильным морозным шлейфом `AddOnNode15/18`, ледяной взрыв `ExplosionFrost01.nif`, чистый морозный наземный след `IceHazard01.nif`) и `LightningBird` (грозовой ястреб `LightningBirdHawk.nif` с электрическим свечением и искрами `AddOnNode33/72`, грозовой взрыв `ExplosionShockMass01.nif`, `DualValueModifier` Health+Magicka / `resistAV=42`, грозовой наземный след `ShockWallFX01.nif` + `HazardWallOfShockSpell`), а ассеты совы `Frost Owl` перенести в `archive/owl/`;
  3. Убрать самопроизвольный набор высоты (`launchPitchOffsetDeg = 0.0`, `launchDelay = 0.12`, двустороннее удержание заданной высоты полёта над землёй `minGroundClearance = 100.0`), сохраняя свободный полёт вверх только если игрок сам бросил птицу в небо (`IsSkywardCast`, `z >= 0.37` / ~22°);
  4. Сделать наземный след непрерывным на протяжении всего полёта, пока старые пятна плавно исчезают: `maxDrops == 0` означает безлимит в `FireTrailTracker::Advance` и JSON/SMF, а `HAZD.DATA` получает `limit = 80` и `lifetime = 3.5` с.
- **Изменения:**
  - `archive/owl/`: перенесены `BuildOwlNif.py`, `FrostOwl.nif`, `FrostOwl.dds`, `FrostOwl_n.dds` (удалён пустой `content/textures/`);
  - `tools/BuildHawkNif.py` -> `content/meshes/Firebird/{FirebirdHawk.nif,FrostBirdHawk.nif,LightningBirdHawk.nif}` (3 детерминированных SSE-варианта ястреба);
  - `tools/BuildEsp.py` -> `content/FirebirdSpell.esp` (27 записей, ESL `0x0200`: `Firebird` `0x800..0x814`, `FrostBird` `0x860..0x863` + `0x830..0x834`, `LightningBird` `0x870..0x884`, все `HAZD` с `limit=80, lifetime=3.5`);
  - `src/domain/FlightMath.ixx`, `src/domain/Navigation.ixx`, `src/domain/Config.ixx`: `launchPitchOffsetDeg = 0.0`, `launchDelay = 0.12`, `IsSkywardCast`, двусторонний `ApplyGroundClearance(..., skyCast, hasLockedTarget)` с `minGroundClearance = 100.0`, безлимитный `maxDrops == 0` (`0..1024`);
  - `src/Settings.ixx`, `src/ObstacleAvoidance.ixx`, `src/SilhouettePool.ixx`, `src/BirdRuntime.ixx`, `src/SettingsMenu.ixx`: `RecordLastCast` + автовыбор в SMF, `DetachPhantomsForBird`, кнопка «Применить шлейф ко всем птицам», проброс `skyCast` и углублённый нижний луч (`max(700, clearance*5)`);
  - `config/Firebird/FirebirdSpell.json`, `tools/CheckInvariants.py`, `tools/Dev.ps1` (очистка устаревших `FrostOwl.*` при деплое) и unit-тесты (`FlightMathTests`, `NavigationTests`, `ConfigTests`).
- **Критерии приёмки:**
  - `BuildHawkNif.py --check` валидирует все 3 SSE NIF (`FirebirdHawk.nif`, `FrostBirdHawk.nif`, `LightningBirdHawk.nif`);
  - `BuildEsp.py --check`, `espscan.py` и `CheckInvariants.py` подтверждают `FirebirdSpell.esp` (27 записей: 3 стихийные птицы + 3 наземных следа, `HAZD limit=80, lifetime=3.5`);
  - Все 4 набора unit-тестов (`FlightMathTests`, `CoverageTests`, `NavigationTests`, `ConfigTests`) проверяют безлимитный `maxDrops=0`, удержание высоты vs бросок в небо (`skyCast`) и боевой 3-профильный `FirebirdSpell.json`;
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` проходят с кодом 0 под `/W4 /WX`, сова вынесена в `archive/owl/` и не попадает в деплой/релизный архив.

### 7.8. Плавная донаводка и фаербольный полёт с защитным скольжением над землёй (Ground Skim)
- **Статус:** `DONE`
- **Зависимости:** `7.7`
- **Цель:**
  1. Сделать донаводку птиц заметно более плавной и естественной (`turnRateDegPerSec = 125`, `launchDelay = 0.22`, `meleeEngageDistance = 260`, `meleeTurnMultiplier = 1.60`, `avoidanceTurnBoost = 1.45`, плавный smoothstep-вход в `Homing` и мягкое демпфирование на малых углах `< 20°`);
  2. Убрать «магнит земли» сверху: птица вылетает и летит как обычный проджектайл (фаербол), никогда не притягиваясь вниз к земле с высоты, но при сближении с землёй (включая фазу `Launch` и подъёмы склонов) не взрывается об землю, а плавно выравнивается и скользит над ней на уровне `minGroundClearance`.
- **Критерии приёмки:**
  - Unit-тесты подтверждают плавный вход в наведение, защиту от удара о землю в фазе `Launch` и полное отсутствие притягивания к земле сверху;
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` проходят с кодом 0 под `/W4 /WX`, билд задеплоен в MO2.

### 7.9. Притягивание к земле после подушки выравнивания, прогрессивное усиление доворота к цели и пресет «Классический / Только GhostTrails» в SKSE Menu
- **Статус:** `DONE`
- **Зависимости:** `7.8`
- **Цель:**
  1. После срабатывания подушки выравнивания (`ApplyGroundClearance`) защёлкивать режим бреющего следования рельефу (`groundSkimLatched = true`): до касания подушки птица летит как обычный фаербол без верхнего притягивания, а после выравнивания — плавно притягивается вниз при спуске рельефа (`desiredHugZ = -0.42 * pullFrac` вне мёртвой зоны `10 u`), удерживая `minGroundClearance` над землёй (уступая пикированию в видимую цель, `skyCast`/`VerticalVault` и набору высоты к высокой цели);
  2. Сделать усиление скорости доворота непрерывным и прогрессивным по мере приближения к цели (от `1.0x` на дистанции `>= 3 * meleeEngageDistance = 780 u` до `mult` на `meleeEngageDistance = 260 u` и до `mult * 3.8x` вплотную + геометрический анти-промах $\omega \ge 2.2 v \sin\theta / d$ и ускоренное аэродинамическое торможение `2.2x` на резком вираже вблизи), чтобы птица сохраняла плавную дугу издалека, но физически не могла промахнуться или уйти в орбиту вблизи;
  3. Вернуть в SKSE Menu Framework явный 1-кликовый возврат классического первого варианта GhostTrails (`Классический GhostTrails (18/с)` — `Stepped`, `0.055` с, `0.45` с, `16` слотов) и добавить опцию `hideBaseMesh` + пресет `Только GhostTrails (без меша)` (скрытие базового меша птицы при сохранении светящихся 3D-силуэтов) в 2 компактных рядах кнопок с переносом через «Применить шлейф ко всем птицам».
- **Критерии приёмки:**
  - Unit-тесты (`NavigationTests`, `FlightMathTests`, `ConfigTests`) подтверждают: фаербольный вылет без магнита -> защёлка `groundSkimLatched` после подушки -> плавное притягивание на спуске (без ложного срабатывания в мёртвой зоне и с уступкой высокой цели); строго монотонное усиление доворота при сближении и гарантированный перехват маневрирующей цели в 60 Гц симуляции; round-trip `hideBaseMesh` в JSON;
  - `.\tools\Dev.ps1 check` и `.\tools\Dev.ps1 build -Diagnostics` проходят с кодом 0 под `/W4 /WX`, билд задеплоен в MO2 и упакован в `dist/`.

### 7.10. Вылет при повторном касте LightningBird в профиле SBORKA
- **Статус:** `DONE`
- **Причина:** минидамп повторного вылета показывает `BSJobs__JobThread → UpdateImpl → QueueFireTrailDrops → std::vector::_Emplace_reallocate`. Хук на рабочем потоке одновременно с другими потоками меняет `pendingDrops_`, `pendingKills_` и `birds_`.
- **Изменение:** `FrameUpdate` копирует хендлы из `Projectile::Manager` под его блокировкой, снимает дубликаты и обновляет каждый живой снаряд один раз на главном потоке. Существующие настройки и фильтр кастера применяются в `BirdRuntime`. `GetGravity` и `CanReorient` читают атомарный снимок FormID и масштаба гравитации отслеживаемых снарядов. При сбросе сессии снимок очищается. Хук `UpdateImpl` удалён.
- **Критерии приёмки:** `.\tools\Dev.ps1 check` проходит, тест снимка покрывает публикацию и сброс, быстрые повторные касты `LightningBird` проходят в Skyrim SE 1.5.97 по `TEST-23`.

### 7.11. Общая анимация управляемых снарядов
- **Статус:** `DONE`. Визуальный прогон отслеживается в `TEST-24`.
- **Цель:** подключать новые анимированные `MissileProjectile` к существующему управлению полётом через JSON-профиль. Снаряд и модель задаются игровыми формами, а профиль по FormID задаёт полёт и необязательные анимации узлов NIF.
- **Контракт:** `nodeAnimations` задаёт имя дочернего узла, ось, частоту и необязательную амплитуду. Без амплитуды узел вращается, с амплитудой качается синусоидально. Настройки `nodeAnimations` применяются к новым экземплярам, а фаза берётся из времени полёта каждого экземпляра. Для анимации используются отдельные визуальные узлы с нейтральным локальным поворотом. Отсутствующий узел или корень пропускается, некорректный JSON отклоняется.
- **Границы:** общие правила полёта, коллизии и игровые формы сохраняются. `wingAnimation` продолжает управлять взмахами и креном через тот же код обновления 3D, который используют новые анимации. Обновление выполняется на главном потоке до захвата силуэтов.
- **Критерии приёмки:**
  - Given существующие профили трёх ястребов, when движок загружает их, then настройки крыльев разбираются как прежде, а список дополнительных анимаций пуст.
  - Given профиль с вращением и качанием, when он сохраняется в JSON и загружается повторно, then настройки сохраняются, а тесты фазы подтверждают полный оборот, амплитуду и независимость от частоты кадров при равном времени полёта.
  - Given профиль с именованными узлами и включённым 3D-шлейфом, when снаряд летит и заканчивает полёт, then модель и шлейф передают текущую позу, а отсутствие одного из узлов не мешает остальным. Игровая проверка ведётся отдельно.
  - Полный `.\tools\Dev.ps1 check` проходит под `/W4 /WX`.

### 7.12. Переиспользование расчётов взмахов
- **Статус:** `DONE`. Визуальный прогон отслеживается в `TEST-07`.
- **Цель:** вычислять производные настройки крыльев при загрузке или обновлении профиля, а коэффициенты сглаживания амплитуды и крена — один раз на кадр с активной анимацией крыльев.
- **Контракт:** JSON хранит углы в градусах. Рабочий профиль подготавливает значения для расчёта позы. Каждый аниматор использует общие коэффициенты кадра и ведёт собственную фазу, амплитуду и крен по текущему полёту. Смена профиля применяется к летящему снаряду на следующем обновлении позы.
- **Критерии приёмки:** Given прежние параметры и последовательность кадров со взлётом, набором высоты, поворотом и пикированием, when аниматор использует подготовленные параметры и коэффициенты, then углы и фаза совпадают с исходной реализацией. Проверка охватывает нулевое время кадра, ограничение длинного кадра и смену параметров. Полный `.\tools\Dev.ps1 check` проходит под `/W4 /WX`.
