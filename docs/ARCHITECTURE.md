# Архитектура системы — Firebird

Актуальное описание фактического устройства проекта, границ модулей, потоков данных, инвариантов и ограничений.

## 1. Назначение и границы
- **Предметная область:** data-driven донаводящиеся анимированные снаряды-существа (`MissileProjectile`) в Skyrim SE/AE/VR с фазой вылета (`Launch`), плавным преследованием (`Homing`), процедурными взмахами крыльев и креном (`WingFlapController`), двухслойным облётом препятствий (3D Havok Context Steering + A* по `BSNavmesh`), периодической огненной полосой (`FireTrail`) и пулом 3D-силуэтов с градиентом «остывания» (`GhostTrail`).
- **Вне границ текущего релиза:** ручной режим полёта от третьего лица (`FreeCameraState`), горячая перезагрузка JSON в рантайме (вынесены в этап 6 / V2), запись runtime-данных в сейвы Skyrim.

## 2. Структура модулей и слоёв
Зависимости строго направлены **к чистому домену** (`src/domain/` не знает про движок и ОС):

### Чистый домен (`src/domain/`, C++23 модули `.ixx`)
- `Firebird.FlightMath` (`src/domain/FlightMath.ixx`) — 3D-математика (`Vec3`, `EulerAngles`), преобразование углов по конвенции Skyrim (`pitch = -asin(dir.z)`, `yaw = atan2(dir.x, dir.y)`), вращение Родрига с ограничением `turnRateDegPerSec`, конечный автомат `FlightController` (`Launch -> Homing -> Finished`), процедурный контроллер взмахов крыльев и крена корпуса `WingFlapController`, аккумулятор дистанции `FireTrailTracker` и расчёт безопасной точки сброса `ComputeFireTrailOrigin` (смещение назад по горизонтали без занижения Z).
- `Firebird.Navigation` (`src/domain/Navigation.ixx`) — 13-лучевой 3D Context Steering (`BuildProbeDirections`, `EvaluateContextSteering` с бонусом проёмов, отталкиванием от нормали и гистерезисом стороны облёта) и ограниченный A* по графу треугольников/порталов NavMesh (`FindNavPath`, `SimplifyWaypoints`, `AdvanceWaypoint`).
- `Firebird.Coverage` (`src/domain/Coverage.ixx`) — политики фильтрации поверхностей (`SurfacePolicy::Actor` / `SurfacePolicy::Projectile`), контракт нативного fade (`silhouetteCutoutReference = 0`, `ObjectFadeOpacity`), интерполяция цветового градиента «остывания» (`SampleCoolingGradient`), ритм спавна силуэтов (`GhostCadence`), кадровый бюджет холодного клонирования (`CloneBudget`) и правило очистки простаивающих пулов (`IsPoolIdleExpired`).
- `Firebird.Config` (`src/domain/Config.ixx`) — нуль-зависимый RFC-8259 JSON-парсер на `std::expected`, валидатор `FormSpec` (`Plugin.esp|0xFormID`) и профилей снарядов (`flight`, `fireTrail`, `ghostTrail`, `wingAnimation`, `avoidance`), парсер `Firebird.ini`.

### Слой интеграции SKSE (`src/`)
- `src/PCH.h` — прекомпилированный заголовок CommonLibSSE-NG и STL (без `<expected>` из-за ограничения MSVC 14.44 C++23 modules).
- `Firebird.Logger` (`src/Logger.ixx`) — настройка `spdlog` (`Firebird.log`, уровни `info` / `debug` под `FIREBIRD_DIAGNOSTICS`).
- `Firebird.Settings` (`src/Settings.ixx`) — чтение `Data/SKSE/Plugins/Firebird.ini` и `Data/SKSE/Plugins/Firebird/*.json`, разрешение `BGSProjectile`/`SpellItem` на `kDataLoaded`, валидация `fireTrail` спелла (`GetAVEffect()->data.projectileBase`).
- `Firebird.Targeting` (`src/Targeting.ixx`) — поиск ближайшего валидного актора в `searchRadius` через `RE::TES::ForEachReferenceInRange`, фильтрация кастера (`Both`/`Player`/`NPC`), защита союзников, вычисление точки прицеливания (`NPC Spine2` с fallback на `height * 0.6`).
- `Firebird.ObstacleAvoidance` (`src/ObstacleAvoidance.ixx`) — безопасная прослойка облёта препятствий: raycast-запросы `RE::bhkWorld::PickObject` под `RE::BSReadLockGuard` (фильтр твёрдых слоёв, игнорирование птицы/кастера/цели/акторов) и чтение `RE::BSNavmesh` текущей ячейки + меж-ячеечных порталов (с пропуском `kDeleted`/`closedDoors` и проверкой потолка при подъёме путевых точек).
- `Firebird.Materials` (`src/Materials.ixx`) — клонирование отсоединённого `BSFadeNode` (`unk154 = 0`), создание уникального `BSLightingShaderProperty` и `NiAlphaProperty` для поверхностей `BSLightingShaderProperty` и `BSEffectShaderProperty` с сохранением текстурной альфы, `silhouetteCutoutReference = 0`, предварительной подготовкой `kRimLighting` и поддержкой `HairTint`.
- `Firebird.SilhouettePool` (`src/SilhouettePool.ixx`) — хуки `ObjectNetCopy`/`ObjectNetProcess` под гейтом аудированных рантаймов для подавления контроллеров при клонировании, ремонт cookie `BSFlattenedBoneTree` (`NormalizeBoneTree`), перепривязка `NiSkinInstance` (`BindSkin`), `ReconcileLocals()`, отсечение частиц/билбордов (`AsParticlesGeom`, `NiBillboardNode`), пул клонов по `FormID` базового `BGSProjectile` с передачей поз по DFS-индексам (нуль удерживаемых живых `NiNode*`), `visibleStep = 1/255` дедупликацией, бюджетированием `ClonesPerFrame`/`CloneBudgetMs` и вытеснением по `IdlePoolSeconds`.
- `Firebird.BirdRuntime` (`src/BirdRuntime.ixx`) — владелец активных птиц на главном потоке (`unordered_map<uint32_t, ActiveBird>` по `ObjectRefHandle::native_handle()`), лимит `MaxActiveBirds`, управление полётом, `UpdateNavigation(delta)` (кэширование `steeringDir` и `avoidingObstacle`), `AnimateWings(delta)` (процедурные углы крыльев/крена до клонирования силуэтов), детекция завершения (`kProcessedImpacts` / `kDestroyed` / `Stopped` / `Expired`), ограниченная очередь `FireTrail` (`pendingDrops_`, лимит 64) с `FlushFireTrail()`, и эмиттер силуэтов `EmitGhostTrails()`.
- `Firebird.ProjectileHooks` (`src/ProjectileHooks.ixx`) — NG vtable-хуки на `RE::VTABLE_MissileProjectile[0]` (`UpdateImpl`, `GetGravity`, `CanReorient`) с учётом VR-смещения слотов.
- `src/Plugin.cpp` — composition root: `SKSEPluginLoad`, подписка на `SKSE::MessagingInterface`, `Revert` (`FBRD`), хуки `FrameUpdate` (`Main::Update`, порядок вне паузы: `FlushFireTrail()` -> `PruneInvalid()` -> `UpdateNavigation(delta)` -> `AnimateWings(delta)` -> `silhouettes.Tick()` -> `EmitGhostTrails()`) и `Shutdown` (`WinMain`) под гейтом аудированных версий.

### Контент-пак (`tools/BuildEsp.py`, `tools/BuildHawkNif.py` -> `content/`)
- Чистый SSE-меш `content/meshes/Firebird/FirebirdHawk.nif` (`user=12/user2=100`, 5 жёстких `BSTriShape`: `BirdOPreyBody01`, `bopWingR05/R06`, `bopWingL05/L06`, масштаб `0.55`, без `NiPathInterpolator`/`EditorMarker`/Havok).
- ESL-flagged Light Master `content/FirebirdSpell.esp` (`TES4.flags = 0x0200`, `FormVersion = 44`, мастер `Skyrim.esm`):
  - `0x000800` `PROJ FirebirdProj` (`Firebird\FirebirdHawk.nif`, взрыв при контакте `FirebirdExplosion`);
  - `0x000801` `EXPL FirebirdExplosion` (`Magic\FireBallExp01.nif`);
  - `0x000802` `MGEF FirebirdEffect` (Destruction, Fire & Forget, Aimed, AoE-флаг без `kNoArea`, `spellmakingArea = 15`);
  - `0x000803` `SPEL FirebirdSpell` (играбельное заклинание «Firebird»);
  - `0x000810` `SPEL FirebirdTrailSpell` -> `0x000811` `MGEF FirebirdTrailEffect` -> `0x000812` `PROJ FirebirdTrailProj` -> `0x000813` `EXPL FirebirdTrailExpl` -> `0x000814` `HAZD FirebirdTrailHazard` (`Magic\FireWallFX01.nif`, 5 с, `kAlignToNormal | kDropToGround`, ванильный урон `HazardWallofFireSpell 0008F3F1`).

## 3. Потоки данных и точки интеграции
- **Конфигурация:** `Data/SKSE/Plugins/Firebird.ini` читается при старте `SKSEPluginLoad`; все `Data/SKSE/Plugins/Firebird/*.json` читаются и разрешаются на `kDataLoaded`.
- **Поток навигации и облёта (`ObstacleAvoidance`):** в `FrameUpdate` (главный поток, вне шага Havok) `birds.UpdateNavigation(delta)` проверяет LOS до цели, при перекрытии стеной строит/обновляет маршрут A* по `BSNavmesh` (с проверкой потолка) и выпускает 13-лучевой веер `bhkWorld::PickObject` под единым `BSReadLockGuard`, сохраняя `steeringDir` и `avoidingObstacle`. В `OnProjectileUpdate` птица наводится по живому `currentPos + steeringDir * 400` с ускорением разворота `avoidanceTurnBoost` (а при прямой видимости на подлёте летит напрямую в цель).
- **Поток анимации крыльев (`AnimateWings`):** в `FrameUpdate` строго **до** `EmitGhostTrails` `WingFlapController` вычисляет углы крыльев и крен корпуса и обновляет локальные матрицы `BirdOPreyBody01`/`bopWing*` + `rootNode->Update()`, чтобы клонируемые силуэты фиксировали текущую фазу взмаха.
- **Поток FireTrail:** `MissileProjectile::UpdateImpl` никогда не вызывает `LaunchSpell` рекурсивно — `BirdRuntime::OnProjectileUpdate` лишь накапливает пройденную дистанцию через `FireTrailTracker` и кладёт `PendingFireDrop` в `pendingDrops_`. В следующем кадре `FrameUpdate` вызывает `birds.FlushFireTrail()`, который обменивает очередь на локальный буфер и выпускает заклинания вертикально вниз (`pitch = +pi/2`).
- **Поток 3D-силуэтов (`GhostTrail`):** в `FrameUpdate` после `AnimateWings(delta)` сначала вызывается `silhouettes.Tick(gameTime, idlePoolSeconds)`, затем `birds.EmitGhostTrails(silhouettes, gameTime)` копирует позы активных птиц в переиспользуемые слоты пула своего `BGSProjectile::formID` в рамках кадрового бюджета (`ClonesPerFrame`, `CloneBudgetMs`).
- **Точки интеграции с движком:**
  - Vtable-хуки `RE::VTABLE_MissileProjectile[0]`: `UpdateImpl` (SE/AE `0xAB`, VR `0xAC`), `GetGravity` (SE/AE `0xB5`, VR `0xB6`), `CanReorient` (SE/AE `0xC3`, VR `0xC4`).
  - Хуки `Main::Update` (`FrameUpdate`, `REL::VariantID{35565, 36564, 0x5BAB10}` + `Relocate(0x56D, 0x9DC, 0x611)`) и `WinMain` (`Shutdown`, `REL::VariantID{35545, 36544, 0x5B4290}` + `Relocate(0x35, 0x1AE, 0x35)`) устанавливаются на `kInputLoaded` после проверки версии (SE `1.5.97`, AE `1.6.1170`, VR `1.4.15`) и опкода `0xE8`.
  - Хуки `NiObjectNET` (`ObjectNetCopy` `REL::VariantID{69139, 70500, 0xCA5580} + Relocate(0x259, 0x25B, 0x259)` и `ObjectNetProcess` `REL::VariantID{69162, 70523, 0xCA6A50} + 0x64`) устанавливаются лениво при первом `FrameUpdate` для подавления контроллеров при клонировании 3D-силуэтов.

## 4. Жёсткие инварианты и границы (что нельзя нарушать)
| Инвариант | Правило | Как проверяется |
|---|---|---|
| Изоляция домена | `src/domain/` не содержит `RE::`, `SKSE::`, `REL::`, `REX::`, `PCH.h`, `Windows.h` | `tools/CheckInvariants.py` + компиляция нативных тестов без CommonLibSSE-NG |
| Ошибки как значения | В доменном слое и рендер-логике исключения не используются для контроля потока (`std::expected` / value-result / enum) | Код-ревью + тесты |
| Безопасность ссылок | Между кадрами хранятся только `RE::ObjectRefHandle` / `RE::ActorHandle`; `SilhouettePool` хранит только собственные клоны и DFS-индексы, никаких живых `RE::Projectile*`/`RE::NiNode*` | Код-ревью + инварианты жизненного цикла |
| Главный поток и отсутствие рекурсии / дедлоков Havok | Все мутации сцены, `LaunchSpell` (`FlushFireTrail`), Havok-лучи и NavMesh A* (`UpdateNavigation`), `AnimateWings` и операции `SilhouettePool` выполняются строго на главном потоке в `FrameUpdate`, никогда внутри `UpdateImpl` | Архитектура `FrameUpdate` / `UpdateImpl` + гарда `spawningFireTrail_` + `BSReadLockGuard` |
| Порядок уничтожения fade-контроллера | В `GhostSlot` поле `fade` (`BSFadeNode`) объявлено раньше `root`, чтобы клонированная сцена и ссылки шейдеров уничтожались раньше `fade` | Структура `GhostSlot` в `src/SilhouettePool.ixx` |
| Синхронность ESP, NIF и FormID | `content/FirebirdSpell.esp` байтово совпадает с `tools/BuildEsp.py`, имеет ESL-флаг `0x0200` / FormVersion `44`, проходит `espscan.py`, FormID в `FirebirdSpell.json` совпадают с `EXPORTED_FORMS`, а `FirebirdHawk.nif` валидный SSE NIF со всеми 5 узлами | `tools/CheckInvariants.py` + `BuildEsp.py --check` + `BuildHawkNif.py --check` |
| Гигиена кодировок и PS 5.1 | UTF-8 без BOM, LF для кода/JSON/MD, CRLF для `.ps1`/`.ini`, `.ps1` строго чистый ASCII | `tools/CheckInvariants.py` + `.githooks/pre-commit` |
| Нулевая политика предупреждений | Цели проекта собираются с `/W4 /WX` | `xmake.lua` + `.\tools\Dev.ps1 check` |

## 5. Источники истины (SSOT) и сгенерированные артефакты
| Артефакт | Источник истины | Команда синхронизации / проверки |
|---|---|---|
| `compile_commands.json` | `xmake.lua` | `.\tools\Dev.ps1 compile-commands` (входит в `check`) |
| `config/Firebird.ini`, `config/Firebird/*.json` | Схема в `src/domain/Config.ixx` и `docs/SPEC.md` | `python tools/CheckInvariants.py` + `Firebird.ConfigTests` |
| `content/FirebirdSpell.esp` | `tools/BuildEsp.py` | `python tools/BuildEsp.py --check` + `tools/CheckInvariants.py` + `espscan.py` |
| `content/meshes/Firebird/FirebirdHawk.nif` | `tools/BuildHawkNif.py` | `python tools/BuildHawkNif.py --check` + `tools/CheckInvariants.py` |

## 6. Жизненный цикл, потокобезопасность и ограничения
- Runtime-состояние никогда не сериализуется в сохранения (`FBRD` регистрирует только `Revert`).
- Все переходные данные (активные птицы, навигационное состояние, очередь `pendingDrops_`, все пулы силуэтов и `gameTime`) синхронно очищаются на `kPreLoadGame`, `kNewGame`, `kPostLoadGame`, `Revert`, выходе в `MainMenu`, `quitGame`/`resetGame` и `Shutdown`.
- `SKSE::Init` резервирует трамплин 256 байт через `InitInfo{ .log = false, .trampoline = true, .trampolineSize = 256 }` (хватает на `FrameUpdate`, `Shutdown`, `ObjectNetCopy` и `ObjectNetProcess`).
- Известное ограничение компилятора MSVC 14.44 с C++23-модулями: потребители модуля, экспортирующего `std::expected`, не должны повторно делать `#include <expected>` перед `import` во избежание ICE `C2028`; рендер-модули (`Materials.ixx`, `SilhouettePool.ixx`) используют собственные value-result структуры.

## 7. Архитектурные решения (ADR)
- Спецификация и обоснование заимствований из `GhostTrails`, `STB_ProjectileControl` и `SkywindProjectiles` зафиксированы в [`docs/SPEC.md`](SPEC.md).
- Собственный RFC-8259 JSON-парсер в `src/domain/Config.ixx` выбран вместо внешних JSON-пакетов для нулевых зависимостей unit-тестов, отсутствия исключений и чистой совместимости с C++23-модулями MSVC.
- Пул силуэтов индексируется по `BGSProjectile::formID` с без-указательной структурной сигнатурой `NodeSignature` и DFS-индексами `sourceIndex`, что позволяет одновременно летящим экземплярам одного и того же снаряда делить общий пул без удержания живых `NiNode*` между кадрами.
- Для `FirebirdTrailSpell` выбран ванильный механизм `EXPL.impactPlacedObject -> HAZD` (подтверждённый по `CWCatapultExp -> FireBarrierHazardDropCatapult` и `FXSummonHazardPlacer` в `Skyrim.esm`), чтобы огненная полоса гарантированно ставилась на любой поверхности без зависимости от таблицы материалов `IPDS`.
- Для взмахов крыльев выбран чистый SSE-меш `FirebirdHawk.nif` без запечённых `NiTransformController` + процедурный контроллер `WingFlapController` в C++: это даёт динамическую частоту взмахов, крен в виражах, планирование при пикировании и мгновенный захват позы крыльев 3D-силуэтами.
- Для облёта препятствий выбрана двухслойная схема (13-лучевой Havok Context Steering + ограниченный `BSNavmesh` A* в `FrameUpdate`), развязанная от `MissileProjectile::UpdateImpl`, чтобы исключить блокировки Havok и обеспечить прохождение как одиночных колонн/деревьев, так и соседних комнат через дверные проёмы.
