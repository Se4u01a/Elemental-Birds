# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** MVP (Этапы 1–5) и Этап 7 (`7.1` динамические взмахи крыльев + `FirebirdHawk.nif`, `7.2` двухслойный облёт препятствий Havok + `BSNavmesh`) полностью реализованы (`DONE`), покрыты автотестами и готовы к повторному деплою и ручному тесту в Skyrim SE/AE/VR.
- **Активная задача:** нет (все задачи Этапов 1–5 и 7 завершены; этап 6 / V2 остаётся опциональным в `TODO`).
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этапы 1–5 (MVP):** каркас, чистый домен, vtable-хуки `MissileProjectile`, поиск цели, огненная полоса `FireTrail`, 3D-шлейф силуэтов `SilhouettePool`, детерминированный ESL `FirebirdSpell.esp` с AoE-взрывом.
- **Этап 7.1 (Анимация крыльев):** детерминированный `content/meshes/Firebird/FirebirdHawk.nif` (`tools/BuildHawkNif.py`), `WingFlapController` в `src/domain/FlightMath.ixx`, секция `wingAnimation` в JSON, процедурные взмахи и крен в `BirdRuntime::AnimateWings` строго до `EmitGhostTrails`.
- **Этап 7.2 (Облёт препятствий):** чистая навигация `src/domain/Navigation.ixx` (13-лучевой 3D Context Steering + ограниченный A* по NavMesh), прослойка `src/ObstacleAvoidance.ixx` (`bhkWorld::PickObject` под `BSReadLockGuard` + `RE::BSNavmesh` с порталами и проверкой потолка), секция `avoidance` в JSON, `BirdRuntime::UpdateNavigation` в `FrameUpdate`, 4 набора нативных C++23 unit-тестов (`FlightMathTests`, `CoverageTests`, `NavigationTests`, `ConfigTests`).

## Подтверждено в реальной / ручной проверке
- **Базовый ручной тест MVP в Skyrim SE 1.5.97 (2026-12-02):** плагин загружается, все хуки установлены (`Firebird.log` без ошибок/предупреждений), заклинание `Firebird` кастуется, наведение, огненная полоса и 3D-шлейф работают.

## Ожидает реальной / ручной проверки
- Повторный прогон в игре после деплоя Этапов `7.1` + `7.2`:
  - `TEST-07`: взмахи крыльев `FirebirdHawk.nif`, крен в вираже, планирование при пикировании и фиксация разных фаз взмаха в 3D-шлейфе силуэтов;
  - `TEST-08`: облёт стен/колонн/деревьев, пролёт через дверные проёмы и поиск пути в соседнюю комнату по `BSNavmesh`, когда враг за глухой стеной.

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, а `Materials.ixx` и `SilhouettePool.ixx` используют легковесные value-result структуры вместо `std::expected`, чтобы избежать ICE `C2028` при совместном импорте с `Firebird.Config`.

## Следующие шаги
1. Закоммитить Этап `7.2`, выполнить деплой в `D:\Games\stb\[F9] Mod Organizer\mods\Firebird` и пересобрать релизный архив `dist\Firebird-0.1.0-Release.zip`.
2. Проверить в игре `TEST-07` и `TEST-08` (при необходимости подстроить параметры `wingAnimation` / `avoidance` прямо в `FirebirdSpell.json`).
