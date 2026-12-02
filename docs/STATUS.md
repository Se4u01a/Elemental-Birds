# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 7.5b (`DONE`) — реализованы плавные живые фантомы-эхо в духе `Dreamsleeve` (`SmoothPhantom`, кольцевой буфер поз + `lerp`/`slerp` + `previousWorld` без TAA-строба + пост-ударное долетание), 2-е игровые заклинания **`Firebird (Smooth)`** и **`Frost Owl (Smooth)`** в `FirebirdSpell.esp` (24 записи, ESL `0x0200`), а также математический облёт препятствий **Vertical Vault** (потолочный перелёт) + **Dubins Overshoot & Re-Entry** ($R_{\min} = v / \omega_{\max}$) и полные настройки в SKSE Menu Framework.
- **Активная задача:** нет (все пункты плана `7.5b` завершены; ожидает полевой проверки в Skyrim SE 1.5.97).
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
  - `src/domain/Navigation.ixx` + `src/ObstacleAvoidance.ixx`: 3-слойный облёт — **Vertical Vault** (3 лёгких Havok-луча проверки потолка/дуги/верха под единым `BSReadLockGuard`, взлёт над стенами/камнями при свободном потолке и автоматическое подавление в низких пещерах), **Dubins Overshoot & Re-Entry** (`ComputeTurnRadius`, `IsInsideTurningCircle` — пролёт по чистой касательной, когда цель внутри $R_{\min}$, с последующим широким доворотом) и 15-лучевой 3D Context Steering + `BSNavmesh` A*;
  - `tools/BuildEsp.py` -> `content/FirebirdSpell.esp` (6,036 Б, ESL `0x0200`, 24 записи): добавлены 2-е игровые заклинания **`Firebird (Smooth)`** (`0x01000840..0x01000843`) и **`Frost Owl (Smooth)`** (`0x01000850..0x01000853`), прежние `0x800..0x834` не затронуты;
  - `config/Firebird/FirebirdSpell.json`: 4 профиля (`0x800`, `0x820` в режиме `Stepped`; `0x840`, `0x850` в режиме `SmoothPhantom` с 3 фантомами); все 4 профиля включены в `SettingsMenu.ixx` с новыми контролами Vertical Vault, Dubins Overshoot и `GhostTrailMode`.

## Подтверждено в реальной / ручной проверке
- **Базовый ручной тест MVP в Skyrim SE 1.5.97 (2026-12-02):** плагин загружается, все хуки установлены, заклинание работает.
- **Ручной прогон Этапов 7.1–7.4 (2026-12-02):** замечания по морозным VFX, плавному полёту и облёту препятствий реализованы в Этапах `7.5a` и `7.5b`.

## Ожидает реальной / ручной проверки
- Прогон в Skyrim SE 1.5.97 (`TEST-07` .. `TEST-14`):
  - **Frost Owl VFX (`7.5a`):** чистый морозный наземный след `IceHazard01.nif` (без сосулек) + морозный шлейф позади самой совы (`AddOnNode15` + `AddOnNode18`);
  - **Smooth Variants (`7.5b`):** заклинания **`Firebird (Smooth)`** (`help "Firebird (Smooth)" 4`) и **`Frost Owl (Smooth)`** (`help "Frost Owl (Smooth)" 4`) — плавные живые фантомы-эхо без дискретных «ступенек», отсутствие строба TAA, мягкое долетание и растворение после взрыва;
  - **Vertical Vault & Dubins Overshoot (`7.5b`):** взлёт птицы вверх над стеной/камнем на открытой местности, отсутствие врезания в низкий потолок пещер, пролёт чуть дальше и чистый широкий разворот в цель при резком боковом заходе;
  - **SKSE Menu Framework (`F1`):** переключение всех 4 профилей, живой переключатель `Stepped` / `SmoothPhantom` и ползунки Vertical Vault / Dubins Overshoot.

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, а `Materials.ixx` и `SilhouettePool.ixx` используют value-result структуры вместо `std::expected`, чтобы избежать ICE `C2028`.

## Следующие шаги
1. Проверить в Skyrim SE 1.5.97 (MO2) все 4 заклинания (`Firebird`, `Frost Owl`, `Firebird (Smooth)`, `Frost Owl (Smooth)`, кейсы `TEST-07` .. `TEST-14`) и зафиксировать результат в `docs/STATUS.md` и `docs/JOURNAL.md`.
