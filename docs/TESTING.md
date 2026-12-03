# Тестирование — Firebird

Постоянная стратегия тестирования, команды сборки/проверок, требования к окружению и воспроизводимые ручные тест-кейсы.

## 1. Стратегия тестирования
- **Автоматические инварианты (< 1 с):** `tools/CheckInvariants.py` (запускается в `.\tools\Dev.ps1 check` и `.githooks/pre-commit`) проверяет:
  - изоляцию `src/domain/` от `RE::*`/`SKSE::*`/`REL::*`/`REX::*`/`PCH.h`/`Windows.h`;
  - UTF-8 без BOM, LF/CRLF, чистый ASCII в `.ps1` (архив `archive/` исключён из проверок активного кода);
  - валидность `config/Firebird.ini` и `config/Firebird/*.json`;
  - байтовую синхронность `content/FirebirdSpell.esp` с `tools/BuildEsp.py`, ESL-флаг `0x0200`, `FormVersion = 44`, диапазон ESL FormID `0x800..0xFFF`, синхронность FormID между `BuildEsp.py` и `config/Firebird/FirebirdSpell.json`, а также разбор всех 27 записей (`Firebird*`, `FrostBird*`, `LightningBird*`) через `D:\Games\SkyrimTools\scripts\esp\espscan.py`;
  - целостность всех 3 SSE-мешей ястребов `content/meshes/Firebird/{FirebirdHawk,FrostBirdHawk,LightningBirdHawk}.nif` (SSE-заголовок `user=12/user2=100`, отсутствие LE `NiTriShape`/Havok/`EditorMarker`, наличие всех узлов крыльев и корпуса, а также ожидаемых `BSXFlags` и `AddOnNode`-эмиттеров у `FrostBird` и `LightningBird`);
  - единый `set_version` в `xmake.lua`.
- **Unit tests (нативные C++23 бинарники без Skyrim):**
  - `Firebird.FlightMathTests` — углы/направления Skyrim, ровный фаербольный дефолтный вылет (`launchPitchOffsetDeg = 0.0`, `launchDelay = 0.22`, `turnRateDegPerSec = 125`, `meleeEngageDistance = 260`, `meleeTurnMultiplier = 1.60`) и явный pitch-оффсет в `Launch`, smoothstep-вход в наведение (`homingRamp`), демпфирование малых углов (`< 20°`) вдалеке, прогрессивное монотонное усиление доворота по мере сближения (`1000 -> 450 -> 180 -> 80 u`) + 60 Гц 3D-симуляция перехвата боковой маневрирующей цели без промаха/орбиты (`TestProgressiveProximityHomingCannotMiss`), защита от удара о землю в фазе `Launch` (`allowSteerInLaunch`), таймаут без цели `NoTargetTimeout`, ранний мили-выход `EngageHomingEarly()`, разворот на 180°, разгон до `accelerateToSpeed`, завершение по `maxFlightTime`/`Stopped`, интерполяция шагов `FireTrailTracker`, безлимитный режим `maxDrops == 0` (5000 u / 140 u = 35 капель), `ComputeFireTrailOrigin`, `WingFlapController` (`1.96` Гц) и умный скоринг приоритета целей `ScoreTargetCandidate`.
  - `Firebird.CoverageTests` — политики `SurfacePolicy::Actor` vs `SurfacePolicy::Projectile`, исключение невидимых/декалей/биллбордов/rigid-lit без нормалей, контракт `ObjectFadeOpacity`, цветовой градиент `SampleCoolingGradient`, ритм `GhostCadence`, кадровый бюджет `CloneBudget`, таймер вытеснения пулов `IsPoolIdleExpired`, а также математику `SmoothPhantom` (`Mat3ToQuat`/`QuatToMat3`, shortest-arc `SlerpQuat`, `CoverBound`, `PoseHistory`, `EchoBirthRamp`, `SampleSmoothPhantomLook`).
  - `Firebird.NavigationTests` — прямой полёт при чистом LOS, выбор открытого дверного проёма при стене впереди (15-лучевой веер), анти-осцилляция перед симметричной колонной, набор высоты над низкой стеной, двухфазный **Ground Skim** `ApplyGroundClearance` (отсутствие притягивания вниз сверху до касания подушки, свободное снижение до подушки, квадратичное выравнивание в бреющий полёт `z = 0` с защёлкой `groundSkimLatched = true`, последующее плавное притягивание вниз на спуске без рывка `urgentPullUp`, устойчивость в мёртвой зоне `10 u`, уступка набору высоты к высокой цели и `skyCast`, срочный `urgentPullUp` при броске вниз близко к земле, разрешение пикирования в пределах `diveDistance` при чистом LOS), A* через L-образный коридор, меж-мешевые порталы NavMesh, частичный best-progress fallback, Clairvoyance-воронка `FunnelSmoothCorridor`, приоритет `kPreferred`-коридоров, `AdvanceWaypoint`, `EvaluateVerticalVault` и `EvaluateDubinsOvershoot`.
  - `Firebird.ConfigTests` — парсер и форматтер `FormSpec`, валидный мульти-профильный JSON (все 3 боевых стихийных профиля в `FirebirdSpell.json`: `Firebird` `0x800`, `FrostBird` `0x860`, `LightningBird` `0x870` с `SmoothPhantom`, `hideBaseMesh == false`, `launchDelay == 0.22`, `turnRateDegPerSec == 125.0`, `meleeTurnMultiplier == 1.60`, `avoidanceTurnBoost == 1.45`, `minGroundClearance == 100.0`, `maxDrops == 0`), round-trip сериализация `SerializeProfilesJson` (включая `ghostTrail.hideBaseMesh = true`) и `SerializeGlobalIni`, отклонение невалидных границ/полей/JSON, парсер `Firebird.ini`.
  - `TestProjectileModePublication` в `Firebird.FlightMathTests` проверяет гравитацию у нескольких одновременно активных снарядов, дефолт движка для обычного снаряда, обновление настроек и очистку снимка.
  - `TestNodeRotation` в `Firebird.FlightMathTests` проверяет оборот за заданный период, синусоидальное качание, одинаковую фазу при равном времени полёта и независимость двух запусков. `TestNodeAnimations` в `Firebird.ConfigTests` проверяет сохранение и загрузку двух анимаций, значения по умолчанию и отклонение неверных записей. Тест боевых профилей проверяет совместимость старого JSON.
  - `TestWingFlapReferenceSequence` в `Firebird.FlightMathTests` сравнивает углы, фазу и масштаб амплитуды с эталоном исходного расчёта при взлёте, наборе высоты, вираже и пикировании. В последовательность входят длинный кадр, нулевой шаг и изменение настроек во время полёта.
- **Сборка плагина (`Firebird.dll`):** компиляция SE/AE/VR единой DLL через `xmake` + `CommonLibSSE-NG` с `/W4 /WX` (Release и Diagnostics) и генерацией `compile_commands.json`.
- **Ручные / полевые проверки:** выполняются в Skyrim SE 1.5.97 / AE 1.6.1170 через MO2 и отмечаются пройденными в `docs/STATUS.md` только после фактического прогона и проверки `Firebird.log`.

## 2. Команды сборки, проверок и диагностики
```powershell
# Полный pre-commit gate (инварианты + ESP/3xNIF/FormID/espscan + 4 набора unit-тестов + Firebird.dll + compile_commands.json)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Быстрый цикл unit-тестов (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только быстрые авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Перегенерация / проверка детерминированных ассетов (3 NIF и ESP)
python .\tools\BuildHawkNif.py --check
python .\tools\BuildEsp.py --check

# Сборка диагностической DLL с подробными DEBUG-логами
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics

# Деплой в MO2 (включая 3 hawk NIF и очистку устаревших архивных FrostOwl.*)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy

# Сборка релизного архива (dist/Firebird-0.1.0-Release.zip)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 package
```

## 3. Окружение, переменные и логи
- **Компилятор / сборщик:** MSVC 2022+ (x64), `xmake` 3.0.8+, `Python` 3.10+.
- **CommonLibSSE-NG:** по умолчанию `D:\Games\Issen\CommonLibSSE-NG` (переопределяется переменной `CommonLibSSE_NG` или параметром `-CommonLib`).
- **MO2 деплой:** по умолчанию `D:\Games\stb\[F9] Mod Organizer\mods\Firebird` (переопределяется переменной `FIREBIRD_MO2_MOD` или параметром `-DeployDir`).
- **SkyrimTools:** `D:\Games\SkyrimTools` (`scripts/esp/espscan.py`).
- **Логи SKSE:** `%USERPROFILE%\Documents\My Games\Skyrim Special Edition\SKSE\Firebird.log`.

## 4. Ручные / полевые тест-кейсы
Подготовка к прогону в Skyrim:
1. Выполнить `.\tools\Dev.ps1 deploy` (или `.\tools\Dev.ps1 deploy -Diagnostics` для подробного лога).
2. В MO2 нажать `F5` (обновить VFS), активировать мод `Firebird` и плагин `FirebirdSpell.esp` (ESL-слот `FE xxx`).
3. В игре открыть консоль (`~`) и получить 3 стихийных заклинания:
   - `help Firebird 4` -> `player.addspell <ID_FirebirdSpell>` (`...803`)
   - `help FrostBird 4` -> `player.addspell <ID_FrostBirdSpell>` (`...863`)
   - `help LightningBird 4` -> `player.addspell <ID_LightningBirdSpell>` (`...873`)

| ID | Сценарий | Ожидаемый результат | Связь с требованиями |
|---|---|---|---|
| `TEST-01` | Загрузка игры с `Firebird.dll` и `FirebirdSpell.esp` на SE 1.5.97 / AE 1.6.1170 | В `Firebird.log` зафиксированы `MissileProjectile read-only hooks installed`, `FrameUpdate`/`Shutdown`, `ghost controller hooks`, `registered 4 settings pages in SKSE Menu Framework` (при наличии SMF) и `activated 3 projectile profile(s)` | `MVP-1`, `Этапы 7.3–7.10` |
| `TEST-02` | Каст `Firebird` при наличии врага на средней/дальней дистанции (в радиусе 3000 ед.) | Огненный ястреб вылетает прямо как фаербол (`launchDelay = 0.22s`), затем по плавной кинематографичной дуге (`turnRateDegPerSec = 125°/с` + smoothstep-вход) разворачивается к врагу носом вперёд и взрывается огненным AoE при контакте | `SPEC §4.1`, `Этап 7.8` |
| `TEST-03` | Наблюдение 3D-шлейфа силуэтов крыльев (`SmoothPhantom` и классический `Stepped` GhostTrails) | За летящей птицей скользят плавные фантомы-эхо (по умолчанию `SmoothPhantom`, 3 фантома) или классическая череда силуэтов GhostTrails (`Stepped`, 18/с), остывающие по стихийному градиенту и растворяющиеся без тёмных/выжженных артефактов | `SPEC §4.3`, `Этапы 7.5b, 7.7, 7.9` |
| `TEST-05` | Граничные случаи: стена в упор, небо без врагов, смерть цели в полёте, 5 птиц подряд | Нет крашей, зависших силуэтов, превышения `MaxActiveBirds` и просадок FPS; пулы освобождаются через `IdlePoolSeconds = 15s` | `SPEC §8.4` |
| `TEST-06` | Пауза, загрузка сейва во время полёта птицы, новая игра, выход в главное меню и на рабочий стол | Синхронная очистка всех птиц и пулов силуэтов, 0 утечек и 0 CTD при выходе; в логе `transient resources released before engine shutdown` | `SPEC §5.2, §8.4` |
| `TEST-07` | Наблюдение за анимацией ястреба в полёте, на вираже и при пикировании. Повторить с двумя птицами одновременно, затем изменить частоту взмахов или амплитуду в SKSE Menu Framework | Крылья плавно и синхронно машут с базовой частотой `1.96` Гц, корпус кренится в сторону поворота, при крутом пикировании крылья переходят в планирование, 3D-шлейф фиксирует фазы взмаха. Каждый снаряд сохраняет свою фазу. Смена настройки видна при следующем обновлении позы | `Этапы 7.1, 7.3, 7.12` |
| `TEST-08` | Каст по врагу за колонной/деревом и в соседней комнате за глухой стеной с дверным проёмом | Птица не врезается в стену/колонну даже за триггерами/NPC, плавно срезает углы вейпоинтов по LOS, пролетает через дверной проём по `BSNavmesh` и пикирует в цель | `Этапы 7.2, 7.3` |
| `TEST-09` | Каст без врагов поблизости (в чистое поле / небо) | Если цель не захвачена в течение `3.0` с, снаряд чисто исчезает (`RE::Projectile::Kill()`) без ложного взрыва | `Этап 7.3` |
| `TEST-10` | Каст в упор по врагу в ближнем бою (1–4 м) | В ближнем бою птица сразу включается в наведение, без резкого телепорт-рывка, но уверенно попадает в цель | `Этапы 7.3, 7.8, 7.9` |
| `TEST-14` | Облёт препятствий на открытой местности (камень/стена), в низкой пещере и при резком боковом заходе | На открытой местности птица плавно взмывает над стеной (**Vertical Vault**); под низким потолком не бьётся в свод и обходит сбоку; при цели внутри радиуса разворота пролетает чуть дальше и заходит по широкой чистой дуге (**Dubins Overshoot**) | `Этап 7.5b` |
| `TEST-16` | Бой рядом с мирной дичью (лиса/олень) и группой врагов (один прямо по курсу, второй чуть ближе сбоку/за спиной) | Птица игнорирует близкую неагрессивную лисичку в пользу врага в бою; среди врагов в бою выбирает цель по прямой траектории полёта, не дёргаясь на резкий разворот к боковому врагу | `Этап 7.6` |
| `TEST-17` | Бой в многоуровневом подземелье / форте с коридорами и поворотами на 90° | Через `RE::Pathing` + `BSPathingLocation` + `kPreferred` A* + `FunnelSmoothCorridor` птица плавно огибает углы коридоров с отступом от стен без зигзагов и находит врагов за несколькими поворотами | `Этап 7.6` |
| `TEST-18` | Каст `FrostBird` и `LightningBird` по врагам на открытой местности и в интерьере | `FrostBird`: ледяной ястреб с голубым свечением, ванильным шлейфом мороза (`AddOnNode15/18`), чистым морозным наземным следом (`IceHazard01.nif`) и ледяным взрывом (урон HP + Stamina). `LightningBird`: грозовой ястреб с сине-фиолетовым свечением, искрами (`AddOnNode33/72`), электрическим наземным следом (`ShockWallFX01.nif`) и грозовым взрывом (урон HP + Magicka) | `Этап 7.7` |
| `TEST-19` | Двухфазный Ground Skim: каст горизонтально с возвышенности/моста vs каст с выходом на подушку у земли и последующим спуском со склона | Пока птица не касалась подушки, она летит как фаербол и **не притягивается к земле сверху**; после касания подушки/подъёма у поверхности защёлкивается режим бреющего следования рельефу (`groundSkimLatched`) и при дальнейшем спуске со склона/гребня птица плавно притягивается вниз, удерживая `minGroundClearance` (`100 u`) над землёй | `Этапы 7.8, 7.9` |
| `TEST-20` | Длинный полёт (`Firebird`, `FrostBird`, `LightningBird`) на 15–30+ метров вдоль равнины | Стихийный след непрерывно стелется по земле до самого конца полёта (`maxDrops = 0`), при этом старые участки следа плавно угасают через `3.5` с, а новые продолжают появляться без обрыва | `Этап 7.7` |
| `TEST-21` | Вкладка `Wings & Trails` в SKSE Menu (`F1`) после каста любой из 3 птиц | Меню автоматически выбирает последнюю запущенную птицу; 2 ряда кнопок (`Классический GhostTrails (18/с)`, `Только GhostTrails (без меша)`, `Плавный Smooth (3)`, `Редкий (4/с)`, `Без шлейфа (0)`) и чекбокс `Скрыть базовую модель` мгновенно переключают визуал (в режиме `Только GhostTrails` базовая модель скрыта, видны только светящиеся силуэты); кнопка «Применить шлейф ко всем птицам» синхронизирует режим, `hideBaseMesh`, слоты и частоту для всех 3 птиц с сохранением их стихийных цветов | `Этапы 7.7, 7.9` |
| `TEST-22` | Плавность донаводки издалека + гарантированный перехват движущегося/стрейфящего врага на средней и ближней дистанциях | Издалека птица описывает плавную дугу без резких рывков, а по мере приближения её способность доворачивать прогрессивно нарастает (с плавным притормаживанием на резких виражах), поэтому птица не промахивается и не уходит в орбиту даже вокруг активно бегущей цели | `Этапы 7.8, 7.9` |
| `TEST-23` | Skyrim SE 1.5.97, профиль `SBORKA`, `LightningBird` с `Stepped` и включённым наземным следом. Кастовать подряд с минимальной паузой, чтобы одновременно летело несколько птиц. | Серии кастов проходят без вылета. Сохраняются наведение и наземный след. Если вылет повторился, нужны минидамп первого исключения `0xC0000005` (ProcDump) или `crash-*` и журналы `Firebird.log` / `RunicInfusion.log`. | `Этап 7.10` |
| `TEST-24` | В копии профиля `Firebird` выключить `wingAnimation.enabled`. В `nodeAnimations` добавить `bopWingL05` с `axis: "Y"`, `frequencyHz: 1.0` и без амплитуды, `bopWingR05` с той же осью и частотой и `amplitudeDeg: 35.0`, а также заведомо отсутствующий узел. Сделать два каста по удалённому врагу, затем повторить со вторым режимом шлейфа (`Stepped` / `SmoothPhantom`). После теста восстановить профиль и повторить `TEST-07`. | Одно крыло вращается, второе качается. Траектория и наведение работают, поза отражается в обоих режимах шлейфа, отсутствующий узел пропускается, второй снаряд начинает анимацию со своей нулевой фазы. Восстановленный профиль снова даёт обычные взмахи и крен. | `Этап 7.11` |
