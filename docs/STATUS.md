# Status — Firebird (2026-12-02)

## Быстрое восстановление контекста (Handover)
- **Текущая фаза / веха:** MVP полностью реализован (Этапы 1–5 = `DONE`) и задеплоен в `D:\Games\stb\[F9] Mod Organizer\mods\Firebird`; готов к ручному тестированию в Skyrim SE/AE/VR и (при необходимости) этапу 6 (V2).
- **Активная задача:** нет (MVP задеплоен в MO2, `FirebirdSpell.esp` готов к тестам; ожидает ручного прогона `TEST-01..TEST-06` в игре).
- **Единая команда проверки:** `powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check`
- **Блокеры:** нет.

## Реализовано и покрыто автотестами
- **Этап 1 (`1.1`):** инженерный каркас, `xmake.lua`, чистый домен (`FlightMath`, `Coverage`, `Config`), 3 набора нативных unit-тестов, `CheckInvariants.py`, `Dev.ps1`, `.githooks/pre-commit`.
- **Этап 2 (`2.1`):** `Settings.ixx`, `Targeting.ixx`, `BirdRuntime.ixx`, `ProjectileHooks.ixx`, `FrameUpdate`/`Shutdown` в `Plugin.cpp`, Release и Diagnostics сборки под `/W4 /WX`.
- **Этап 3 (`3.1`):** `ComputeFireTrailOrigin`, ограниченная очередь `PendingFireDrop` (лимит `64`) и `FlushFireTrail()` в `FrameUpdate`.
- **Этап 4 (`4.1`):** `GhostCadence`/`CloneBudget`/`IsPoolIdleExpired`, `src/Materials.ixx`, `src/SilhouettePool.ixx` (пул по `BGSProjectile::formID`, DFS-индексы без живых `NiNode*`, градиент остывания, `IdlePoolSeconds`), интеграция в `BirdRuntime` и `Plugin.cpp`.
- **Этап 5 (`5.1`):**
  - Детерминированный генератор `tools/BuildEsp.py` (`--check`) и сгенерированный ESL-плагин `content/FirebirdSpell.esp` (9 записей: `FirebirdProj`, `FirebirdExplosion`, `FirebirdEffect` с включённым AoE `15` ft, `FirebirdSpell` 25 маны / 0.35 с каст / 60 урона, `FirebirdTrailSpell`, `FirebirdTrailEffect`, `FirebirdTrailProj`, `FirebirdTrailExpl`, `FirebirdTrailHazard`; все ванильные FormID и NIF-пути проверены по `Skyrim.esm`).
  - Авто-инварианты в `tools/CheckInvariants.py`: байтовая синхронность `content/FirebirdSpell.esp` с `tools/BuildEsp.py`, проверка ESL-флага `0x0200` и FormVersion `44`, синхронизация FormID между `BuildEsp.py` и `config/Firebird/FirebirdSpell.json`, прогон `D:\Games\SkyrimTools\scripts\esp\espscan.py`.
  - Релизный архив `dist/Firebird-0.1.0-Release.zip` и деплой в `D:\Games\stb\[F9] Mod Organizer\mods\Firebird` выполнены и проверены.

## Подтверждено в реальной / ручной проверке
- Пока нет (запуск игры и ручной прогон в Skyrim SE/AE/VR не выполнялись из CLI).

## Ожидает реальной / ручной проверки
- `TEST-01..TEST-06` из [`docs/TESTING.md`](TESTING.md): обновление списка в MO2 (`F5`), включение мода `Firebird` и плагина `FirebirdSpell.esp`, выдача заклинания консолью (`help Firebird 4` -> `player.addspell <ID>`), проверка лога `Firebird.log`, полёта, огненной полосы, 3D-силуэтов крыльев, стресс-сценариев и перезагрузок/выхода.

## Известные ограничения
- MSVC 14.44 C++23 modules: `src/PCH.h` не включает `<expected>`, а `Materials.ixx` и `SilhouettePool.ixx` используют легковесные value-result структуры вместо `std::expected`, чтобы избежать ICE `C2028` при совместном импорте с `Firebird.Config`.

## Следующие шаги
1. Прогнать ручные тест-кейсы `TEST-01..TEST-06` в Skyrim SE 1.5.97 / AE 1.6.1170 через MO2.
2. При желании перейти к этапу `6.1` (V2): ручной режим полёта от третьего лица (`FreeCameraState`) и горячая перезагрузка JSON.
