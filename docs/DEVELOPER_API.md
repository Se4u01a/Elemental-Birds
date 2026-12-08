# Firebird Developer API — руководство для разработчиков

Подробное руководство по интеграции сторонних **SKSE-плагинов (C / C++17+)**, **Papyrus-скриптов** и **data-driven модов** с рантаймом `Firebird` (`API v1`).

> **Связь с офлайн-фабрикой заклинаний:** создание новых постоянных записей `SPEL` / `MGEF` / `PROJ` в ESP/ESL с гарантированной совместимостью сохранений выполняется на этапе сборки через [`tools/BuildSpell.py`](../tools/BuildSpell.py) (см. [`docs/SPELL_API.md`](SPELL_API.md)). **Developer API** дополняет фабрику живыми инструментами в рантайме: обратимым редактированием любых загруженных форм, динамическим конструированием/патчингом профилей полёта, регистрацией кастомных стражей, программным запуском управляемых снарядов и подпиской на события их жизненного цикла.

---

## 1. Архитектура и уровни интеграции

`Firebird` предоставляет 4 взаимодополняющих интерфейса поверх единого рантайма:

| Уровень | Артефакт | Потребители | Особенности |
|---|---|---|---|
| **C-ABI v1** | [`include/Firebird/FirebirdAPI.h`](../include/Firebird/FirebirdAPI.h) | Любые SKSE-плагины (C11 / C++17+, MSVC/Clang, любой форк CommonLibSSE / SKSE) | Нулевые зависимости от `RE::*`, `SKSE::*`, `std::*`, `Windows.h`; ABI-стабильная таблица функций с `structSize` и `apiVersion` (x64-раскладка закреплена C11 `_Static_assert`) |
| **Header-only C++ Builder SDK** | [`include/Firebird/FirebirdBuilder.hpp`](../include/Firebird/FirebirdBuilder.hpp) | SKSE-плагины на C++17/20/23 | Fluent-конструкторы `ProfileBuilder`, `SpellEditorBuilder`, `GuardianBuilder`, `LaunchBuilder` и хелпер `RequestViaMessaging`; локале-независимый JSON (`<charconv>`) и атомарный `SpellEditorBuilder::Apply` |
| **Papyrus API** | [`scripts/source/FirebirdAPI.psc`](../scripts/source/FirebirdAPI.psc) | Papyrus-скрипты квестов, перков, MCM, эффектов | 21 глобальная native-функция; все мутации автоматически маршалятся на главный поток через `SKSE::TaskInterface` с проверкой поколения сессии |
| **Data-driven JSON** | `Data/SKSE/Plugins/Firebird/*.json` и `patches/*.json` | Модмейкеры без C++ | `schemaVersion: 2` (`presets` + `extends`), `guardians[]`, декларативные обратимые патчи форм `patches/*.json` |

---

## 2. Потокобезопасность, жизненный цикл и Save-safety

1. **Главный игровой поток для мутаций (C-ABI / C++):**
   - Все мутирующие методы `FirebirdApiV1` (`RegisterProfileJson`, `PatchProfileJson`, `UnregisterProfile`, `RegisterGuardian`, `UnregisterGuardian`, `ApplyPatchJson`, `EditSpell`, `SetSpellEffect`, `AddSpellEffect`, `RemoveSpellEffect`, `EditMagicEffect`, `EditProjectileData`, `EditExplosionData`, `ResetSpell`, `ResetAllEdits`, `LaunchGuidedSpell`, `ReloadAll`) **обязаны** вызываться с главного игрового потока Skyrim (например, из `kDataLoaded`, `kPostLoadGame`, `Main::Update` или через `SKSE::GetTaskInterface()->AddTask(...)`).
   - Вызов мутации из другого потока немедленно и безопасно возвращает `FirebirdResult_WrongThread` без модификации памяти игры.
   - Потокобезопасны для вызова из любого потока: `SubscribeEvents`, `UnsubscribeEvents`, `GetActiveBirdCount` (lock-free atomic), `GetBirdLimit` (lock-free кэш, обновляемый на главном потоке), `HasProfile` и `ExportProfileJson` (защищены `shared_mutex` привязки хоста и мьютексом хранилища), а также все функции `FirebirdAPI.psc` в Papyrus (мост сам переносит мутации через `AddTask`).
2. **Когда API готов:**
   - Получать указатель `const FirebirdApiV1*` можно уже начиная с `SKSE::MessagingInterface::kPostLoad` (на неподдерживаемой версии Skyrim API не активируется и `Firebird_GetApiV1()` возвращает `nullptr`).
   - Вызовы, работающие с загруженными формами Skyrim (`EditSpell`, `RegisterProfileJson`, `RegisterGuardian`, `LaunchGuidedSpell` и т.д.), доступны после `kDataLoaded` (до этого вернут `FirebirdResult_NotReady`).
3. **Обратимость, атомарность и границы сессии (Save-safety):**
   - Перед первым изменением любой формы (`SPEL`, `MGEF`, `PROJ`, `EXPL`) `Firebird` сохраняет её исходный снапшот в памяти (включая `hostileCount` и `avEffectSetting` для `SPEL`, которые автоматически пересчитываются при `Add`/`Remove`/`ReplaceBase` эффектов).
   - `ApplyPatchJson` и `SpellEditorBuilder::Apply` выполняются **атомарно**: при ошибке валидации или отсутствующей форме на любом шаге все уже выполненные изменения пакета откатываются, не оставляя частично изменённых форм.
   - `ResetSpell(formId)` и `ResetAllEdits()` возвращают ровно исходные значения до правки; новые `RE::Effect*`, добавленные через `AddSpellEffect`, корректно освобождаются при `Shutdown`, а исходные движковые `RE::Effect*` никогда не удаляются через `delete`.
   - Runtime-изменения форм и профилей **не записываются в сохранения Skyrim** (косейв `FBRD` используется только для `Revert`), поэтому плагин не оставляет «мусора» в сейвах.
   - Автоматические файловые патчи `Data/SKSE/Plugins/Firebird/patches/*.json` и профили `Data/SKSE/Plugins/Firebird/*.json` применяются на `kDataLoaded` и сохраняются на протяжении работы игры. **Сессионные** runtime-правки форм (`EditSpell`/`ApplyPatchJson`/...) и runtime-регистрации профилей/стражей, выполненные после начала игровой сессии, автоматически откатываются на границах сессии (`kPreLoadGame`, `kNewGame`, `kPostLoadGame`, `Revert`, выход в `MainMenu`), а устаревшие отложенные задачи Papyrus (`AddTask`) из предыдущей сессии отбрасываются. При смене локации или смерти игрока в рамках текущей сессии эти настройки сохраняются.

---

## 3. Быстрый старт (SKSE-плагин на C++)

### Шаг 1. Подключите заголовки SDK

Скопируйте каталог `include/Firebird/` (два файла: `FirebirdAPI.h` и `FirebirdBuilder.hpp`) в свой проект или добавьте `Firebird/include` в include-пути:

- **xmake (`xmake.lua`):**
  ```lua
  add_includedirs("extern/Firebird/include")
  ```
- **CMake (`CMakeLists.txt`):**
  ```cmake
  target_include_directories(MyPlugin PRIVATE "${CMAKE_SOURCE_DIR}/extern/Firebird/include")
  ```

### Шаг 2. Получите `const FirebirdApiV1*`

Поддерживаются два равноправных способа — через **SKSE MessagingInterface** (рекомендуется) и через прямой **DLL export**.

#### Способ A (рекомендуемый): через `SKSE::MessagingInterface`

```cpp
#include <Firebird/FirebirdBuilder.hpp>

namespace
{
  const FirebirdApiV1* g_firebird = nullptr;

  void OnSkseMessage(SKSE::MessagingInterface::Message* msg)
  {
    if (!msg) {
      return;
    }
    if (msg->type == SKSE::MessagingInterface::kPostLoad) {
      g_firebird = Firebird::SDK::RequestViaMessaging(SKSE::GetMessagingInterface());
      if (g_firebird) {
        SKSE::log::info("Connected to Firebird API v{} (plugin {})",
          g_firebird->apiVersion,
          g_firebird->pluginVersion ? g_firebird->pluginVersion : "unknown");
      }
    } else if (msg->type == SKSE::MessagingInterface::kDataLoaded && g_firebird) {
      // Все ESP/ESL загружены: здесь безопасно редактировать формы, регистрировать профили и стражей.
      SetupMyFirebirdSpells(g_firebird);
    }
  }
}
```

#### Способ B: напрямую через `GetModuleHandleW` + `GetProcAddress` (без Messaging)

Удобно, если нужна минимальная точка интеграции или вызов на чистом C:

```cpp
#include <Windows.h>
#include <Firebird/FirebirdAPI.h>

const FirebirdApiV1* AcquireFirebirdApiDirect()
{
  HMODULE mod = GetModuleHandleW(L"Firebird.dll");
  if (!mod) {
    return nullptr;
  }
  auto getter = reinterpret_cast<FirebirdGetApiV1Fn>(
    GetProcAddress(mod, FIREBIRD_EXPORT_GET_API));
  if (!getter) {
    return nullptr;
  }
  const FirebirdApiV1* api = getter();
  if (!api || api->apiVersion < FIREBIRD_API_VERSION || api->structSize < sizeof(FirebirdApiV1)) {
    return nullptr;
  }
  return api;
}
```

---

## 4. Примеры использования на C++

### Пример 1. Живое обратимое редактирование заклинания и его эффектов (`SpellEditorBuilder`)

Сделаем ванильный `Fireball` (`Skyrim.esm|0x01C789`) быстрее на зарядке, дешевле, сильнее по урону и добавим дополнительный магический эффект (например, оглушение / ожог), а также привяжем к его `MGEF` управляемый снаряд и изменим радиус взрыва:

```cpp
#include <Firebird/FirebirdBuilder.hpp>

void CustomizeSpellLive(const FirebirdApiV1* api)
{
  auto* dh = RE::TESDataHandler::GetSingleton();
  auto* fireballSpell = dh->LookupForm<RE::SpellItem>(0x01C789, "Skyrim.esm");
  auto* bonusMgef     = dh->LookupForm<RE::EffectSetting>(0x0153D3, "Skyrim.esm");
  auto* fireballMgef  = dh->LookupForm<RE::EffectSetting>(0x01C788, "Skyrim.esm");
  auto* myProj        = dh->LookupForm<RE::BGSProjectile>(0x000800, "MyMod.esp");
  auto* myExpl        = dh->LookupForm<RE::BGSExplosion>(0x000801, "MyMod.esp");
  if (!fireballSpell || !bonusMgef) {
    return;
  }

  // 1) Редактируем сам SPEL и его список эффектов атомарной цепочкой (внутри вызывает ApplyPatchJson)
  const FirebirdResult spellRes = Firebird::SDK::SpellEditorBuilder(fireballSpell->GetFormID())
    .Cost(35)
    .ChargeTime(0.25f)
    .IgnoreResistance(false)
    .ModifyEffect(/*index=*/0, /*magnitude=*/85.0f, /*area=*/18u, /*duration=*/2u)
    .AddEffect(bonusMgef->GetFormID(), /*magnitude=*/0.5f, /*area=*/0u, /*duration=*/1u)
    .Apply(api);

  if (spellRes != FirebirdResult_Ok) {
    SKSE::log::warn("Spell edit failed: {}", static_cast<int>(spellRes));
  }

  // 2) Привязываем к MGEF управляемый PROJ (каталог заклинаний Firebird обновится автоматически)
  if (fireballMgef && myProj) {
    FirebirdMgefEdit mgefEdit{};
    mgefEdit.structSize       = sizeof(FirebirdMgefEdit);
    mgefEdit.mgefFormId       = fireballMgef->GetFormID();
    mgefEdit.flags            = FirebirdMgefEdit_BaseCost | FirebirdMgefEdit_Projectile;
    mgefEdit.baseCost         = 1.2f;
    mgefEdit.projectileFormId = myProj->GetFormID();
    api->EditMagicEffect(&mgefEdit);
  }

  // 3) Меняем скорость PROJ и радиус EXPL
  if (myProj) {
    FirebirdProjDataEdit projEdit{};
    projEdit.structSize = sizeof(FirebirdProjDataEdit);
    projEdit.projFormId = myProj->GetFormID();
    projEdit.flags      = FirebirdProjEdit_Speed | FirebirdProjEdit_Gravity;
    projEdit.speed      = 1500.0f;
    projEdit.gravity    = 0.0f;
    api->EditProjectileData(&projEdit);
  }

  if (myExpl) {
    FirebirdExplDataEdit explEdit{};
    explEdit.structSize = sizeof(FirebirdExplDataEdit);
    explEdit.explFormId = myExpl->GetFormID();
    explEdit.flags      = FirebirdExplEdit_Radius | FirebirdExplEdit_Damage;
    explEdit.radius     = 260.0f;
    explEdit.damage     = 40.0f;
    api->EditExplosionData(&explEdit);
  }
}

// В любой момент можно полностью откатить конкретный SPEL или все правки:
void RevertSpellChanges(const FirebirdApiV1* api, std::uint32_t spellFormId)
{
  api->ResetSpell(spellFormId);
  // Или api->ResetAllEdits();
}
```

### Пример 2. Конструирование и живой патчинг профиля поведения снаряда (`ProfileBuilder`)

```cpp
#include <Firebird/FirebirdBuilder.hpp>

void RegisterCustomProjectileBehavior(const FirebirdApiV1* api, std::uint32_t projFormId)
{
  // Полная регистрация нового профиля поведения
  const auto reg = Firebird::SDK::ProfileBuilder()
    .CasterFilter("Both")
    .TargetMode("NearestHostile")
    .PlayerFlightMode(FirebirdPlayerFlightMode_Patrol)
    .GravityScale(0.0f)
    .LaunchDelay(0.18f)
    .SearchRadius(3200.0f)
    .TurnRate(145.0f)
    .Speed(1350.0f)
    .MeleeEngageDistance(280.0f)
    .MeleeTurnMultiplier(1.75f)
    .PatrolOrbitRadius(900.0f)
    .GuardianOrbitRadius(420.0f)
    .PatrolOutdoorHeight(520.0f)
    .PatrolIndoorHeight(150.0f)
    .PatrolReturnDistance(1800.0f)
    .IgnoreCollisionUntilImpact(/*enabled=*/true, /*enableDistance=*/140.0f)
    .Avoidance(/*enabled=*/true, /*navmeshEnabled=*/true, /*havokEnabled=*/true)
    .GroundSkim(/*minClearance=*/100.0f, /*diveDistance=*/260.0f)
    .FireTrail("FirebirdSpell.esp|0x000810", /*stepDistance=*/140.0f, /*maxDrops=*/0u)
    .GhostTrail(/*enabled=*/true, "SmoothPhantom", /*phantomCount=*/3u, /*hideBaseMesh=*/false)
    .GhostColors({ 0.25f, 0.80f, 1.0f, 0.9f }, { 0.05f, 0.25f, 0.75f, 0.0f }, 3.4f, 0.6f, 2.2f)
    .AddNodeRotation("RotorPivot", "Z", 2.5f)
    .AddNodeSwing("TailPivot", "Y", 1.8f, 28.0f)
    .Register(api, projFormId);

  if (!reg) {
    SKSE::log::error("RegisterProfileJson failed ({}): {}", static_cast<int>(reg.code), reg.error);
    return;
  }

  // Точечный живой патч (глубокое слияние только указанных полей без потери остальных!)
  const auto patch = Firebird::SDK::ProfileBuilder()
    .TurnRate(220.0f)
    .Speed(1650.0f)
    .Patch(api, projFormId);

  if (!patch) {
    SKSE::log::warn("PatchProfileJson failed: {}", patch.error);
  }
}
```

> **Экспорт текущего профиля в JSON:** `ExportProfileJson` поддерживает стандартный двухшаговый паттерн C-ABI (сначала вызов с `outBuf = nullptr, outBufSize = 0` для получения нужного размера `*outWritten`, затем чтение в буфер).

### Пример 3. Регистрация собственного динамического стража (`GuardianBuilder`)

Стражи больше не ограничены тремя встроенными стихиями — любой мод может зарегистрировать собственный бафф-эффект с произвольным интервалом спавна, радиусом поиска врагов, опциональным служебным снарядом и отдельной квотой `GLOB`:

```cpp
void RegisterArcaneGuardian(const FirebirdApiV1* api)
{
  auto* dh = RE::TESDataHandler::GetSingleton();
  auto* buffMgef    = dh->LookupForm<RE::EffectSetting>(0x000900, "MyArcaneMod.esp");
  auto* buffSpell   = dh->LookupForm<RE::SpellItem>(0x000901, "MyArcaneMod.esp");
  auto* attackSpell = dh->LookupForm<RE::SpellItem>(0x000902, "MyArcaneMod.esp");
  if (!buffMgef || !attackSpell) {
    return;
  }

  const FirebirdResult res = Firebird::SDK::GuardianBuilder(
      buffMgef->GetFormID(),
      attackSpell->GetFormID())
    .EnhancementSpell(buffSpell ? buffSpell->GetFormID() : 0u)
    .GuardianProjectile(0u)     // 0 = переиспользовать PROJ из attackSpell
    .QuotaGlobal(0u)            // 0 = общая квота FirebirdBirdLimit / MaxPlayerPatrols
    .SpawnInterval(2.5f)        // диапазон [0.1, 300.0] сек
    .EnemyRadius(1600.0f)       // диапазон [0.0, 30000.0] ед.
    .Register(api);

  if (res != FirebirdResult_Ok) {
    SKSE::log::warn("RegisterGuardian failed: {}", static_cast<int>(res));
  }
}
```

### Пример 4. Программный запуск управляемого снаряда и подписка на события

```cpp
namespace
{
  std::uint64_t g_eventToken = 0;

  void OnFirebirdEvent(const FirebirdProjectileEvent* ev, void* /*userData*/)
  {
    if (!ev || ev->structSize < sizeof(FirebirdProjectileEvent)) {
      return;
    }
    switch (ev->type) {
      case FirebirdEventType_Tracked:
        SKSE::log::info("Bird {:08X} spawned by {:08X} -> target {:08X}",
          ev->projectileRefHandle, ev->casterFormId, ev->targetFormId);
        break;
      case FirebirdEventType_TargetChanged:
        SKSE::log::info("Bird {:08X} switched target to {:08X}",
          ev->projectileRefHandle, ev->targetFormId);
        break;
      case FirebirdEventType_Finished:
        SKSE::log::info("Bird {:08X} finished after {:.2f}s (reason={})",
          ev->projectileRefHandle, ev->elapsedSec, ev->finishReason);
        break;
      default:
        break;
    }
  }
}

void SubscribeAndLaunch(const FirebirdApiV1* api, RE::Actor* caster, RE::SpellItem* spell, RE::Actor* target)
{
  if (!g_eventToken) {
    g_eventToken = api->SubscribeEvents(&OnFirebirdEvent, nullptr);
  }

  std::uint32_t handle = 0;
  const FirebirdResult res = Firebird::SDK::LaunchBuilder(caster->GetFormID(), spell->GetFormID())
    .Target(target ? target->GetFormID() : 0u)
    .OverrideTurnRate(240.0f)
    .OverrideSpeed(1500.0f)
    .OverrideFlightMode(FirebirdPlayerFlightMode_Combat)
    .Launch(api, &handle);

  if (res == FirebirdResult_Ok) {
    SKSE::log::info("Launched guided spell, ref handle = {:08X}", handle);
  }
}
```

> **Важно про колбэк событий:** события `Tracked`, `TargetChanged` и `Finished` ставятся в отложенную FIFO-очередь и доставляются в `FirebirdEventCallback` на главном игровом потоке в конце кадра (`FrameUpdate`) или после завершения очистки (`ResetSession`). Поэтому из колбэка безопасно вызывать методы `FirebirdApiV1` (включая `LaunchGuidedSpell`, `RegisterProfileJson`, `SubscribeEvents` и самоотписку `UnsubscribeEvents`). При вызове `UnsubscribeEvents(token)` с внешнего потока метод синхронно дожидается завершения уже выполняющегося вызова колбэка, гарантируя, что после возврата `userData` можно безопасно освобождать.

### Пример 5. Безопасный вызов мутации из фонового потока

Если ваш код находится не на главном потоке (например, внутри хука AI/анимации/рабочего потока), маршалируйте вызов через `SKSE::TaskInterface`:

```cpp
void ScheduleBoostFromAnyThread(const FirebirdApiV1* api, std::uint32_t spellId, float newMagnitude)
{
  if (!api) {
    return;
  }
  SKSE::GetTaskInterface()->AddTask([api, spellId, newMagnitude]() {
    Firebird::SDK::SpellEditorBuilder(spellId)
      .ModifyEffect(0u, newMagnitude)
      .Apply(api);
  });
}
```

---

## 5. Справочник C-ABI v1 (`include/Firebird/FirebirdAPI.h`)

### Константы рукопожатия и версионирования

- `FIREBIRD_API_VERSION` = `1u`
- `FIREBIRD_PLUGIN_NAME` = `"Firebird"`
- `FIREBIRD_MSG_REQUEST_API` = `0x46424150u` (`'FBAP'`)
- `FIREBIRD_EXPORT_GET_API` = `"Firebird_GetApiV1"`

### Коды возврата (`FirebirdResult`)

| Код | Значение | Смысл |
|---|---|---|
| `FirebirdResult_Ok` | `0` | Успешно выполнено |
| `FirebirdResult_InvalidArgument` | `1` | `nullptr`, неверный `structSize`, неизвестные флаги или некорректные аргументы |
| `FirebirdResult_NotReady` | `2` | Плагин ещё не прошёл `kDataLoaded` или уже выгружен |
| `FirebirdResult_FormNotFound` | `3` | Указанный `FormID` не найден или имеет неверный тип формы (`SPEL`/`MGEF`/`PROJ`/`EXPL`/`Actor`) |
| `FirebirdResult_ValidationFailed` | `4` | Невалидный JSON или значение вышло за безопасные границы домена |
| `FirebirdResult_CapacityReached` | `5` | Достигнут лимит активных птиц (`MaxActiveBirds`) или квоты |
| `FirebirdResult_NotFound` | `6` | Профиль, страж, индекс эффекта или токен подписки не найден |
| `FirebirdResult_BufferTooSmall` | `7` | Выходной буфер `ExportProfileJson` мал (`*outWritten` содержит требуемый размер с `\0`) |
| `FirebirdResult_WrongThread` | `8` | Мутирующая функция вызвана не с главного игрового потока |

### Таблица функций `FirebirdApiV1`

| Группа | Метод | Поток | Назначение |
|---|---|---|---|
| **Метаданные** | `structSize`, `apiVersion`, `pluginVersion` | Любой | Проверка совместимости ABI |
| **Профили** | `RegisterProfileJson(projFormId, json, errBuf, errBufSize)` | Главный | Зарегистрировать / заменить runtime-профиль `BGSProjectile` |
| **Профили** | `PatchProfileJson(projFormId, patchJson, errBuf, errBufSize)` | Главный | Глубоко слить JSON-патч с существующим (или базовым) профилем `BGSProjectile` |
| **Профили** | `UnregisterProfile(projFormId)` | Главный | Удалить runtime-профиль (при наличии файлового JSON возвращается файловый профиль) |
| **Профили** | `HasProfile(projFormId)` | Любой | Возвращает `1`, если для `projFormId` активен профиль, иначе `0` |
| **Профили** | `ExportProfileJson(projFormId, outBuf, outBufSize, outWritten)` | Любой | Сериализовать активный профиль `projFormId` в JSON UTF-8 |
| **Стражи** | `RegisterGuardian(const FirebirdGuardianDesc* desc)` | Главный | Зарегистрировать или обновить динамического стража по `enhancementEffectId` |
| **Стражи** | `UnregisterGuardian(enhancementEffectId)` | Главный | Удалить динамически зарегистрированного стража |
| **Живой редактор** | `ApplyPatchJson(patchJsonUtf8, errBuf, errBufSize)` | Главный | Атомарно применить JSON-документ патчей `spells`/`magicEffects`/`projectiles`/`explosions` (с полным откатом при ошибке) |
| **Живой редактор** | `EditSpell(const FirebirdSpellEdit* edit)` | Главный | Изменить поля `SPEL` по битовой маске `FirebirdSpellEditFlags` |
| **Живой редактор** | `SetSpellEffect(spellId, index, values)` | Главный | Изменить `magnitude` / `area` / `duration` / `cost` существующего эффекта по индексу |
| **Живой редактор** | `AddSpellEffect(spellId, mgefId, values, outIndex)` | Главный | Добавить новый `RE::Effect` к `SPEL`, пересчитать `hostileCount`/`avEffectSetting` и вернуть его индекс |
| **Живой редактор** | `RemoveSpellEffect(spellId, index)` | Главный | Убрать эффект из `SPEL` и пересчитать враждебность (без `delete` движкового объекта, полностью обратимо) |
| **Живой редактор** | `EditMagicEffect(const FirebirdMgefEdit* edit)` | Главный | Изменить поля `MGEF` (`baseCost`, `taper*`, `secondAVWeight`, `projectileBase`, `explosion`) |
| **Живой редактор** | `EditProjectileData(const FirebirdProjDataEdit* edit)` | Главный | Изменить поля `PROJ` (`speed`, `range`, `gravity`, `collisionRadius`, `force`, `fadeOutTime`, `explosion`) |
| **Живой редактор** | `EditExplosionData(const FirebirdExplDataEdit* edit)` | Главный | Изменить поля `EXPL` (`radius`, `force`, `damage`, `imageSpaceRadius`) |
| **Живой редактор** | `ResetSpell(spellFormId)` | Главный | Восстановить исходное состояние конкретного `SPEL` (поля, враждебность и список эффектов) |
| **Живой редактор** | `ResetAllEdits()` | Главный | Восстановить все изменённые `SPEL`, `MGEF`, `PROJ` и `EXPL` |
| **Запуск и события** | `LaunchGuidedSpell(req, outProjRefHandle)` | Главный | Запустить заклинание с опциональными оверрайдами цели, позиции, углов, `turnRate`, `speed`, `flightMode` |
| **Запуск и события** | `SubscribeEvents(callback, userData)` | Любой | Подписаться на отложенную FIFO-доставку `Tracked` / `TargetChanged` / `Finished`; возвращает ненулевой токен |
| **Запуск и события** | `UnsubscribeEvents(token)` | Любой | Отменить подписку по токену (с внешнего потока синхронно дожидается активного колбэка) |
| **Диагностика** | `GetActiveBirdCount()` / `GetBirdLimit()` | Любой | Число активных управляемых снарядов и текущий лимит квоты (lock-free атомики) |
| **Диагностика** | `ReloadAll()` | Главный | Полная перезагрузка INI, `patches/*.json` и `Firebird/*.json` |

### Причины завершения в `FirebirdProjectileEvent::finishReason`

- `FirebirdFinishReason_None` (`0`) — для событий `Tracked` и `TargetChanged`
- `FirebirdFinishReason_ImpactOrDestroyed` (`1`) — попадание или уничтожение снаряда движком
- `FirebirdFinishReason_Expired` (`2`) — истёк `maxFlightTime`
- `FirebirdFinishReason_NoTargetTimeout` (`3`) — истёк `noTargetTimeout` без захваченной цели
- `FirebirdFinishReason_Stopped` (`4`) — снаряд остановился
- `FirebirdFinishReason_RetiredByQuota` (`5`) — вытеснен квотой патруля / стражей
- `FirebirdFinishReason_GuardianEnded` (`6`) — закончился бафф стража или кастер стал недоступен
- `FirebirdFinishReason_SessionReset` (`7`) — очистка при загрузке сейва, смене локации, смерти игрока или выходе

---

## 6. Papyrus API (`scripts/source/FirebirdAPI.psc`)

Файл [`scripts/source/FirebirdAPI.psc`](../scripts/source/FirebirdAPI.psc) автоматически копируется в `Data/Scripts/Source/FirebirdAPI.psc` при деплое, а скомпилированный `Scripts/FirebirdAPI.pex` включается в релизные архивы (`Dev.ps1 package`).

### Гарантии Papyrus-моста
- Все 21 функция зарегистрированы как `Global Native` в скрипте `FirebirdAPI`.
- Все мутирующие вызовы **немедленно проверяют аргументы**, ставят задачу на главный поток через `SKSE::GetTaskInterface()->AddTask` (захватывая только `FormID`, примитивы и текущее поколение сессии `SessionGeneration`, никогда не сырые указатели на формы!) и возвращают `True`, если задача поставлена в очередь. Если до выполнения задачи произошёл сброс игровой сессии (загрузка сейва / новая игра / главное меню), устаревшая задача безопасно отбрасывается.
- Функции чтения (`GetApiVersion`, `GetActiveBirdCount`, `GetBirdLimit`, `HasProfile`) выполняются синхронно.

### Полный список функций

```papyrus
; --- Версия и диагностика ---
Int  Function GetApiVersion() Global Native
Int  Function GetActiveBirdCount() Global Native
Int  Function GetBirdLimit() Global Native
Bool Function HasProfile(Projectile akProjectile) Global Native

; --- Динамические профили снарядов ---
Bool Function RegisterProfileJson(Projectile akProjectile, String asProfileJson) Global Native
Bool Function PatchProfileJson(Projectile akProjectile, String asPatchJson) Global Native
Bool Function UnregisterProfile(Projectile akProjectile) Global Native

; --- Динамические стражи ---
Bool Function RegisterGuardian(MagicEffect akEnhancementEffect, Spell akAttackSpell, Spell akEnhancementSpell = None, Projectile akGuardianProjectile = None, GlobalVariable akQuotaGlobal = None, Float afSpawnInterval = 3.0, Float afEnemyRadius = 1200.0) Global Native
Bool Function UnregisterGuardian(MagicEffect akEnhancementEffect) Global Native

; --- Живое обратимое редактирование форм ---
Bool Function ApplyPatchJson(String asPatchJson) Global Native
Bool Function SetSpellEffect(Spell akSpell, Int aiEffectIndex, Float afMagnitude, Int aiArea = -1, Int aiDuration = -1) Global Native
Bool Function AddSpellEffect(Spell akSpell, MagicEffect akEffect, Float afMagnitude, Int aiArea = 0, Int aiDuration = 0) Global Native
Bool Function RemoveSpellEffect(Spell akSpell, Int aiEffectIndex) Global Native
Bool Function SetSpellCostOverride(Spell akSpell, Int aiCost) Global Native
Bool Function SetMagicEffectProjectile(MagicEffect akEffect, Projectile akProjectile) Global Native
Bool Function SetProjectileSpeed(Projectile akProjectile, Float afSpeed) Global Native
Bool Function SetExplosionRadius(Explosion akExplosion, Float afRadius, Float afDamage = -1.0) Global Native
Bool Function ResetSpell(Spell akSpell) Global Native
Bool Function ResetAllEdits() Global Native

; --- Управляемый запуск и перезагрузка ---
; aiFlightMode: -1 = из профиля, 0 = Timed, 1 = Combat, 2 = Patrol
Bool Function LaunchGuidedSpell(Actor akCaster, Spell akSpell, Actor akForcedTarget = None, Float afTurnRateDegPerSec = -1.0, Float afSpeed = -1.0, Int aiFlightMode = -1) Global Native
Bool Function ReloadAll() Global Native
```

### Пример Papyrus-скрипта

```papyrus
Scriptname MyArcaneController extends Quest

Spell Property MyFireSpell Auto
MagicEffect Property MyStaggerMgef Auto
MagicEffect Property MyGuardianBuffMgef Auto
Spell Property MyGuardianBuffSpell Auto
Projectile Property MyArcaneProj Auto

Event OnInit()
    If FirebirdAPI.GetApiVersion() < 1
        Debug.Trace("MyArcaneController: Firebird SKSE plugin not installed")
        Return
    EndIf

    ; 1. Усилить урон эффекта #0 и добавить оглушение на 1 секунду
    FirebirdAPI.SetSpellEffect(MyFireSpell, 0, 90.0, 20, -1)
    FirebirdAPI.AddSpellEffect(MyFireSpell, MyStaggerMgef, 0.5, 0, 1)

    ; 2. Зарегистрировать профиль наведения и плавного шлейфа для своего PROJ
    String profileJson = "{\"flight\":{\"turnRateDegPerSec\":180,\"accelerateToSpeed\":1450,\"playerFlightMode\":\"Patrol\"},\"ghostTrail\":{\"enabled\":true,\"mode\":\"SmoothPhantom\",\"phantomCount\":3}}"
    FirebirdAPI.RegisterProfileJson(MyArcaneProj, profileJson)

    ; 3. Зарегистрировать кастомного стража (спавн каждые 2.5 с, радиус 1500)
    FirebirdAPI.RegisterGuardian(MyGuardianBuffMgef, MyFireSpell, MyGuardianBuffSpell, None, None, 2.5, 1500.0)
EndEvent

Function FireAtTarget(Actor akCaster, Actor akVictim)
    ; 4. Запустить управляемый снаряд с принудительной целью и усиленным доворотом
    FirebirdAPI.LaunchGuidedSpell(akCaster, MyFireSpell, akVictim, 260.0, 1600.0, 1)
EndFunction

Function RestoreDefaults()
    FirebirdAPI.ResetSpell(MyFireSpell)
EndFunction
```

> **Примечание:** в `SetSpellEffect` значения `aiArea = -1` и `aiDuration = -1` означают «не изменять текущее значение». Аналогично в `SetExplosionRadius` значение `afDamage < 0` оставляет прежний урон взрыва, а в `LaunchGuidedSpell` значения `< 0` используют параметры профиля.

---

## 7. Декларативный JSON-конструктор (без написания C++)

### 7.1. Пресеты (`presets` + `extends`) и `guardians[]` (`schemaVersion: 2`)

Любой файл в `Data/SKSE/Plugins/Firebird/*.json` теперь поддерживает `schemaVersion: 2` (файлы v1 и без версии остаются на 100% совместимы).

- **`presets`** — словарь именованных базовых шаблонов профилей.
- **`extends`** — имя пресета (строка) или массив имён пресетов (применяются слева направо с глубоким слиянием объектов; пресеты тоже могут наследовать другие пресеты, циклы наследования обнаруживаются и отклоняются).
- **`guardians`** — декларативная регистрация динамических стражей без C++/Papyrus.

```json
{
  "schemaVersion": 2,
  "presets": {
    "BaseSeeker": {
      "casterFilter": "Both",
      "flight": {
        "gravityScale": 0.0,
        "launchDelay": 0.2,
        "searchRadius": 3000.0,
        "turnRateDegPerSec": 140.0,
        "accelerateToSpeed": 1350.0,
        "playerFlightMode": "Patrol",
        "patrolOrbitRadius": 1000.0,
        "guardianOrbitRadius": 450.0,
        "patrolOutdoorHeight": 560.0,
        "patrolIndoorHeight": 160.0,
        "patrolReturnDistance": 1800.0,
        "ignoreCollisionUntilImpact": false,
        "collisionEnableDistance": 140.0
      },
      "avoidance": {
        "enabled": true,
        "havokEnabled": true,
        "navmeshEnabled": true,
        "minGroundClearance": 100.0
      }
    },
    "ArcanePhantom": {
      "extends": "BaseSeeker",
      "ghostTrail": {
        "enabled": true,
        "mode": "SmoothPhantom",
        "phantomCount": 3,
        "startColor": [0.45, 0.25, 1.0, 0.9],
        "endColor": [0.10, 0.02, 0.45, 0.0],
        "startIntensity": 3.2,
        "endIntensity": 0.5
      }
    }
  },
  "projectiles": [
    {
      "projectile": "MyArcaneMod.esp|0x000800",
      "extends": "ArcanePhantom",
      "flight": {
        "turnRateDegPerSec": 210.0
      },
      "nodeAnimations": [
        { "node": "OrbRing", "axis": "Z", "frequencyHz": 2.0 }
      ]
    }
  ],
  "guardians": [
    {
      "enhancementEffect": "MyArcaneMod.esp|0x000900",
      "enhancementSpell": "MyArcaneMod.esp|0x000901",
      "attackSpell": "MyArcaneMod.esp|0x000902",
      "guardianProjectile": null,
      "quotaGlobal": null,
      "spawnInterval": 2.5,
      "enemyRadius": 1600.0,
      "orbitRadius": 380.0,
      "waitingSpeed": 620.0,
      "outdoorHeight": 420.0,
      "indoorHeight": 140.0
    }
  ]
}
```

#### Параметры кружения над игроком и подавления коллизий в `flight` и `guardians[]`

| Поле | Раздел | По умолчанию | Диапазон | Назначение |
|---|---|---|---|---|
| `patrolOrbitRadius` | `flight` | `1000.0` | `[80.0, 5000.0]` | Радиус кружения патрульной птицы вокруг игрока (игровые единицы) |
| `guardianOrbitRadius` | `flight` | `450.0` | `[80.0, 5000.0]` | Базовый радиус кружения стража вокруг заклинателя |
| `patrolOutdoorHeight` | `flight` | `560.0` | `[0.0, 3000.0]` | Высота орбиты над игроком на открытом воздухе |
| `patrolIndoorHeight` | `flight` | `160.0` | `[0.0, 1500.0]` | Высота орбиты над игроком в помещении |
| `patrolReturnDistance` | `flight` | `1800.0` | `[0.0, 15000.0]` | Дистанция прямого возврата к игроку при дальнем облёте (временно отключает обход; `0` = выкл.) |
| `ignoreCollisionUntilImpact` | `flight` | `false` | `bool` | Подавлять столкновения снаряда до непосредственного сближения с захваченной целью |
| `collisionEnableDistance` | `flight` | `140.0` | `[30.0, 1000.0]` | Дистанция до цели, на которой коллизии снова включаются для взрыва/попадания |
| `orbitRadius` | `guardians[]` | `null` (из `flight`) | `[80.0, 5000.0]` | Опциональный радиус кружения для конкретного стража |
| `waitingSpeed` | `guardians[]` | `null` (`650.0`) | `[100.0, 5000.0]` | Опциональная скорость ожидания стража на орбите |
| `outdoorHeight` | `guardians[]` | `null` (из `flight`) | `[0.0, 3000.0]` | Опциональная высота кружения стража на улице |
| `indoorHeight` | `guardians[]` | `null` (из `flight`) | `[0.0, 1500.0]` | Опциональная высота кружения стража в помещении |
| `havokEnabled` | `avoidance` | `true` | `bool` | Включать 3D-лучи Havok (`false` + `navmeshEnabled: true` = чистый режим «только NavMesh» без обращений к `bhkWorld`) |

### 7.2. Декларативные обратимые патчи форм (`Data/SKSE/Plugins/Firebird/patches/*.json`)

Файлы из каталога `Data/SKSE/Plugins/Firebird/patches/*.json` загружаются в алфавитном порядке на `kDataLoaded` (до загрузки профилей, поэтому изменение `MGEF.projectile` автоматически попадает в каталог заклинаний и меню `Firebird / Spells`). Тот же формат принимает `FirebirdApiV1::ApplyPatchJson` и `FirebirdAPI.ApplyPatchJson` (выполняются атомарно: при ошибке все изменения пакета откатываются).

- Ссылки на формы (`target`, `effect`/`mgef`, `projectile`, `explosion`) принимают формат `"Plugin.esp|0xLocalFormID"`, `"0xFullRuntimeFormID"` или целочисленный runtime `FormID`.
- Для полей `projectile` / `explosion` значение `null` явно очищает указатель формы (`nullptr`).
- Операции над эффектами заклинания (`spells[].effects[].op`):
  - `"modify"` — изменить `magnitude`, `area`, `duration`, `cost` у эффекта с индексом `index`;
  - `"add"` — добавить новый эффект `effect` (или алиас `mgef`);
  - `"remove"` — удалить эффект по `index`;
  - `"replaceBase"` — заменить базовый `MGEF` у эффекта с индексом `index` (с опциональным обновлением числовых полей).

```json
{
  "schemaVersion": 1,
  "spells": [
    {
      "target": "Skyrim.esm|0x01C789",
      "costOverride": 35,
      "chargeTime": 0.25,
      "ignoreResistance": false,
      "effects": [
        { "op": "modify", "index": 0, "magnitude": 85.0, "area": 18, "duration": 2 },
        { "op": "add", "effect": "Skyrim.esm|0x0153D3", "magnitude": 0.5, "duration": 1 }
      ]
    }
  ],
  "magicEffects": [
    {
      "target": "FirebirdSpell.esp|0x802",
      "baseCost": 1.2,
      "projectile": "FirebirdSpell.esp|0x800",
      "explosion": null
    }
  ],
  "projectiles": [
    {
      "target": "FirebirdSpell.esp|0x800",
      "speed": 1500.0,
      "range": 9000.0,
      "gravity": 0.0,
      "collisionRadius": 20.0,
      "explosion": "FirebirdSpell.esp|0x801"
    }
  ],
  "explosions": [
    {
      "target": "FirebirdSpell.esp|0x801",
      "radius": 260.0,
      "force": 50.0,
      "damage": 35.0
    }
  ]
}
```

---

## 8. Рекомендуемый рабочий процесс: `BuildSpell.py` + Runtime API

1. **Этап сборки (офлайн, один раз для постоянных форм):**
   - Подготовьте стабильные локальные FormID, модель SSE NIF и описание манифеста; соберите лёгкий ESL с помощью `python tools/BuildSpell.py <manifest.json> <out.zip>` (см. [`docs/SPELL_API.md`](SPELL_API.md)) или в Creation Kit / xEdit.
   - Это гарантирует постоянные `FormID`, корректные ссылки в сейвах Skyrim, книгах заклинаний, перках и leveled lists.
2. **Этап исполнения (в игре, динамически):**
   - Используйте `Data/SKSE/Plugins/Firebird/*.json` (`presets`/`extends`/`guardians[]`) и `patches/*.json` для настройки баланса, эффектов и поведения без перекомпиляции ESP.
   - Из собственного SKSE-плагина (через `FirebirdBuilder.hpp` / `FirebirdAPI.h`) или Papyrus-скрипта (`FirebirdAPI.psc`) динамически меняйте эффекты, стоимость, радиусы, скорость, профили полёта, стражей и запускайте управляемые заклинания в ответ на перки, баффы, состояния боя или события вашего мода.
