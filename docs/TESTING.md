# Тестирование — Firebird

Постоянная стратегия тестирования, команды сборки/проверок, требования к окружению и воспроизводимые ручные тест-кейсы.

## 1. Стратегия тестирования
- **Автоматические инварианты (< 1 с):** `tools/CheckInvariants.py` (запускается в `.\tools\Dev.ps1 check` и `.githooks/pre-commit`) проверяет:
  - изоляцию `src/domain/` от `RE::*`/`SKSE::*`/`REL::*`/`REX::*`/`PCH.h`/`Windows.h`;
  - UTF-8 без BOM, LF/CRLF, чистый ASCII в `.ps1`;
  - валидность `config/Firebird.ini` и `config/Firebird/*.json`;
  - байтовую синхронность `content/FirebirdSpell.esp` с `tools/BuildEsp.py`, ESL-флаг `0x0200`, `FormVersion = 44`, диапазон ESL FormID `0x800..0xFFF`, синхронность FormID между `BuildEsp.py` и `config/Firebird/FirebirdSpell.json`, а также разбор всех 24 записей (`Firebird*` + `FrostOwl*`, включая `*Smooth*`) через `D:\Games\SkyrimTools\scripts\esp\espscan.py`;
  - целостность `content/meshes/Firebird/FirebirdHawk.nif` и `content/meshes/Firebird/FrostOwl.nif` (SSE-заголовок `user=12/user2=100`, отсутствие LE `NiTriShape`/Havok/`EditorMarker`, наличие всех узлов крыльев и корпуса) + валидность автономных 1024×1024 DXT5-текстур `content/textures/Firebird/FrostOwl.dds` и `FrostOwl_n.dds`;
  - единый `set_version` в `xmake.lua`.
- **Unit tests (нативные C++23 бинарники без Skyrim):**
  - `Firebird.FlightMathTests` — углы/направления Skyrim, фаза `Launch` с `launchPitchOffsetDeg`, переход `Launch -> Homing`, таймаут без цели `NoTargetTimeout` (3.0 с, сброс при захвате цели, учёт `hasLockedTargetOverride`), ранний мили-выход `EngageHomingEarly()`, адаптивное усиление разворота и сброс скорости в ближнем бою, разворот на 180°, разгон до `accelerateToSpeed`, завершение по `maxFlightTime`/`Stopped`, интерполяция шагов `FireTrailTracker`, лимит `maxDrops`, смещение `ComputeFireTrailOrigin`, процедурная кинематика крыльев `WingFlapController` (базовая частота `1.96` Гц, планирование, крен корпуса) и умный скоринг приоритета целей `ScoreTargetCandidate` (враг в бою против лисички/неактивного врага, приоритет целей по прямому курсу `forwardDot`, защита ближнего боя).
  - `Firebird.CoverageTests` — политики `SurfacePolicy::Actor` vs `SurfacePolicy::Projectile`, исключение невидимых/декалей/биллбордов/rigid-lit без нормалей, контракт `ObjectFadeOpacity`, цветовой градиент `SampleCoolingGradient`, ритм `GhostCadence`, кадровый бюджет `CloneBudget`, таймер вытеснения пулов `IsPoolIdleExpired`, а также математику `SmoothPhantom` (`Mat3ToQuat`/`QuatToMat3`, shortest-arc `SlerpQuat`, `CoverBound`, `PoseHistory`, `EchoBirthRamp`, `SampleSmoothPhantomLook`).
  - `Firebird.NavigationTests` — прямой полёт при чистом LOS, выбор открытого дверного проёма при стене впереди (15-лучевой веер), анти-осцилляция (гистерезис стороны) перед симметричной колонной, набор высоты над низкой стеной, приоритет высоты `>= 1 м` (`ApplyGroundClearance`) и разрешение пикирования в пределах `diveDistance` при чистом LOS, A* через L-образный коридор, меж-мешевые порталы NavMesh, частичный best-progress fallback при недостижимой цели, ограничение `maxExpandedNodes`, Clairvoyance-воронка `FunnelSmoothCorridor` (прямой проход без зигзагов + сглаживание L-поворота с отступом `wallMargin`), приоритет `kPreferred`-коридоров в `FindNavPath`, продвижение/пропуск точек `AdvanceWaypoint`, потолочный перелёт `EvaluateVerticalVault` (открытое небо vs низкий потолок пещеры) и кинематический `EvaluateDubinsOvershoot` (цель внутри $R_{\min}$ -> пролёт -> чистый доворот).
  - `Firebird.ConfigTests` — парсер и форматтер `FormSpec`, валидный мульти-профильный JSON (все 4 боевых профиля в `FirebirdSpell.json`: `Stepped` + `SmoothPhantom`), round-trip сериализация `SerializeProfilesJson` и `SerializeGlobalIni`, отклонение невалидных границ/полей/JSON, парсер `Firebird.ini`.
- **Сборка плагина (`Firebird.dll`):** компиляция SE/AE/VR единой DLL через `xmake` + `CommonLibSSE-NG` с `/W4 /WX` (Release и Diagnostics) и генерацией `compile_commands.json`.
- **Ручные / полевые проверки:** выполняются в Skyrim SE 1.5.97 / AE 1.6.1170 через MO2 и отмечаются пройденными в `docs/STATUS.md` только после фактического прогона и проверки `Firebird.log`.

## 2. Команды сборки, проверок и диагностики
```powershell
# Полный pre-commit gate (инварианты + ESP/NIF/DDS/FormID/espscan + 4 набора unit-тестов + Firebird.dll + compile_commands.json)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Быстрый цикл unit-тестов (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только быстрые авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Перегенерация / проверка детерминированных ассетов (NIF, DDS и ESP)
python .\tools\BuildHawkNif.py --check
python .\tools\BuildOwlNif.py --check
python .\tools\BuildEsp.py --check

# Сборка диагностической DLL с подробными DEBUG-логами
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics

# Деплой в MO2 (включая meshes/ и textures/)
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
3. В игре открыть консоль (`~`) и получить нужные заклинания:
   - `help Firebird 4` -> `player.addspell <ID_FirebirdSpell>` (`...803`)
   - `help "Frost Owl" 4` -> `player.addspell <ID_FrostOwlSpell>` (`...823`)
   - `help "Firebird (Smooth)" 4` -> `player.addspell <ID_FirebirdSmoothSpell>` (`...843`)
   - `help "Frost Owl (Smooth)" 4` -> `player.addspell <ID_FrostOwlSmoothSpell>` (`...853`)

| ID | Сценарий | Ожидаемый результат | Связь с требованиями |
|---|---|---|---|
| `TEST-01` | Загрузка игры с `Firebird.dll` и `FirebirdSpell.esp` на SE 1.5.97 / AE 1.6.1170 | Плагин загружается без ошибок; в `Firebird.log` зафиксированы `ProjectileHooks`, `FrameUpdate`/`Shutdown`, `ghost controller hooks`, `registered 4 settings pages in SKSE Menu Framework` (при наличии SMF) и `activated 4 projectile profile(s)` | `MVP-1`, `Этапы 7.3–7.5b` |
| `TEST-02` | Каст `FirebirdSpell` при наличии врага на средней/дальней дистанции (в радиусе 3000 ед.) | Ястреб взлетает вверх (`launchDelay = 0.25s`, `launchPitchOffsetDeg = -18°`), затем плавно разворачивается к ближайшему врагу носом вперёд и взрывается при контакте | `SPEC §4.1, §8.1` |
| `TEST-03` | Полёт птицы над землёй (открытая местность и интерьер) | За птицей тянется ровная огненная полоса `FirebirdTrailHazard` (`Magic\FireWallFX01.nif`, 5 с) с шагом `140` ед., без рекурсии и без урона по самой птице | `SPEC §4.2, §8.2` |
| `TEST-04` | Наблюдение 3D-шлейфа силуэтов крыльев | За летящей птицей остаются светящиеся силуэты (интервал `0.055s`, жизнь `0.45s`), остывающие от золотисто-жёлтого к красному и растворяющиеся без тёмных/выжженных артефактов | `SPEC §4.3, §8.3` |
| `TEST-05` | Граничные случаи: стена в упор, небо без врагов, смерть цели в полёте, 5 птиц подряд | Нет крашей, зависших силуэтов, превышения `MaxActiveBirds`/`maxDrops` и просадок FPS; пулы освобождаются через `IdlePoolSeconds = 15s` | `SPEC §8.4` |
| `TEST-06` | Пауза, загрузка сейва во время полёта птицы, новая игра, выход в главное меню и на рабочий стол | Синхронная очистка всех птиц и пулов силуэтов, 0 утечек и 0 CTD при выходе; в логе `transient resources released before engine shutdown` | `SPEC §5.2, §8.4` |
| `TEST-07` | Наблюдение за `FirebirdHawk.nif` в полёте, на вираже и при пикировании | Крылья плавно и синхронно машут с частотой `1.96` Гц (на 30% медленнее прежних `2.8` Гц), корпус кренится в сторону поворота, при крутом пикировании крылья переходят в планирование, 3D-шлейф фиксирует фазы взмаха | `Этапы 7.1, 7.3` |
| `TEST-08` | Каст по врагу за колонной/деревом и в соседней комнате за глухой стеной с дверным проёмом | Птица не врезается в стену/колонну даже за триггерами/NPC, плавно срезает углы вейпоинтов по LOS, пролетает через дверной проём по `BSNavmesh` и пикирует в цель | `Этапы 7.2, 7.3` |
| `TEST-09` | Каст без врагов поблизости (в чистое поле / небо) | Если цель не захвачена в течение `3.0` с, снаряд чисто исчезает (`RE::Projectile::Kill()`) без ложного взрыва | `Этап 7.3` |
| `TEST-10` | Каст в упор по врагу в ближнем бою (1–4 м) и полёт низко над землёй к дальней цели | В ближнем бою птица не перелетает над головой и не кружит вокруг врага, а сразу бьёт в цель; на дистанции `> 260` ед. удерживает высоту не ниже ~1 м (`70` ед.) над землёй и снижается только перед взрывом | `Этап 7.3` |
| `TEST-11` | Открыть SKSE Menu Framework (`F1`) -> раздел `Firebird` | Отображаются 4 страницы на русском (при `EnableCyrillic = true`) или английском; в выпадающем списке доступны все 4 профиля (`Firebird`, `Frost Owl`, `Firebird (Smooth)`, `Frost Owl (Smooth)`); изменение ползунков сразу применяется и сохраняется в `FirebirdSpell.json` / `Firebird.ini` | `Этапы 7.3–7.5b` |
| `TEST-12` | Каст `FrostOwlSpell` (`Frost Owl`) по врагам на дальней, ближней дистанции и за стеной | Летит морозная сова (`FrostOwl.nif`) с голубовато-белым оперением и светящимися глазами, симметрично и плавно машет крыльями (`1.96` Гц), оставляет ледяной голубой 3D-шлейф, морозный шлейф за самой совой (`AddOnNode15`+`AddOnNode18`) и чистую морозную полосу `IceHazard01.nif` (без сосулек) на земле, облетает препятствия, исчезает через 3 с без цели и взрывается ледяным AoE (`ExplosionFrost01.nif`, урон здоровью и выносливости) без CTD | `Этапы 7.4, 7.5a` |
| `TEST-13` | Каст `Firebird (Smooth)` и `Frost Owl (Smooth)` (режим `SmoothPhantom`) | За летящей птицей скользят 3 живых плавных фантома-эхо, повторяющих траекторию и взмахи крыльев без дискретных «ступенек» и строба TAA; после взрыва фантомы мягко долетают в точку удара и растворяются | `Этап 7.5b` |
| `TEST-14` | Облёт препятствий на открытой местности (камень/стена), в низкой пещере и при резком боковом заходе | На открытой местности птица плавно взмывает над стеной (**Vertical Vault**); под низким потолком не бьётся в свод и обходит сбоку; при цели внутри радиуса разворота пролетает чуть дальше и заходит по широкой чистой дуге (**Dubins Overshoot**) | `Этап 7.5b` |
| `TEST-15` | Вкладка `Wings & Trails` в SKSE Menu (`F1`): переключение пресетов `Без шлейфа (0)`, `Smooth (3)`, `Редкий (4/с)`, `Частый (18/с)` и слайдер `Силуэтов в секунду` | В режиме `Без шлейфа (0)` летит чистая птица без единого 3D-силуэта; `Редкий (4/с)` и ползунок `0.5..40 /с` мгновенно меняют плотность силуэтов и синхронно обновляют `Интервал силуэтов (с)`; пресет сохраняется в JSON | `Этап 7.6` |
| `TEST-16` | Бой рядом с мирной дичью (лиса/олень) и группой врагов (один прямо по курсу, второй чуть ближе сбоку/за спиной) | Птица игнорирует близкую неагрессивную лисичку в пользу врага в бою; среди врагов в бою выбирает цель по прямой траектории полёта, не дёргаясь на резкий разворот к боковому врагу | `Этап 7.6` |
| `TEST-17` | Бой в многоуровневом подземелье / форте с коридорами и поворотами на 90° | Через `RE::Pathing` + `BSPathingLocation` + `kPreferred` A* + `FunnelSmoothCorridor` птица плавно огибает углы коридоров с отступом от стен без зигзагов и находит врагов за несколькими поворотами | `Этап 7.6` |
