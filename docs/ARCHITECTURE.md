# Архитектура системы — Firebird

Актуальное описание фактического устройства проекта, границ модулей, потоков данных, инвариантов и ограничений.

## 1. Назначение и границы
- **Предметная область:** data-driven донаводящиеся анимированные снаряды-существа (`MissileProjectile`) в Skyrim SE/AE/VR с фазой вылета (`Launch`), адаптивным преследованием (`Homing`, включая ближний бой и таймаут без цели), процедурными взмахами крыльев и креном (`WingFlapController`), двухслойным облётом препятствий и контролем минимальной высоты (15-лучевой 3D Havok Context Steering + A* по `BSNavmesh`), периодической огненной полосой (`FireTrail`), пулом 3D-силуэтов с градиентом «остывания» (`GhostTrail`) и опциональным внутриигровым меню настроек в SKSE Menu Framework.
- **Вне границ текущего релиза:** ручной режим полёта от третьего лица (`FreeCameraState`, этап 6 / V2), запись runtime-данных в сейвы Skyrim.

## 2. Структура модулей и слоёв
Зависимости строго направлены **к чистому домену** (`src/domain/` не знает про движок и ОС):

### Чистый домен (`src/domain/`, C++23 модули `.ixx`)
- `Firebird.FlightMath` (`src/domain/FlightMath.ixx`) — 3D-математика (`Vec3`, `EulerAngles`), преобразование углов по конвенции Skyrim (`pitch = -asin(dir.z)`, `yaw = atan2(dir.x, dir.y)`), вращение Родрига с ограничением `turnRateDegPerSec`, конечный автомат `FlightController` (`Launch -> Homing -> Finished`, таймаут без цели `noTargetTimeout` / `FinishReason::NoTargetTimeout`, ранний мили-выход `EngageHomingEarly()`, адаптивное усиление разворота и ограничение скорости в ближнем бою), процедурный контроллер взмахов крыльев и крена корпуса `WingFlapController` (по умолчанию `1.96` Гц), аккумулятор дистанции `FireTrailTracker` и расчёт безопасной точки сброса `ComputeFireTrailOrigin`.
- `Firebird.Navigation` (`src/domain/Navigation.ixx`) — 15-лучевой 3D Context Steering (`BuildProbeDirections` с широкими углами `±108°`, `EvaluateContextSteering` с раздельной проверкой видимости активной путевой точки `hasLosToGoal`, бонусом проёмов, отталкиванием от нормали и гистерезисом стороны облёта), чистая политика высоты над землёй `ApplyGroundClearance` (`minGroundClearance = 70.0` ~1 м до дистанции пикирования `diveDistance = 260.0`) и ограниченный A* по графу треугольников/порталов NavMesh (`FindNavPath` с частичным best-progress fallback, `SimplifyWaypoints`, `AdvanceWaypoint`).
- `Firebird.Coverage` (`src/domain/Coverage.ixx`) — политики фильтрации поверхностей (`SurfacePolicy::Actor` / `SurfacePolicy::Projectile`), контракт нативного fade (`silhouetteCutoutReference = 0`, `ObjectFadeOpacity`), интерполяция цветового градиента «остывания» (`SampleCoolingGradient`), ритм спавна силуэтов (`GhostCadence`), кадровый бюджет холодного клонирования (`CloneBudget`) и правило очистки простаивающих пулов (`IsPoolIdleExpired`).
- `Firebird.Config` (`src/domain/Config.ixx`) — нуль-зависимый RFC-8259 JSON-парсер на `std::expected`, валидатор и форматтер `FormSpec` (`Plugin.esp|0xFormID`), парсер и сериализаторы профилей (`SerializeProfilesJson`) и `Firebird.ini` (`ParseGlobalIni`, `SerializeGlobalIni`).

### Слой интеграции SKSE (`src/`)
- `src/PCH.h` — прекомпилированный заголовок CommonLibSSE-NG и STL (без `<expected>` из-за ограничения MSVC 14.44 C++23 modules).
- `Firebird.Logger` (`src/Logger.ixx`) — настройка `spdlog` (`Firebird.log`, уровни `info` / `debug` под `FIREBIRD_DIAGNOSTICS`).
- `Firebird.Settings` (`src/Settings.ixx`) — чтение, потокобезопасные снимки (`Snapshot()`), живое применение на главном потоке (`ApplyProfileConfig`, `ApplyGlobalLimits`), перезагрузка (`ReloadAll`) и сохранение `Data/SKSE/Plugins/Firebird.ini` и `Data/SKSE/Plugins/Firebird/*.json` (с сохранением неразрешённых профилей в файле), разрешение `BGSProjectile`/`SpellItem` на `kDataLoaded`.
- `Firebird.SettingsMenu` (`src/SettingsMenu.ixx`) — опциональное внутриигровое ImGui-меню в `SKSEMenuFramework.dll`: ленивое связывание через `GetModuleHandleW` + `GetProcAddress` на `kDataLoaded` (устойчивое к алфавитному порядку загрузки DLL), авто-определение кириллицы (`ImFont_FindGlyphNoFallback(0x0410)`), 4 страницы под разделом `Firebird`, маршалинг всех мутаций и сохранений на главный поток через `SKSE::GetTaskInterface()->AddTask`.
- `Firebird.Targeting` (`src/Targeting.ixx`) — поиск ближайшего валидного актора в `searchRadius` через `RE::TES::ForEachReferenceInRange`, фильтрация кастера (`Both`/`Player`/`NPC`), защита союзников, вычисление точки прицеливания (`NPC Spine2` с fallback на `height * 0.6`).
- `Firebird.ObstacleAvoidance` (`src/ObstacleAvoidance.ixx`) — безопасная прослойка облёта препятствий и удержания высоты: сквозной `RE::bhkWorld::PickObject` под `RE::BSReadLockGuard` (до 3 сегментов, проходящий мимо триггеров/акторов/кастера/цели до реальной твёрдой стены), нижний луч измерения высоты над землёй (`ProbeGroundAltitudeLocked`, включая `UpdateGroundClearanceOnly` при полёте без цели), поиск `BSNavmesh` по позиции ног цели, LOS-срезание вейпоинтов (string-pulling), обход меж-ячеечных порталов и подъём путевых точек не ниже `minGroundClearance + 20` с проверкой потолка.
- `Firebird.Materials` (`src/Materials.ixx`) — клонирование отсоединённого `BSFadeNode` (`unk154 = 0`), создание уникального `BSLightingShaderProperty` и `NiAlphaProperty` для поверхностей `BSLightingShaderProperty` и `BSEffectShaderProperty` с сохранением текстурной альфы, `silhouetteCutoutReference = 0`, предварительной подготовкой `kRimLighting` и поддержкой `HairTint`.
- `Firebird.SilhouettePool` (`src/SilhouettePool.ixx`) — хуки `ObjectNetCopy`/`ObjectNetProcess` под гейтом аудированных рантаймов для подавления контроллеров при клонировании, ремонт cookie `BSFlattenedBoneTree` (`NormalizeBoneTree`), перепривязка `NiSkinInstance` (`BindSkin`), `ReconcileLocals()`, отсечение частиц/билбордов (`AsParticlesGeom`, `NiBillboardNode`), пул клонов по `FormID` базового `BGSProjectile` с передачей поз по DFS-индексам (нуль удерживаемых живых `NiNode*`), `visibleStep = 1/255` дедупликацией, бюджетированием `ClonesPerFrame`/`CloneBudgetMs` и вытеснением по `IdlePoolSeconds`.
- `Firebird.BirdRuntime` (`src/BirdRuntime.ixx`) — владелец активных птиц на главном потоке (`unordered_map<uint32_t, ActiveBird>` по `ObjectRefHandle::native_handle()`, профили читаются по `projectileBaseId` без кэширования сырых указателей), лимит `MaxActiveBirds`, управление полётом (включая пропуск дуги взлёта и ранний выход в `Homing` для мили), `UpdateNavigation(delta)`, `AnimateWings(delta)`, очередь `pendingDrops_` + `FlushFireTrail()`, очередь `pendingKills_` + `FlushExpiredKills()` (`RE::Projectile::Kill()` для чистого исчезновения по таймауту) и эмиттер силуэтов `EmitGhostTrails()`.
- `Firebird.ProjectileHooks` (`src/ProjectileHooks.ixx`) — NG vtable-хуки на `RE::VTABLE_MissileProjectile[0]` (`UpdateImpl`, `GetGravity`, `CanReorient`) с учётом VR-смещения слотов.
- `src/Plugin.cpp` — composition root: `SKSEPluginLoad`, подписка на `SKSE::MessagingInterface`, `Revert` (`FBRD`), регистрация `SettingsMenu` на `kDataLoaded`, хуки `FrameUpdate` (`Main::Update`, порядок вне паузы: `FlushFireTrail()` -> `FlushExpiredKills()` -> `PruneInvalid()` -> `UpdateNavigation(delta)` -> `AnimateWings(delta)` -> `silhouettes.Tick()` -> `EmitGhostTrails()`) и `Shutdown` (`WinMain`) под гейтом аудированных версий.

### Контент-пак (`tools/BuildEsp.py`, `tools/BuildHawkNif.py` -> `content/`)
- Чистый SSE-меш `content/meshes/Firebird/FirebirdHawk.nif` (`user=12/user2=100`, 5 жёстких `BSTriShape`: `BirdOPreyBody01`, `bopWingR05/R06`, `bopWingL05/L06`, масштаб `0.55`, без `NiPathInterpolator`/`EditorMarker`/Havok).
- ESL-flagged Light Master `content/FirebirdSpell.esp` (`TES4.flags = 0x0200`, `FormVersion = 44`, мастер `Skyrim.esm`):
  - `0x000800` `PROJ FirebirdProj` (`Firebird\FirebirdHawk.nif`, взрыв при контакте `FirebirdExplosion`);
  - `0x000801` `EXPL FirebirdExplosion` (`Magic\FireBallExp01.nif`);
  - `0x000802` `MGEF FirebirdEffect` (Destruction, Fire & Forget, Aimed, AoE-флаг без `kNoArea`, `spellmakingArea = 15`);
  - `0x000803` `SPEL FirebirdSpell` (играбельное заклинание «Firebird»);
  - `0x000810` `SPEL FirebirdTrailSpell` -> `0x000811` `MGEF FirebirdTrailEffect` -> `0x000812` `PROJ FirebirdTrailProj` -> `0x000813` `EXPL FirebirdTrailExpl` -> `0x000814` `HAZD FirebirdTrailHazard` (`Magic\FireWallFX01.nif`, 5 с, `kAlignToNormal | kDropToGround`, ванильный урон `HazardWallofFireSpell 0008F3F1`).

## 3. Потоки данных и точки интеграции
- **Конфигурация и SKSE Menu:** `Data/SKSE/Plugins/Firebird.ini` читается при старте `SKSEPluginLoad`; все `Data/SKSE/Plugins/Firebird/*.json` читаются на `kDataLoaded`, после чего `SettingsMenu::Register` лениво биндит `SKSEMenuFramework.dll`. UI рендер-потока читает только mutex-защищённые `SettingsSnapshot`, а все изменения и сохранения отправляет на главный поток через `SKSE::GetTaskInterface()->AddTask`.
- **Поток навигации и контроля высоты (`ObstacleAvoidance`):** в `FrameUpdate` (главный поток, вне шага Havok) `birds.UpdateNavigation(delta)` при наличии цели проверяет прямую видимость и высоту до земли, в пределах `diveDistance` с чистым LOS снимает обход и ограничение высоты для прямого удара; иначе обновляет A* по `BSNavmesh` (с LOS-срезанием вейпоинтов) и выпускает 15-лучевой веер `bhkWorld::PickObject` под `BSReadLockGuard`. Без захваченной цели запускается облегчённый `UpdateGroundClearanceOnly` для удержания высоты `>= 1 м`.
- **Поток исчезновения без цели (`FlushExpiredKills`):** если `FlightController` завершает полёт с `NoTargetTimeout` (`3.0` с без цели) или `Expired`, `OnProjectileUpdate` ставит `ObjectRefHandle` в `pendingKills_`, а `FrameUpdate` безопасно вызывает `proj->Kill()` на главном потоке.
- **Поток анимации крыльев (`AnimateWings`):** в `FrameUpdate` строго **до** `EmitGhostTrails` `WingFlapController` вычисляет углы крыльев (`1.96` Гц) и крен корпуса и обновляет локальные матрицы `BirdOPreyBody01`/`bopWing*` + `rootNode->Update()`.
- **Поток FireTrail:** `MissileProjectile::UpdateImpl` никогда не вызывает `LaunchSpell` рекурсивно — `BirdRuntime::OnProjectileUpdate` лишь кладёт `PendingFireDrop` в `pendingDrops_`, а `FrameUpdate` сбрасывает очередь в `FlushFireTrail()`.
- **Поток 3D-силуэтов (`GhostTrail`):** в `FrameUpdate` после `AnimateWings(delta)` вызывается `silhouettes.Tick(...)`, затем `birds.EmitGhostTrails(...)`.
- **Точки интеграции с движком:**
  - Vtable-хуки `RE::VTABLE_MissileProjectile[0]`: `UpdateImpl` (SE/AE `0xAB`, VR `0xAC`), `GetGravity` (SE/AE `0xB5`, VR `0xB6`), `CanReorient` (SE/AE `0xC3`, VR `0xC4`).
  - Хуки `Main::Update` (`FrameUpdate`, `REL::VariantID{35565, 36564, 0x5BAB10}` + `Relocate(0x56D, 0x9DC, 0x611)`) и `WinMain` (`Shutdown`, `REL::VariantID{35545, 36544, 0x5B4290}` + `Relocate(0x35, 0x1AE, 0x35)`) устанавливаются на `kInputLoaded` после проверки версии (SE `1.5.97`, AE `1.6.1170`, VR `1.4.15`) и опкода `0xE8`.
  - Хуки `NiObjectNET` (`ObjectNetCopy` `REL::VariantID{69139, 70500, 0xCA5580} + Relocate(0x259, 0x25B, 0x259)` и `ObjectNetProcess` `REL::VariantID{69162, 70523, 0xCA6A50} + 0x64`) устанавливаются лениво при первом `FrameUpdate`.

## 4. Жёсткие инварианты и границы (что нельзя нарушать)
| Инвариант | Правило | Как проверяется |
|---|---|---|
| Изоляция домена | `src/domain/` не содержит `RE::`, `SKSE::`, `REL::`, `REX::`, `PCH.h`, `Windows.h` | `tools/CheckInvariants.py` + компиляция нативных тестов без CommonLibSSE-NG |
| Ошибки как значения | В доменном слое и рендер-логике исключения не используются для контроля потока (`std::expected` / value-result / enum) | Код-ревью + тесты |
| Безопасность ссылок | Между кадрами хранятся только `RE::ObjectRefHandle` / `RE::ActorHandle` и `FormID`; `ActiveBird` не кэширует сырые `ResolvedProfile*`; `SilhouettePool` не удерживает живые `RE::Projectile*`/`RE::NiNode*` | Код-ревью + инварианты жизненного цикла |
| Главный поток и отсутствие рекурсии / дедлоков Havok | Все мутации сцены, `LaunchSpell` (`FlushFireTrail`), `Projectile::Kill()` (`FlushExpiredKills`), Havok-лучи и NavMesh A* (`UpdateNavigation`), `AnimateWings`, `SilhouettePool` и изменения из `SettingsMenu` (`AddTask`) выполняются строго на главном потоке | Архитектура `FrameUpdate` / `AddTask` + гарда `spawningFireTrail_` + `BSReadLockGuard` |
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
- Все переходные данные (активные птицы, навигационное состояние, очереди `pendingDrops_` / `pendingKills_`, все пулы силуэтов и `gameTime`) синхронно очищаются на `kPreLoadGame`, `kNewGame`, `kPostLoadGame`, `Revert`, выходе в `MainMenu`, `quitGame`/`resetGame` и `Shutdown`.
- `SKSE::Init` резервирует трамплин 256 байт через `InitInfo{ .log = false, .trampoline = true, .trampolineSize = 256 }`.
- Известное ограничение компилятора MSVC 14.44 с C++23-модулями: потребители модуля, экспортирующего `std::expected`, не должны повторно делать `#include <expected>` перед `import` во избежание ICE `C2028`; рендер-модули (`Materials.ixx`, `SilhouettePool.ixx`) используют собственные value-result структуры.

## 7. Архитектурные решения (ADR)
- Спецификация и обоснование заимствований из `GhostTrails`, `STB_ProjectileControl` и `SkywindProjectiles` зафиксированы в [`docs/SPEC.md`](SPEC.md).
- Собственный RFC-8259 JSON-парсер и сериализаторы в `src/domain/Config.ixx` выбраны вместо внешних JSON-пакетов для нулевых зависимостей unit-тестов, отсутствия исключений и чистой совместимости с C++23-модулями MSVC.
- Пул силуэтов индексируется по `BGSProjectile::formID` с без-указательной структурной сигнатурой `NodeSignature` и DFS-индексами `sourceIndex`.
- Для `FirebirdTrailSpell` выбран ванильный механизм `EXPL.impactPlacedObject -> HAZD`.
- Для взмахов крыльев выбран чистый SSE-меш `FirebirdHawk.nif` без запечённых `NiTransformController` + процедурный контроллер `WingFlapController` в C++.
- Для облёта препятствий выбрана двухслойная схема (15-лучевой Havok Context Steering со сквозным raycast и контролем высоты `>= 1 м` + ограниченный `BSNavmesh` A* с LOS string-pulling и частичным best-progress fallback в `FrameUpdate`).
- Для SKSE Menu Framework выбрано собственное ленивое C-ABI связывание (`GetModuleHandleW` + `GetProcAddress` на `kDataLoaded` в `src/SettingsMenu.ixx`) вместо вендоринга официального 560 КБ заголовка: это гарантирует корректную регистрацию даже при загрузке `Firebird.dll` до `SKSEMenuFramework.dll` и нулевые предупреждения под `/W4 /WX`.
