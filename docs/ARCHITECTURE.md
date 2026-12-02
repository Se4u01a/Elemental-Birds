# Архитектура системы — Firebird

Актуальное описание фактического устройства проекта, границ модулей, потоков данных, инвариантов и ограничений.

## 1. Назначение и границы
- **Предметная область:** data-driven донаводящиеся магические снаряды (`MissileProjectile`) в Skyrim SE/AE/VR с фазой вылета (`Launch`), плавным преследованием (`Homing`), периодической огненной полосой (`FireTrail`) и пулом 3D-силуэтов с градиентом «остывания» (`GhostTrail`).
- **Вне границ MVP:** ручной режим полёта от третьего лица (`FreeCameraState`), горячая перезагрузка JSON в рантайме (вынесены в этап 6 / V2), запись runtime-данных в сейвы Skyrim.

## 2. Структура модулей и слоёв
Зависимости строго направлены **к чистому домену** (`src/domain/` не знает про движок и ОС):

### Чистый домен (`src/domain/`, C++23 модули `.ixx`)
- `Firebird.FlightMath` (`src/domain/FlightMath.ixx`) — 3D-математика (`Vec3`, `EulerAngles`), преобразование углов по конвенции Skyrim (`pitch = -asin(dir.z)`, `yaw = atan2(dir.x, dir.y)`), вращение Родрига с ограничением `turnRateDegPerSec`, конечный автомат `FlightController` (`Launch -> Homing -> Finished`), аккумулятор дистанции `FireTrailTracker`.
- `Firebird.Coverage` (`src/domain/Coverage.ixx`) — политики фильтрации поверхностей (`SurfacePolicy::Actor` / `SurfacePolicy::Projectile`), контракт нативного fade (`silhouetteCutoutReference = 0`, `ObjectFadeOpacity`), интерполяция цветового градиента «остывания» (`SampleCoolingGradient`).
- `Firebird.Config` (`src/domain/Config.ixx`) — нуль-зависимый RFC-8259 JSON-парсер на `std::expected`, валидатор `FormSpec` (`Plugin.esp|0xFormID`) и профилей снарядов, парсер `Firebird.ini`.

### Слой интеграции SKSE (`src/`)
- `src/PCH.h` — прекомпилированный заголовок CommonLibSSE-NG и STL.
- `Firebird.Logger` (`src/Logger.ixx`) — настройка `spdlog` (`Firebird.log`, уровни `info` / `debug` под `FIREBIRD_DIAGNOSTICS`).
- `src/Plugin.cpp` — composition root: `SKSEPluginLoad`, подписка на `SKSE::MessagingInterface` и `SKSE::SerializationInterface::SetRevertCallback` (`FBRD`).
- *Запланировано в этапах 2–4:* `Settings.ixx`, `ProjectileHooks.ixx`, `Targeting.ixx`, `BirdRuntime.ixx`, `Materials.ixx`, `SilhouettePool.ixx`.

## 3. Потоки данных и точки интеграции
- **Конфигурация:** `config/Firebird.ini` (глобальные лимиты) + `config/Firebird/*.json` (профили снарядов). В игре читаются из `Data/SKSE/Plugins/Firebird.ini` и `Data/SKSE/Plugins/Firebird/*.json` на `kDataLoaded` (этап 2.1).
- **Точки интеграции с движком (этапы 2–4):**
  - Vtable-хуки `RE::VTABLE_MissileProjectile[0]`: `UpdateImpl` (SE/AE `0xAB`, VR `0xAC`), `GetGravity` (SE/AE `0xB5`, VR `0xB6`), `CanReorient` (SE/AE `0xC3`, VR `0xC4`).
  - Хуки `Main::Update` (`FrameUpdate`, после фазы ожидания джобов) и `WinMain` (`Shutdown`) под гейтом аудированных версий SE 1.5.97 / AE 1.6.1170 / VR 1.4.15.
  - Хуки `NiObjectNET` (`ObjectNetCopy`, `ObjectNetProcess`) для подавления контроллеров при клонировании 3D-силуэтов.

## 4. Жёсткие инварианты и границы (что нельзя нарушать)
| Инвариант | Правило | Как проверяется |
|---|---|---|
| Изоляция домена | `src/domain/` не содержит `RE::`, `SKSE::`, `REL::`, `REX::`, `PCH.h`, `Windows.h` | `tools/CheckInvariants.py` + компиляция нативных тестов без CommonLibSSE-NG |
| Ошибки как значения | В доменном слое и рендер-логике исключения не используются для контроля потока (`std::expected` / enum) | Код-ревью + тесты |
| Безопасность ссылок | Между кадрами хранятся только `RE::ObjectRefHandle` / `RE::ActorHandle`, никаких сырых `RE::Projectile*`/`RE::Actor*` | Код-ревью + инварианты жизненного цикла |
| Главный поток | Все мутации сцены, `LaunchSpell` и операции `SilhouettePool` выполняются строго на главном потоке | Архитектура `FrameUpdate` / `UpdateImpl` |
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
- Все переходные данные (активные птицы, очередь огненной полосы, пул 3D-силуэтов) синхронно очищаются на `kPreLoadGame`, `kNewGame`, `Revert`, выходе в `MainMenu` и `Shutdown`.
- Известное ограничение компилятора MSVC 14.44 с C++23-модулями: потребители модуля, экспортирующего `std::expected`, не должны повторно делать `#include <expected>` перед `import` во избежание ICE `C2028` в IFC-таблице специализаций.

## 7. Архитектурные решения (ADR)
- Спецификация и обоснование заимствований из `GhostTrails`, `STB_ProjectileControl` и `SkywindProjectiles` зафиксированы в [`docs/SPEC.md`](SPEC.md).
- Собственный RFC-8259 JSON-парсер в `src/domain/Config.ixx` выбран вместо внешних JSON-пакетов для нулевых зависимостей unit-тестов, отсутствия исключений и чистой совместимости с C++23-модулями MSVC.
