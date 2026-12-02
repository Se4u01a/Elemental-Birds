# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 7.6 (`DONE`) — добавлены 1-кликовые пресеты 3D-шлейфа (`Без шлейфа (0)`, `Smooth (3)`, `Редкий (4/с)`, `Частый (18/с)`) и слайдер частоты `Силуэтов в секунду (0.5..40 /с)` в SKSE Menu Framework, умный приоритет целей (`ScoreTargetCandidate`: враги в бою строго приоритетнее мирной дичи/нейтралов + предпочтение целям по прямому курсу `forwardDot`) и Clairvoyance-навигация в данжах (`RE::Pathing` + `BSPathingLocation` резолвер, `TriangleFlag::kPreferred` в A*, алгоритм «Воронки» `FunnelSmoothCorridor` по 3D-порталам и буст A* до `>= 3072` узлов в интерьерах).
- **Активная задача:** ручной прогон в Skyrim SE 1.5.97 (MO2) кейсов `TEST-07` .. `TEST-17`.
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этапы 1–5 (MVP):** каркас, чистый домен, vtable-хуки `MissileProjectile`, поиск цели, огненная полоса `FireTrail`, 3D-шлейф силуэтов `SilhouettePool`, детерминированный ESL `FirebirdSpell.esp` с AoE-взрывом.
- **Этап 7.1 (Анимация крыльев):** детерминированный `content/meshes/Firebird/FirebirdHawk.nif`, `WingFlapController`, секция `wingAnimation`, `BirdRuntime::AnimateWings` до `EmitGhostTrails`.
- **Этап 7.2 (Облёт препятствий):** 3D Context Steering + `BSNavmesh` A*, 4 набора unit-тестов.
- **Этап 7.3 (Полировка + SKSE Menu):** 15-лучевой 3D Context Steering, сквозной Havok raycast, таймаут 3 с без цели, ближний бой, высота `>= 1 м` до финального пикирования, крылья `1.96` Гц, 4-страничное меню настроек в SKSE Menu Framework.
- **Этапы 7.4–7.5a (Frost Owl + полировка VFX):**
  - `tools/BuildOwlNif.py` (`--check`) -> нативный SSE `content/meshes/Firebird/FrostOwl.nif` (563,000 Б, `user=12/user2=100`, скиновый `BSTriShape` с 5 иерархическими костями `OwlBody`/`OwlWing*`, жёсткие светящиеся глаза `FrostOwlEyes`, `BSXFlags = 0x11` и ванильные морозные эмиттеры `AddOnNode15` + `AddOnNode18`) + автономные `FrostOwl.dds` / `FrostOwl_n.dds` (1024×1024 DXT5);
  - `FrostOwlTrailHazard` (`0x01000834`) использует `Magic\IceHazard01.nif` (чистый морозный туман + искры без сосулек);
  - `src/SilhouettePool.ixx`: клонированные `RE::BSValueNode` отсоединяются от `ghost.root`.
- **Этап 7.5b (Smooth Phantom Echoes + Vertical Vault + Dubins Overshoot):**
  - `src/domain/Coverage.ixx` + `src/SilhouettePool.ixx` + `src/BirdRuntime.ixx`: режим `GhostTrailMode::SmoothPhantom` — кольцевой буфер поз `PoseHistory`, поузловая интерполяция (`MixVec3` + shortest-arc `SlerpQuat` + `CoverBound`), обновление `previousWorld` / `world` / `local` + сброс `skin->frameID` на каждом кадре, мягкое появление `EchoBirthRamp` и пост-ударное долетание/затухание в `Tick`;
  - `src/domain/Navigation.ixx` + `src/ObstacleAvoidance.ixx`: 3-слойный облёт — **Vertical Vault**, **Dubins Overshoot & Re-Entry** и 15-лучевой 3D Context Steering + `BSNavmesh` A*;
  - `tools/BuildEsp.py` -> `content/FirebirdSpell.esp` (6,036 Б, ESL `0x0200`, 24 записи): 4 боевых заклинания (`Firebird`, `Frost Owl`, `Firebird (Smooth)`, `Frost Owl (Smooth)`).
- **Этап 7.6 (UI шлейфа, умный приоритет целей, Clairvoyance в данжах):**
  - `src/SettingsMenu.ixx`: 1-кликовые пресеты 3D-шлейфа (`Без шлейфа (0)`, `Smooth (3)`, `Редкий (4/с)`, `Частый (18/с)`), слайдер `Силуэтов в секунду (0.5..40 /с)` (синхронизирован с `interval = 1 / rate`) и расширенный диапазон `interval` (`0.015..2.00 s`);
  - `src/domain/FlightMath.ixx` + `src/Targeting.ixx` + `src/BirdRuntime.ixx`: чистый скоринг `ScoreTargetCandidate` (Tier 0: враги в бою -> Tier 1: не в бою враги / в бою -> Tier 2: нейтралы; угловой множитель `forwardDot` со смягчением в ближнем бою `< 220 u`; бонус за агрессию на кастера);
  - `src/domain/Navigation.ixx` + `src/ObstacleAvoidance.ixx`: Clairvoyance-навигация в данжах — нативный движковый резолвер `RE::Pathing::GetSingleton()` + `BSPathingLocation` (SE/AE с fallback на `FindNearestNavNode`), `BSNavmeshTriangle::TriangleFlag::kPreferred` (`0.78x` в A*), алгоритм «Воронки» `FunnelSmoothCorridor` по 3D-портальным рёбрам с отступом от стен/косяков и буст лимита узлов A* до `>= 3072` в интерьерах (`IsInteriorCell()`).

## Подтверждено в реальной / ручной проверке
- **Базовый ручной тест MVP в Skyrim SE 1.5.97 (2026-12-02):** плагин загружается, все хуки установлены, заклинание работает.
- **Ручной прогон Этапов 7.1–7.5b (2026-12-02):** плавный режим `Smooth` одобрен как основной кандидат; запрошены пресеты/частота шлейфа в SMF, умный приоритет целей (бой + курс) и Clairvoyance-навигация в данжах (реализовано в Этапе `7.6`).

## Ожидает реальной / ручной проверки
- Прогон в Skyrim SE 1.5.97 (`TEST-15` .. `TEST-17` и повторная проверка `TEST-07` .. `TEST-14`):
  - **SKSE Menu Framework (`F1`, `TEST-15`):** кнопки `Без шлейфа (0)`, `Smooth (3)`, `Редкий (4/с)`, `Частый (18/с)` и слайдер `Силуэтов в секунду (0.5..40 /с)` для сравнения чистой птицы без Ghost Trails и редких/плавных шлейфов;
  - **Умный приоритет целей (`TEST-16`):** враг в бою на средней дистанции выбирается раньше мирной лисички/нейтрала под ногами; среди врагов в бою цель по прямой траектории полёта выбирается раньше чуть более близкого врага сбоку/за спиной;
  - **Clairvoyance-навигация в данжах (`TEST-17`):** в многоуровневом подземелье/форте с коридорами и поворотами птица прокладывает гладкий сглаженный маршрут через проходы по `BSPathingLocation` + `kPreferred` + Funnel без зигзагов и цепляния углов.

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, а `Materials.ixx` и `SilhouettePool.ixx` используют value-result структуры вместо `std::expected`, чтобы избежать ICE `C2028`.
- Нативный резолвер `RE::Pathing` + `BSPathingLocation` активен на SE/AE (`!REL::Module::IsVR()`); на VR автоматически используется `FindNearestNavNode`.

## Следующие шаги
1. Проверить в Skyrim SE 1.5.97 (MO2) обновлённый билд (`TEST-15` .. `TEST-17`) и зафиксировать результат в `docs/STATUS.md` и `docs/JOURNAL.md`.
