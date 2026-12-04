# Firebird

SKSE-плагин для **Skyrim SE 1.5.97 / AE 1.6.1170 / VR 1.4.15** (единая DLL на `CommonLibSSE-NG`, C++23 модули `.ixx`): три стихийных донаводящихся анимированных ястреба (**Firebird** — огонь, **FrostBird** — мороз, **LightningBird** — молнии) с динамическими взмахами крыльев, естественным «фаербольным» полётом и плавной прогрессивной донаводкой (мягкая дуга издалека + анти-промах вблизи), двухфазным бреющим полётом над землёй (**Ground Skim**: фаербольный вылет без верхнего магнита, выравнивающая подушка при сближении с землёй и плавное следование спускам рельефа после выравнивания), умным приоритетом целей (враги в бою + курс полёта), трёхслойным облётом препятствий (**Vertical Vault**, **Dubins Overshoot**, Havok 3D Context Steering и Clairvoyance-навигация по `BSPathing`/`BSNavmesh` с Funnel-сглаживанием), непрерывным стихийным наземным следом с угасанием старых пятен, 3D-шлейфом силуэтов (`SmoothPhantom` по умолчанию, классический `Stepped` GhostTrails, опция «Только GhostTrails» со скрытием базового меша или `Off`) и живыми настройками в SKSE Menu Framework.

Полная спецификация: [`docs/SPEC.md`](docs/SPEC.md).

## Статус проекта

Общий SKSE-плагин и пакет заклинаний Firebird можно установить отдельно. Фабрика v1 собирает внешний мод из описания заклинания и модели. Пример Arc Ring включает навигацию, доворот, запечённую анимацию и шлейф. [Сборка своего заклинания](docs/SPELL_API.md).

MVP (этапы 1–5) и этап 7 (`7.1`–`7.9`: три стихийных анимированных ястреба **Firebird**, **FrostBird** и **LightningBird**, плавные фантомы-эхо **SmoothPhantom** + возвращённый классический режим **GhostTrails** и опция «Только GhostTrails» без базового меша в SKSE Menu Framework с автовыбором последней птицы, плавная донаводка с прогрессивным усилением доворота вблизи против промахов, двухфазный **Ground Skim** с притягиванием к рельефу только после подушки выравнивания, непрерывный наземный след на весь полёт с плавным угасанием старых пятен, математический облёт **Vertical Vault & Dubins Overshoot**, умный приоритет целей по бою и курсу полёта, а также Clairvoyance-навигация в данжах через `BSPathingLocation` + `kPreferred` + Funnel) полностью реализованы и покрыты 4 наборами unit-тестов + авто-инвариантами. Ассеты прототипа совы сохранены в `archive/owl/`. Обновлённый билд задеплоен в MO2 и готов к проверке `TEST-19`, `TEST-21`, `TEST-22`. Подробности см. в [`docs/STATUS.md`](docs/STATUS.md), дорожная карта — в [`docs/PLAN.md`](docs/PLAN.md).

## Установка и тест в Skyrim (MO2)

При быстрых кастах `LightningBird` рабочие потоки Skyrim одновременно меняли очередь наземного следа. Обновление полёта и следов перенесено на главный поток. Результаты проверки см. в [`docs/STATUS.md`](docs/STATUS.md).

1. Выполните деплой в MO2:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy
   ```
   (или установите собранный архив `dist/Firebird-0.1.0-Release.zip`, создаваемый командой `.\tools\Dev.ps1 package`).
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
   ```
4. При установленном **SKSE Menu Framework** нажмите `F1` в игре -> раздел **Firebird** (4 вкладки; меню автоматически выбирает последнюю применённую игроком птицу; на вкладке `Wings & Trails` доступны 1-кликовые пресеты `Классический GhostTrails (18/с)`, `Только GhostTrails (без меша)`, `Плавный Smooth (3)`, `Редкий (4/с)`, `Без шлейфа (0)`, чекбокс `Скрыть базовую модель`, слайдер `Силуэтов в секунду`, кнопка «Применить шлейф ко всем птицам», настройка скорости поворота, высоты скольжения над землёй и сохранение в `FirebirdSpell.json` / `Firebird.ini`).
5. Лог плагина: `%USERPROFILE%\Documents\My Games\Skyrim Special Edition\SKSE\Firebird.log`.

Firebird, FrostBird и LightningBird относятся к Разрушению уровня «Ученик». При обычном касте Skyrim применяет умение и перки кастера. Все три используют ванильный эффект Impact для двойного каста. Стихийные эффекты Intense Flames, Deep Freeze и Disintegrate проверяют перк кастера и здоровье цели. FrostBird также замедляет цель по правилам ванильного Ice Storm.

**Ember Drake** — прототип огненного мини-дракона размером с ястреба. Его собственный цикл анимации управляет корпусом, двумя секциями каждого крыла и двумя суставами хвоста. У модели удлинённая шея, широкие перепончатые крылья, светящиеся глаза и искры в полёте. Заклинание использует наведение, огненный взрыв, наземный след и перки Разрушения Firebird.

## Профиль для нового снаряда

Создайте игровой снаряд типа Missile (`PROJ`), назначьте ему модель NIF и укажите его в используемом заклинанием магическом эффекте (`MGEF`). В MO2 добавьте отдельный JSON в `SKSE/Plugins/Firebird/` с локальным FormID записи `PROJ`. Firebird применит к запущенному снаряду тот же полёт и наведение, которые используют ястребы.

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

Действующие ястребы используют свою фазу и параметры полёта. Углы для `wingAnimation` подготавливаются при загрузке или обновлении профиля, а коэффициенты сглаживания переиспользуются всеми ястребами в текущем кадре.

## Быстрый старт (разработка)

Требования: Windows x64, MSVC 2022+, `xmake` 3.0.8+, `Python` 3.10+, локальный checkout `CommonLibSSE-NG` (`D:\Games\Issen\CommonLibSSE-NG` или переменная `CommonLibSSE_NG`).

```powershell
# Полный pre-commit gate: инварианты (вкл. ESP/4xNIF/FormID/espscan) + 4 набора unit-тестов + Firebird.dll + compile_commands.json
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Только быстрые unit-тесты домена (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Проверка детерминированных ассетов (3 NIF и ESP)
python .\tools\BuildHawkNif.py --check
python .\tools\BuildDrakeNif.py --check
python .\tools\BuildEsp.py --check

# Сборка диагностической версии с подробными DEBUG-логами
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics

# Деплой в MO2 (по умолчанию D:\Games\stb\[F9] Mod Organizer\mods\Firebird)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy

# Сборка релизного архива в dist/
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package
```

## Структура проекта

- `src/domain/` — чистая доменная логика (C++23 модули `Firebird.FlightMath`, `Firebird.Navigation`, `Firebird.Coverage`, `Firebird.Config`) без зависимостей от `RE::*`, `SKSE::*`, `REL::*`, `PCH.h` и `Windows.h`.
- `src/` — инфраструктурный слой SKSE (`PCH.h`, `Logger.ixx`, `Settings.ixx`, `SettingsMenu.ixx`, `Targeting.ixx`, `ObstacleAvoidance.ixx`, `Materials.ixx`, `SilhouettePool.ixx`, `ProjectileRuntime.ixx`, `ProjectileAnimation.ixx`, `ProjectileHooks.ixx`, `Plugin.cpp`).
- `tests/` — нативные C++23 unit-тесты (`FlightMathTests`, `CoverageTests`, `NavigationTests`, `ConfigTests`).
- `config/` — глобальные лимиты `Firebird.ini`, профили ястребов `Firebird/FirebirdSpell.json` и профиль дракона `Firebird/EmberDrake.json`.
- `content/` — детерминированный ESL-плагин `FirebirdSpell.esp` и SSE-меши ястребов и дракона в `meshes/Firebird/`.
- `archive/owl/` — архив прототипа ледяной совы (`BuildOwlNif.py`, `FrostOwl.nif`, `FrostOwl*.dds`), не входящий в активный деплой.
- `tools/` — `Dev.ps1` (единый CLI), генераторы `BuildEsp.py`, `BuildHawkNif.py`, `BuildDrakeNif.py` и `CheckInvariants.py` (авто-инварианты + `.githooks/pre-commit`).
- `docs/` — [`SPEC.md`](docs/SPEC.md), [`PLAN.md`](docs/PLAN.md), [`STATUS.md`](docs/STATUS.md), [`ARCHITECTURE.md`](docs/ARCHITECTURE.md), [`TESTING.md`](docs/TESTING.md), [`JOURNAL.md`](docs/JOURNAL.md).
