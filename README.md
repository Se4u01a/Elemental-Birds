# Firebird

SKSE-плагин для **Skyrim SE 1.5.97 / AE 1.6.1170 / VR 1.4.15** (единая DLL на `CommonLibSSE-NG`, C++23 модули `.ixx`): три стихийных донаводящихся анимированных ястреба (**Firebird** — огонь, **FrostBird** — мороз, **LightningBird** — молнии), **Ember Drake**, три стихийных усиления-стража, три стихийных роя бабочек (**Fire Butterflies**, **Frost Butterflies**, **Lightning Butterflies**), живые настройки в SKSE Menu Framework и **публичный Developer API v1** (C-ABI, header-only C++ Builder SDK, Papyrus API и живой обратимый редактор заклинаний).

Полная спецификация: [`docs/SPEC.md`](docs/SPEC.md). Руководство для разработчиков SKSE-плагинов и модмейкеров: [`docs/DEVELOPER_API.md`](docs/DEVELOPER_API.md).

## Статус проекта

Общий SKSE-плагин и пакет заклинаний Firebird можно установить отдельно. Фабрика v1 собирает внешний мод из описания заклинания и модели. Пример Arc Ring включает навигацию, доворот, запечённую анимацию и шлейф. [Сборка своего заклинания](docs/SPELL_API.md).

Пакет Firebird содержит три стихийных ястреба, Ember Drake, три усиления со стражами и три стихийных роя бабочек. Все 26 находок внутреннего ревью кодовой базы ([REVIEW.md](docs/REVIEW.md)) устранены и покрыты регрессионными тестами. Текущее состояние и результаты проверки описаны в [STATUS.md](docs/STATUS.md). [Дорожная карта](docs/PLAN.md) · [Ревью кодовой базы](docs/REVIEW.md)

Огненный ястреб светится золотисто-оранжевым и рассыпает искры за хвостом. В стандартном режиме `SmoothPhantom` три силуэта движутся за каждой птицей по её траектории и затухают после попадания.

## Developer API v1 (для сторонних SKSE-плагинов и Papyrus)

Firebird предоставляет открытый ABI-стабильный API для интеграции без зависимости от внутренностей проекта и без привязки к версии CommonLibSSE:

- **C-ABI v1** ([`include/Firebird/FirebirdAPI.h`](include/Firebird/FirebirdAPI.h)) — экспорт `Firebird_GetApiV1` и SKSE Messaging handshake `FIREBIRD_MSG_REQUEST_API` (`0x46424150`), двоичная раскладка x64 закреплена C11 `_Static_assert`.
- **Header-only C++ Builder SDK** ([`include/Firebird/FirebirdBuilder.hpp`](include/Firebird/FirebirdBuilder.hpp)) — локале-независимые fluent-конструкторы `ProfileBuilder`, `SpellEditorBuilder` (атомарное применение через `ApplyPatchJson`), `GuardianBuilder`, `LaunchBuilder` и `RequestViaMessaging`.
- **Papyrus API** ([`scripts/source/FirebirdAPI.psc`](scripts/source/FirebirdAPI.psc)) — 21 глобальная native-функция с автоматическим маршалингом всех мутаций на главный поток через `SKSE::TaskInterface` и отбрасыванием устаревших задач после сброса сессии.
- **Живое обратимое редактирование форм** (`SPEL`, `MGEF`, `PROJ`, `EXPL`) с атомарным откатом при ошибке, пересчётом враждебности и разделением файловых/сессионных правок + автозагрузка `Data/SKSE/Plugins/Firebird/patches/*.json`, JSON `schemaVersion: 2` (`presets` + `extends`, `guardians[]`), программный запуск управляемых снарядов и отложенная FIFO-шина событий жизненного цикла (`Tracked`, `TargetChanged`, `Finished`).

Полная документация и готовые примеры на C++, Papyrus и JSON: **[`docs/DEVELOPER_API.md`](docs/DEVELOPER_API.md)**.

## Установка и тест в Skyrim (MO2)

1. Выполните деплой в MO2 (существующие пользовательские `Firebird.ini` и `Firebird/*.json` сохраняются по умолчанию; для принудительной перезаписи с резервными копиями `.bak` добавьте `-OverwriteConfigs`):
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy
   ```
   (или установите собранный архив `dist/Firebird-0.2.0-Release.zip`, создаваемый командой `.\tools\Dev.ps1 package`).
2. Активируйте мод `Firebird` и ESL-плагин `FirebirdSpell.esp` в Mod Organizer 2 (при уже открытом MO2 нажмите `F5`).
3. В игре откройте консоль (`~`) и добавьте нужное заклинание:
   ```text
   help Firebird 4
   player.addspell <FormID_FirebirdSpell>

   help FrostBird 4
   player.addspell <FormID_FrostBirdSpell>

   help LightningBird 4
   player.addspell <FormID_LightningBirdSpell>

   help "Ember Drake" 4 SPEL
   player.addspell <FormID_EmberDrakeSpell>

   help "Fire Guardian" 4 SPEL
   help "Frost Guardian" 4 SPEL
   help "Lightning Guardian" 4 SPEL
   player.addspell <FormID_нужного_усиления>

   help "Fire Butterflies" 4 SPEL
   help "Frost Butterflies" 4 SPEL
   help "Lightning Butterflies" 4 SPEL
   player.addspell <FormID_нужного_роя_бабочек>
   ```
4. При установленном **SKSE Menu Framework** нажмите горячую клавишу меню (по умолчанию F1) и откройте **Firebird → Spells**. Выберите заклинание по его игровому имени. Настройте полет, обход препятствий, анимацию или шлейф, затем нажмите **Применить и сохранить**. Сохранение обновляет только выбранный профиль через AST JSON (сохраняя `presets`, `guardians`, `extends` и соседние профили), поддерживает защиту от конфликта версий и работает под MO2 USVFS. Коллизии и шлейф обновляются у уже летящих птиц. Внешние заклинания с загруженным JSON-профилем появляются в списке автоматически. Размер пула силуэтов и общий предел трекинга задаются в `Firebird.ini`.
5. Лог плагина: `%USERPROFILE%\Documents\My Games\Skyrim Special Edition\SKSE\Firebird.log`.

Firebird, FrostBird и LightningBird относятся к Разрушению уровня «Ученик». При обычном касте Skyrim применяет умение и перки кастера. Все три используют ванильный эффект Impact для двойного каста. Стихийные эффекты Intense Flames, Deep Freeze и Disintegrate проверяют перк кастера и здоровье цели. FrostBird также замедляет цель по правилам ванильного Ice Storm.

Три ястреба используют режим «Патруль возле игрока» в Firebird / Spells. Вне боя птица кружит рядом с игроком, пока в своём радиусе не нашла цель. С началом боя она выбирает ближайшего к игроку врага во всей загруженной области, независимо от радиуса профиля. При мирном патруле виден воздушный шлейф, а наземный след появляется на пути к цели.

На открытом воздухе птица держит круг примерно на 8 м выше игрока (`patrolOutdoorHeight = 560`), в помещении используется более низкий круг (`patrolIndoorHeight = 160`). Радиусы кружения (`patrolOrbitRadius`, `guardianOrbitRadius`), высоты орбиты, дистанция прямого возврата при дальнем облёте (`patrolReturnDistance`) и опциональное подавление столкновений до сближения с целью (`ignoreCollisionUntilImpact` / `collisionEnableDistance`) настраиваются для каждого заклинания в **Firebird → Spells**, в JSON (`flight`) и в `FirebirdBuilder.hpp`. При приближении игрока к стене или низкому потолку орбита автоматически адаптируется по связному NavMesh и/или лучам стен и потолка (сдвиг в открытую часть комнаты и разворот по свободной полудуге), а в разделе обхода препятствий можно отдельно отключить 3D-лучи Havok (`avoidance.havokEnabled = false`) и оставить чистую навигацию по NavMesh.

**Fire Guardian**, **Frost Guardian** и **Lightning Guardian** — усиления Разрушения на себя с базовой длительностью 30 секунд. Каждые 3 секунды появляется страж соответствующей стихии. Он кружит возле заклинателя и атакует ближайшего врага в пределах 1200 игровых единиц от заклинателя. В Firebird / Spells каждое усиление открывает профиль полёта и эффектов своего стихийного ястреба.

Игровая переменная `FirebirdBirdLimit` задаёт общий лимит стражей всех стихий и патрульных птиц игрока. По умолчанию он равен 6. Например, `set FirebirdBirdLimit to 4` меняет лимит на 4. При полной квоте такт усиления пропускается, а новый ручной каст патрульной птицы сначала освобождает место старейшей ожидающей. Верхняя граница задана `MaxActiveBirds` в `Firebird.ini`. При отсутствии игровой переменной используется `MaxPlayerPatrols`.

Наземные пятна появляются под пройденным маршрутом птицы, повторяя его повороты и спуски. Каждая стихия оставляет свой эффект на поверхности, где он постепенно угасает.

**Fire Butterflies**, **Frost Butterflies** и **Lightning Butterflies** — заклинания Разрушения уровня «Ученик» за 35 маны. Крылья окрашены в оранжево-красный, ледяной голубой и сине-фиолетовый цвета. У заклинания слышны зарядка, выпуск и взрыв. Полёт и посадка идут без зацикленного звука.

Один каст при свободной квоте призывает 12 медленно порхающих бабочек вокруг игрока. Рой использует отдельную от `FirebirdBirdLimit` квоту. Бабочки поочерёдно садятся на врагов. Третья бабочка одной стихии запускает на этой цели отсчёт в одну секунду до взрыва. Настройки роя и посадки доступны в **Firebird → Spells**, `config/Firebird/Butterflies.json` (`swarm` / `perch`) и `FirebirdBuilder.hpp`.

**Ember Drake** — прототип огненного мини-дракона размером с ястреба. Его собственный цикл анимации управляет корпусом, двумя секциями каждого крыла и двумя суставами хвоста. У модели удлинённая шея, широкие перепончатые крылья, светящиеся глаза и искры в полёте. Для обновления прежней установки нужны вместе `FirebirdSpell.esp`, `EmberDrake.nif` и дорожки в `EmberDrake.json`. Заклинание использует наведение, огненный взрыв, наземный след и перки Разрушения Firebird.

## Профиль для нового снаряда

Создайте игровой снаряд типа Missile (`PROJ`), назначьте ему модель NIF и укажите его в используемом заклинанием магическом эффекте (`MGEF`). В MO2 добавьте отдельный JSON в `SKSE/Plugins/Firebird/` с локальным FormID записи `PROJ`. Firebird применит к запущенному снаряду тот же полёт и наведение, которые используют ястребы. В `schemaVersion: 2` также доступны именованные шаблоны `presets` + `extends`, декларативные `guardians[]` и обратимые патчи форм `SKSE/Plugins/Firebird/patches/*.json` (см. [`docs/DEVELOPER_API.md`](docs/DEVELOPER_API.md)).

```json
{
  "projectiles": [
    {
      "projectile": "MyProjectiles.esp|0x000800",
      "nodeAnimations": [
        { "node": "RotorPivot", "axis": "Z", "frequencyHz": 2.0 },
        { "node": "TailPivot", "axis": "Y", "frequencyHz": 1.5, "amplitudeDeg": 30.0 }
      ]
    }
  ]
}
```

Этот профиль вращает `RotorPivot` и качает `TailPivot` на ±30°. Используйте отдельные дочерние визуальные узлы NIF с нейтральным локальным поворотом. Их имена должны совпадать с именами в профиле. Доступны оси `X`, `Y`, `Z` (по умолчанию `Y`), частота от `0.1` до `20` Гц (по умолчанию `1`) и амплитуда качания от `0` до `180` градусов. Без `amplitudeDeg` узел вращается непрерывно.

Настройки полёта и следов можно взять из [профилей ястребов](config/Firebird/FirebirdSpell.json). Взмахи и крен по-прежнему задаются отдельным блоком `wingAnimation`. Изменения `nodeAnimations` после перезагрузки конфигурации применяются к следующим запускам.

## Быстрый старт (разработка)

Требования: Windows x64, MSVC 2022+, `xmake` 3.0.8+, `Python` 3.10+, локальный checkout `CommonLibSSE-NG` (`D:\Games\Issen\CommonLibSSE-NG` или переменная `CommonLibSSE_NG`).

```powershell
# Полный pre-commit gate: инварианты, unit-тесты, валидатор конфигов, фабрика, сборка DLL, PE-экспорт и compile_commands.json
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Только быстрые unit-тесты домена и SDK (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Проверка детерминированных ассетов (7 NIF, 3 DDS и ESP)
python .\tools\BuildHawkNif.py --check
python .\tools\BuildDrakeNif.py --check
python .\tools\BuildButterflyNif.py --check
python .\tools\BuildEsp.py --check

# Сборка диагностической версии с подробными DEBUG-логами
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics

# Деплой в MO2 (по умолчанию сохраняет существующие пользовательские INI/JSON; -OverwriteConfigs перезаписывает с .bak)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy

# Атомарная сборка релизных архивов в dist/ (с компиляцией FirebirdAPI.pex)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package
```

## Структура проекта

- `include/Firebird/` — публичный SDK для сторонних SKSE-плагинов: чистый C-ABI заголовок `FirebirdAPI.h` и header-only C++ Builder SDK `FirebirdBuilder.hpp`.
- `scripts/source/` — публичный Papyrus API `FirebirdAPI.psc`.
- `src/domain/` — чистая доменная логика (C++23 модули `Firebird.Json`, `Firebird.EventBus`, `Firebird.FlightMath`, `Firebird.Swarm`, `Firebird.Guardian`, `Firebird.Navigation`, `Firebird.Coverage`, `Firebird.Config`, `Firebird.SpellPatch`, `Firebird.SpellMenu`, `Firebird.ProjectileModes`) без зависимостей от `RE::*`, `SKSE::*`, `REL::*`, `PCH.h` и `Windows.h`.
- `src/` — инфраструктурный слой SKSE (`PCH.h`, `ProfileFile.h`, `Logger.ixx`, `SpellEditor.ixx`, `Settings.ixx`, `SettingsMenu.ixx`, `Targeting.ixx`, `ObstacleAvoidance.ixx`, `Materials.ixx`, `SilhouettePool.ixx`, `ProjectileRuntime.ixx`, `GuardianRuntime.ixx`, `ProjectileAnimation.ixx`, `ProjectileHooks.ixx`, `PluginApi.ixx`, `PapyrusApi.ixx`, `Plugin.cpp`).
- `tests/` — нативные C/C++ unit-тесты (`FlightMathTests`, `CoverageTests`, `NavigationTests`, `ConfigTests`, `ApiHeaderTests`, `ApiC11Test.c`) и тесты фабрики (`SpellFactoryTests.py`).
- `config/` — глобальные лимиты `Firebird.ini`, профили ястребов `Firebird/FirebirdSpell.json`, профиль дракона `Firebird/EmberDrake.json` и профили роёв бабочек `Firebird/Butterflies.json`.
- `content/` — детерминированный ESL-плагин `FirebirdSpell.esp`, SSE-меши ястребов, дракона и бабочек в `meshes/Firebird/` и стихийные текстуры бабочек в `textures/Firebird/`.
- `archive/owl/` — архив прототипа ледяной совы (`BuildOwlNif.py`, `FrostOwl.nif`, `FrostOwl*.dds`), не входящий в активный деплой.
- `tools/` — `Dev.ps1` (единый CLI), генераторы `BuildEsp.py`, `BuildHawkNif.py`, `BuildDrakeNif.py`, `BuildButterflyNif.py`, `BuildSpell.py`, `SplitPackage.py`, `ValidateProfile.cpp` и `CheckInvariants.py` (авто-инварианты + `.githooks/pre-commit`).
- `docs/` — [`DEVELOPER_API.md`](docs/DEVELOPER_API.md), [`SPELL_API.md`](docs/SPELL_API.md), [`SPEC.md`](docs/SPEC.md), [`PLAN.md`](docs/PLAN.md), [`STATUS.md`](docs/STATUS.md), [`ARCHITECTURE.md`](docs/ARCHITECTURE.md), [`TESTING.md`](docs/TESTING.md), [`JOURNAL.md`](docs/JOURNAL.md), [`REVIEW.md`](docs/REVIEW.md).
