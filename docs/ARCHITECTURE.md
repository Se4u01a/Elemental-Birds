# Архитектура системы — Firebird

Актуальное описание фактического устройства проекта, границ модулей, потоков данных, инвариантов и ограничений.

## 1. Назначение и границы
- **Предметная область:** data-driven донаводящиеся магические снаряды (`MissileProjectile`) в Skyrim SE/AE/VR с фазой вылета (`Launch`), плавным преследованием (`Homing`), периодической огненной полосой (`FireTrail`) и пулом 3D-силуэтов с градиентом «остывания» (`GhostTrail`).
- **Вне границ MVP:** ручной режим полёта от третьего лица (`FreeCameraState`), горячая перезагрузка JSON в рантайме (вынесены в этап 6 / V2), запись runtime-данных в сейвы Skyrim.

## 2. Структура модулей и слоёв
Зависимости строго направлены **к чистому домену** (`src/domain/` не знает про движок и ОС):

### Чистый домен (`src/domain/`, C++23 модули `.ixx`)
- `Firebird.FlightMath` (`src/domain/FlightMath.ixx`) — 3D-математика (`Vec3`, `EulerAngles`), преобразование углов по конвенции Skyrim (`pitch = -asin(dir.z)`, `yaw = atan2(dir.x, dir.y)`), вращение Родрига с ограничением `turnRateDegPerSec`, конечный автомат `FlightController` (`Launch -> Homing -> Finished`), аккумулятор дистанции `FireTrailTracker` и расчёт безопасной точки сброса `ComputeFireTrailOrigin` (смещение назад по горизонтали без занижения Z).
- `Firebird.Coverage` (`src/domain/Coverage.ixx`) — политики фильтрации поверхностей (`SurfacePolicy::Actor` / `SurfacePolicy::Projectile`), контракт нативного fade (`silhouetteCutoutReference = 0`, `ObjectFadeOpacity`), интерполяция цветового градиента «остывания» (`SampleCoolingGradient`).
- `Firebird.Config` (`src/domain/Config.ixx`) — нуль-зависимый RFC-8259 JSON-парсер на `std::expected`, валидатор `FormSpec` (`Plugin.esp|0xFormID`) и профилей снарядов, парсер `Firebird.ini`.

### Слой интеграции SKSE (`src/`)
- `src/PCH.h` — прекомпилированный заголовок CommonLibSSE-NG и STL (без `<expected>` из-за ограничения MSVC 14.44 C++23 modules).
- `Firebird.Logger` (`src/Logger.ixx`) — настройка `spdlog` (`Firebird.log`, уровни `info` / `debug` под `FIREBIRD_DIAGNOSTICS`).
- `Firebird.Settings` (`src/Settings.ixx`) — чтение `Data/SKSE/Plugins/Firebird.ini` и `Data/SKSE/Plugins/Firebird/*.json`, разрешение `BGSProjectile`/`SpellItem` на `kDataLoaded`, валидация `fireTrail` спелла (`GetAVEffect()->data.projectileBase`).
- `Firebird.Targeting` (`src/Targeting.ixx`) — поиск ближайшего валидного актора в `searchRadius` через `RE::TES::ForEachReferenceInRange`, фильтрация кастера (`Both`/`Player`/`NPC`), защита союзников, вычисление точки прицеливания (`NPC Spine2` с fallback на `height * 0.6`).
- `Firebird.BirdRuntime` (`src/BirdRuntime.ixx`) — владелец активных птиц на главном потоке (`unordered_map<uint32_t, ActiveBird>` по `ObjectRefHandle::native_handle()`), лимит `MaxActiveBirds`, управление полётом, детекция завершения (`kProcessedImpacts` / `kDestroyed` / `Stopped` / `Expired`), а также ограниченная очередь отложенных сбросов `FireTrail` (`pendingDrops_`, лимит 64) с безопасным `FlushFireTrail()` (RAII-гарда реентерабельности `spawningFireTrail_`, проверка `shooter`/`cell`/`spell`/`projectileBase`, вызов `RE::Projectile::LaunchSpell` строго вертикально вниз).
- `Firebird.ProjectileHooks` (`src/ProjectileHooks.ixx`) — NG vtable-хуки на `RE::VTABLE_MissileProjectile[0]` (`UpdateImpl`, `GetGravity`, `CanReorient`) с учётом VR-смещения слотов.
- `src/Plugin.cpp` — composition root: `SKSEPluginLoad`, подписка на `SKSE::MessagingInterface`, `Revert` (`FBRD`), хуки `FrameUpdate` (`Main::Update`, включает вызов `birds.FlushFireTrail()` вне паузы) и `Shutdown` (`WinMain`) под гейтом аудированных версий.
- *Запланировано в этапе 4:* `Materials.ixx`, `SilhouettePool.ixx`.

## 3. Потоки данных и точки интеграции
- **Конфигурация:** `Data/SKSE/Plugins/Firebird.ini` читается при старте `SKSEPluginLoad`; все `Data/SKSE/Plugins/Firebird/*.json` читаются и разрешаются на `kDataLoaded`.
- **Поток FireTrail:** `MissileProjectile::UpdateImpl` никогда не вызывает `LaunchSpell` рекурсивно — `BirdRuntime::UpdateBird` лишь накапливает пройденную дистанцию через `FireTrailTracker` и кладёт `PendingFireDrop` (хендл стрелка + позиция + `SpellItem*`) в `pendingDrops_`. В следующем кадре `FrameUpdate` вызывает `birds.FlushFireTrail()`, который обменивает очередь на локальный буфер и выпускает заклинания вертикально вниз (`pitch = +pi/2`).
- **Точки интеграции с движком:**
  - Vtable-хуки `RE::VTABLE_MissileProjectile[0]`: `UpdateImpl` (SE/AE `0xAB`, VR `0xAC`), `GetGravity` (SE/AE `0xB5`, VR `0xB6`), `CanReorient` (SE/AE `0xC3`, VR `0xC4`).
  - Хуки `Main::Update` (`FrameUpdate`, `REL::VariantID{35565, 36564, 0x5BAB10}` + `Relocate(0x56D, 0x9DC, 0x611)`) и `WinMain` (`Shutdown`, `REL::VariantID{35545, 36544, 0x5B4290}` + `Relocate(0x35, 0x1AE, 0x35)`) устанавливаются на `kInputLoaded` после проверки версии (SE `1.5.97`, AE `1.6.1170`, VR `1.4.15`) и опкода `0xE8`.
  - *(Этап 4.1)* Хуки `NiObjectNET` (`ObjectNetCopy`, `ObjectNetProcess`) для подавления контроллеров при клонировании 3D-силуэтов.

## 4. Жёсткие инварианты и границы (что нельзя нарушать)
| Инвариант | Правило | Как проверяется |
|---|---|---|
| Изоляция домена | `src/domain/` не содержит `RE::`, `SKSE::`, `REL::`, `REX::`, `PCH.h`, `Windows.h` | `tools/CheckInvariants.py` + компиляция нативных тестов без CommonLibSSE-NG |
| Ошибки как значения | В доменном слое и рендер-логике исключения не используются для контроля потока (`std::expected` / enum) | Код-ревью + тесты |
| Безопасность ссылок | Между кадрами хранятся только `RE::ObjectRefHandle` / `RE::ActorHandle`, никаких сырых `RE::Projectile*`/`RE::Actor*` | Код-ревью + инварианты жизненного цикла |
| Главный поток и отсутствие рекурсии | Все мутации сцены, `LaunchSpell` (`FlushFireTrail`) и операции `SilhouettePool` выполняются строго на главном потоке в `FrameUpdate`, никогда рекурсивно из `UpdateImpl` | Архитектура `FrameUpdate` / `UpdateImpl` + гарда `spawningFireTrail_` |
| Гигиена кодировок и PS 5.1 | UTF-8 без BOM, LF для кода/JSON/MD, CRLF для `.ps1`/`.ini`, `.ps1` строго чистый ASCII | `tools/CheckInvariants.py` + `.githooks/pre-commit` |
| Нулевая политика предупреждений | Цели проекта собираются с `/W4 /WX` | `xmake.lua` + `.\tools\Dev.ps1 check` |

## 5. Источники истины (SSOT) и сгенерированные артефакты
| Артефакт | Источник истины | Команда синхронизации / проверки |
|---|---|---|
| `compile_commands.json` | `xmake.lua` | `.\tools\Dev.ps1 compile-commands` (входит в `check`) |
| `config/Firebird.ini`, `config/Firebird/*.json` | Схема в `src/domain/Config.ixx` и `docs/SPEC.md` | `python tools/CheckInvariants.py` + `Firebird.ConfigTests` |
| `content/FirebirdSpell.esp` *(planned, этап 5.1)* | `tools/BuildEsp.py` | `python tools/BuildEsp.py --check` + `espscan.py` |

## 6. Жизненный цикл, потокобезопасность и ограничения
- Runtime-состояние никогда не сериализуется в сохранения (`FBRD` регистрирует только `Revert`).
- Все переходные данные (активные птицы и очередь `pendingDrops_`) синхронно очищаются на `kPreLoadGame`, `kNewGame`, `kPostLoadGame`, `Revert`, выходе в `MainMenu`, `quitGame`/`resetGame` и `Shutdown`.
- `SKSE::Init` резервирует трамплин 256 байт через `InitInfo{ .log = false, .trampoline = true, .trampolineSize = 256 }`.
- Известное ограничение компилятора MSVC 14.44 с C++23-модулями: потребители модуля, экспортирующего `std::expected`, не должны повторно делать `#include <expected>` перед `import` во избежание ICE `C2028`.

## 7. Архитектурные решения (ADR)
- Спецификация и обоснование заимствований из `GhostTrails`, `STB_ProjectileControl` и `SkywindProjectiles` зафиксированы в [`docs/SPEC.md`](SPEC.md).
- Собственный RFC-8259 JSON-парсер в `src/domain/Config.ixx` выбран вместо внешних JSON-пакетов для нулевых зависимостей unit-тестов, отсутствия исключений и чистой совместимости с C++23-модулями MSVC.
