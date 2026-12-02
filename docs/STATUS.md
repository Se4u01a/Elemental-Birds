# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 7.8 (`DONE`) — сделана плавная, естественная донаводка (`turnRateDegPerSec = 125`, `launchDelay = 0.22`, `meleeEngageDistance = 260`, `meleeTurnMultiplier = 1.60`, `avoidanceTurnBoost = 1.45`, smoothstep-вход в наведение и демпфирование малых углов `< 20°`) и полностью убран «магнит земли» сверху: птица вылетает и летит как обычный фаербол, а при приближении к земле (включая фазу `Launch` и подъёмы склонов впереди) не взрывается об землю, а плавно переходит в бреющий полёт на уровне `minGroundClearance`.
- **Активная задача:** нет (ожидание ручной проверки Этапа 7.8 в Skyrim SE 1.5.97 / AE 1.6.1170).
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этапы 1–5 (MVP):** каркас, чистый домен, vtable-хуки `MissileProjectile`, поиск цели, огненная полоса `FireTrail`, 3D-шлейф силуэтов `SilhouettePool`, детерминированный ESL `FirebirdSpell.esp` с AoE-взрывом.
- **Этап 7.1 (Анимация крыльев):** детерминированный `content/meshes/Firebird/FirebirdHawk.nif`, `WingFlapController`, секция `wingAnimation`, `BirdRuntime::AnimateWings` до `EmitGhostTrails`.
- **Этап 7.2 (Облёт препятствий):** 3D Context Steering + `BSNavmesh` A*, 4 набора unit-тестов.
- **Этап 7.3 (Полировка + SKSE Menu):** 15-лучевой 3D Context Steering, сквозной Havok raycast, таймаут 3 с без цели, ближний бой, защита от земли до финального пикирования, крылья `1.96` Гц, 4-страничное меню настроек в SKSE Menu Framework.
- **Этапы 7.4–7.5b:** `Frost Owl` (архивирована в `archive/owl/` на этапе `7.7`), `SmoothPhantom` (Dreamsleeve-стиль), Vertical Vault + Dubins Overshoot.
- **Этап 7.6:** пресеты/частота шлейфа в SMF, умный приоритет целей (`ScoreTargetCandidate`: бой + курс) и Clairvoyance-навигация в данжах (`RE::Pathing` + `BSPathingLocation` + `kPreferred` + `FunnelSmoothCorridor`).
- **Этап 7.7:** 3 стихийных ястреба (`FirebirdHawk.nif`, `FrostBirdHawk.nif`, `LightningBirdHawk.nif`), 27-записный ESL `FirebirdSpell.esp` (`Firebird`, `FrostBird`, `LightningBird`), непрерывный наземный след (`maxDrops = 0`, `HAZD limit = 80, lifetime = 3.5` с), автовыбор последнего каста в SMF + `DetachPhantomsForBird` + кнопка «Применить шлейф ко всем птицам», архивация совы в `archive/owl/`.
- **Этап 7.8:** плавная кинематографичная донаводка (`turnRateDegPerSec = 125`, `launchDelay = 0.22`, `meleeTurnMultiplier = 1.60`, `avoidanceTurnBoost = 1.45`, smoothstep `homingRamp` 0.35 с, ease-out `< 20°`) + фаербольный полёт без «магнита земли» сверху и защитный ground skim (динамическая подушка выравнивания, защита в фазе `Launch`, look-ahead луч склона впереди).

## Подтверждено в реальной / ручной проверке
- **Базовый ручной тест MVP в Skyrim SE 1.5.97 (2026-12-02):** плагин загружается, все хуки установлены, заклинание работает.
- **Ручной прогон Этапа 7.7 (2026-12-02):** три стихийных ястреба, непрерывный след и SMF-синхронизация проверены в игре; выявлены 2 замечания (агрессивная донаводка и «магнит земли» сверху от двустороннего `ApplyGroundClearance`), устранённые в Этапе 7.8.

## Ожидает реальной / ручной проверки
- `TEST-18` .. `TEST-22` (Этапы 7.7–7.8) в Skyrim SE 1.5.97 (MO2): плавность донаводки на средней и ближней дистанциях, фаербольный вылет с возвышенности/по прямой без притягивания к земле сверху, плавный переход в бреющий полёт над землёй при броске вниз в землю и на подъёмах склонов.
- Сквозные сценарии `TEST-16` / `TEST-17` (умный приоритет целей в бою рядом с мирной дичью и Clairvoyance-навигация в данжах).

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, а `Materials.ixx` и `SilhouettePool.ixx` используют value-result структуры вместо `std::expected`, чтобы избежать ICE `C2028`.
- Нативный резолвер `RE::Pathing` + `BSPathingLocation` активен на SE/AE (`!REL::Module::IsVR()`); на VR автоматически используется `FindNearestNavNode`.

## Следующие шаги
1. Ручная проверка Этапа 7.8 в Skyrim SE 1.5.97 через MO2 (`Firebird`, `FrostBird`, `LightningBird`).
2. При необходимости дальнейших доработок — переход к Этапу 6.1 (V2: ручной полёт / хоткей перезагрузки) или точечной полировке по итогам теста.
