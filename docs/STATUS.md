# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** Этап 7.5a (`DONE`) — полировка морозных эффектов **Frost Owl**: наземный след заменён с сосулек (`FrostBarrier01.nif`) на чистый морозный туман (`Magic\IceHazard01.nif`), самой сове `FrostOwl.nif` добавлен ванильный морозный шлейф (`AddOnNode15` + `AddOnNode18`, `BSXFlags=0x11`), а `SilhouettePool` безопасно отсоединяет клонированные `BSValueNode`. Этап 7.5b (плавный вариант полёта по мотивам `Dreamsleeve` + улучшенная математика облёта препятствий) ожидает выбора варианта пользователем.
- **Активная задача:** `7.5a` завершён и задеплоен в MO2; ожидается выбор пользователя по вариантам для `7.5b` (плавный полёт + математика облёта).
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этапы 1–5 (MVP):** каркас, чистый домен, vtable-хуки `MissileProjectile`, поиск цели, огненная полоса `FireTrail`, 3D-шлейф силуэтов `SilhouettePool`, детерминированный ESL `FirebirdSpell.esp` с AoE-взрывом.
- **Этап 7.1 (Анимация крыльев):** детерминированный `content/meshes/Firebird/FirebirdHawk.nif`, `WingFlapController`, секция `wingAnimation`, `BirdRuntime::AnimateWings` до `EmitGhostTrails`.
- **Этап 7.2 (Облёт препятствий):** 3D Context Steering + `BSNavmesh` A*, 4 набора unit-тестов.
- **Этап 7.3 (Полировка + SKSE Menu):** 15-лучевой 3D Context Steering, сквозной Havok raycast, таймаут 3 с без цели, ближний бой, высота `>= 1 м` до финального пикирования, крылья `1.96` Гц, 4-страничное меню настроек в SKSE Menu Framework.
- **Этап 7.4 (Frost Owl — ледяная сова):**
  - `tools/BuildOwlNif.py` (`--check`) -> нативный SSE `content/meshes/Firebird/FrostOwl.nif` (562,765 Б, `user=12/user2=100`, скиновый `BSTriShape` с 5 иерархическими костями `OwlBody`/`OwlWingLInner`/`OwlWingLOuter`/`OwlWingRInner`/`OwlWingROuter`, перестроенные симметричные плавные веса крыльев, светящиеся жёсткие глаза `FrostOwlEyes`) + автономные `content/textures/Firebird/FrostOwl.dds` (ледяной перекрас, 1024×1024 DXT5) и `FrostOwl_n.dds` (1024×1024 DXT5);
  - `tools/BuildEsp.py` -> `content/FirebirdSpell.esp` (4,263 Б, ESL `0x0200`, 18 записей: 9 прежних `Firebird*` `0x800..0x814` без изменений + 9 новых `FrostOwl*` `0x820..0x834` с `ExplosionFrost01.nif`, `IceHazard01.nif`, `HazardWallofFrostSpell`, `DualValueModifier` Health+Stamina);
  - `config/Firebird/FirebirdSpell.json`: профиль `FirebirdSpell.esp|0x000820` с ледяным 3D-шлейфом (`[0.75, 0.95, 1.0, 0.70] -> [0.08, 0.30, 0.95, 0.0]`), `FrostOwlTrailSpell`, облётом препятствий и крыльями `1.96` Гц;
  - `tools/CheckInvariants.py`, `tools/Dev.ps1` (деплой и упаковка `meshes/` + `textures/`), `tests/ConfigTests.cpp` (мульти-профильный тест + round-trip).
- **Этап 7.5a (Полировка VFX Frost Owl):**
  - `FrostOwlTrailHazard` (`0x01000834`) переведён на `Magic\IceHazard01.nif` (`AddOnNode26` -> `MPSFrostHazard.nif`: чистый морозный туман + искры, без сосулек);
  - `FrostOwl.nif` (563,000 Б) получил `BSXFlags = 0x11` (`kAnimated | kAddon`) и ванильные морозные эмиттеры `AddOnNode15` (`MPSFrostMistTrail01`) + `AddOnNode18` (`MPSFrostMAGIceSpray`);
  - `src/SilhouettePool.ixx`: клонированные `RE::BSValueNode` отсоединяются от `ghost.root`, чтобы 3D-силуэты не дублировали частицы.

## Подтверждено в реальной / ручной проверке
- **Базовый ручной тест MVP в Skyrim SE 1.5.97 (2026-12-02):** плагин загружается, все хуки установлены, заклинание работает.
- **Ручной прогон Этапов 7.1–7.2 (2026-12-02):** замечания по поиску пути, ближнему бою, таймауту без цели, высоте над землёй, скорости крыльев и настройкам в SKSE Menu реализованы в Этапе `7.3`.

## Ожидает реальной / ручной проверки
- Прогон в Skyrim SE 1.5.97 (`TEST-07` .. `TEST-12`):
  - улучшенный поиск пути, ближний бой, таймаут 3 с, удержание высоты `>= 1 м`, замедленные крылья (`1.96` Гц), меню `F1` (SKSE Menu Framework);
  - ледяное заклинание `Frost Owl` (`help "Frost Owl" 4` -> `player.addspell <FormID>`): корректный рендер скинового SSE `FrostOwl.nif` с морозным оперением и светящимися глазами, плавные симметричные взмахи крыльев, голубой 3D-шлейф, чистый морозный наземный след `IceHazard01.nif` (без сосулек), характерный морозный шлейф позади самой совы (`AddOnNode15` + `AddOnNode18`), ледяной AoE-взрыв и переключение профиля `Frost Owl` в меню `F1`.

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, а `Materials.ixx` и `SilhouettePool.ixx` используют value-result структуры вместо `std::expected`, чтобы избежать ICE `C2028`.

## Следующие шаги
1. Проверить в Skyrim SE 1.5.97 (MO2) оба заклинания (`Firebird` и `Frost Owl`, кейсы `TEST-07` .. `TEST-12`) и зафиксировать результат в `docs/STATUS.md` и `docs/JOURNAL.md`.
2. Согласовать с пользователем варианты для Этапа `7.5b` (плавный полёт без дискретных гост-трейлов по мотивам `Dreamsleeve` + математический облёт препятствий) и реализовать их.
