# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 7.7 (`DONE`) — созданы 3 стихийных ястреба (`Firebird`, `FrostBird`, `LightningBird`), сова `Frost Owl` перенесена в `archive/owl/`, все 3 заклинания по умолчанию используют `SmoothPhantom` с 1-кликовым переключением `Off` / `Smooth` / `Stepped` в SKSE Menu Framework, исправлен UX настройки частоты шлейфа (автовыбор последнего каста игрока в SMF + мгновенное отключение активных фантомов + кнопка «Применить шлейф ко всем птицам»), реализован ровный полёт на заданной высоте над землёй (свободный подъём в небо только если игрок сам бросил птицу вверх под углом `>= 22°`) и непрерывный наземный след на весь полёт с плавным исчезновением старых пятен (`maxDrops = 0` без лимита, `HAZD limit = 80`, `lifetime = 3.5` с).
- **Активная задача:** нет (ожидание ручной проверки Этапа 7.7 в Skyrim SE 1.5.97 / AE 1.6.1170).
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этапы 1–5 (MVP):** каркас, чистый домен, vtable-хуки `MissileProjectile`, поиск цели, огненная полоса `FireTrail`, 3D-шлейф силуэтов `SilhouettePool`, детерминированный ESL `FirebirdSpell.esp` с AoE-взрывом.
- **Этап 7.1 (Анимация крыльев):** детерминированный `content/meshes/Firebird/FirebirdHawk.nif`, `WingFlapController`, секция `wingAnimation`, `BirdRuntime::AnimateWings` до `EmitGhostTrails`.
- **Этап 7.2 (Облёт препятствий):** 3D Context Steering + `BSNavmesh` A*, 4 набора unit-тестов.
- **Этап 7.3 (Полировка + SKSE Menu):** 15-лучевой 3D Context Steering, сквозной Havok raycast, таймаут 3 с без цели, ближний бой, удержание высоты до финального пикирования, крылья `1.96` Гц, 4-страничное меню настроек в SKSE Menu Framework.
- **Этапы 7.4–7.5b:** `Frost Owl` (архивирована в `archive/owl/` на этапе `7.7`), `SmoothPhantom` (Dreamsleeve-стиль), Vertical Vault + Dubins Overshoot.
- **Этап 7.6:** пресеты/частота шлейфа в SMF, умный приоритет целей (`ScoreTargetCandidate`: бой + курс) и Clairvoyance-навигация в данжах (`RE::Pathing` + `BSPathingLocation` + `kPreferred` + `FunnelSmoothCorridor`).
- **Этап 7.7:** 3 стихийных ястреба (`FirebirdHawk.nif`, `FrostBirdHawk.nif`, `LightningBirdHawk.nif`), 27-записный ESL `FirebirdSpell.esp` (`Firebird`, `FrostBird`, `LightningBird`), ровный круизный полёт (`launchPitchOffsetDeg = 0.0`, двустороннее удержание `minGroundClearance = 100.0` + `IsSkywardCast` при броске вверх), непрерывный наземный след (`maxDrops = 0`, `HAZD limit = 80, lifetime = 3.5` с), автовыбор последнего каста в SMF + `DetachPhantomsForBird` + кнопка «Применить шлейф ко всем птицам», архивация совы в `archive/owl/`.

## Подтверждено в реальной / ручной проверке
- **Базовый ручной тест MVP в Skyrim SE 1.5.97 (2026-12-02):** плагин загружается, все хуки установлены, заклинание работает.
- **Ручной прогон Этапа 7.6 (2026-12-02):** `Smooth`-режим и базовая логика подтверждены; выявленные 4 замечания (частота шлейфа, самопроизвольный набор высоты, обрыв наземного следа, запрос на `FrostBird`/`LightningBird` и архив совы) устранены в Этапе 7.7.

## Ожидает реальной / ручной проверки
- `TEST-18` .. `TEST-21` (Этап 7.7) в Skyrim SE 1.5.97 (MO2): `FrostBird` и `LightningBird` (внешний вид, крылья, частицы, взрывы, стихийный урон), ровный круизный полёт на заданной высоте vs свободный бросок в небо, непрерывный наземный след на весь полёт с плавным угасанием старых пятен, автовыбор последней птицы и настройка частоты / «Применить ко всем» в SKSE Menu Framework.
- Сквозные сценарии `TEST-16` / `TEST-17` (умный приоритет целей в бою рядом с мирной дичью и Clairvoyance-навигация в данжах).

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, а `Materials.ixx` и `SilhouettePool.ixx` используют value-result структуры вместо `std::expected`, чтобы избежать ICE `C2028`.
- Нативный резолвер `RE::Pathing` + `BSPathingLocation` активен на SE/AE (`!REL::Module::IsVR()`); на VR автоматически используется `FindNearestNavNode`.

## Следующие шаги
1. Ручная проверка Этапа 7.7 в Skyrim SE 1.5.97 через MO2 (`Firebird`, `FrostBird`, `LightningBird`).
2. При необходимости дальнейших доработок — переход к Этапу 6.1 (V2: ручной полёт / хоткей перезагрузки) или точечной полировке по итогам теста.
