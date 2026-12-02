# Тестирование — Firebird

Постоянная стратегия тестирования, команды сборки/проверок, требования к окружению и воспроизводимые ручные тест-кейсы.

## 1. Стратегия тестирования
- **Автоматические инварианты (< 1 с):** `tools/CheckInvariants.py` (запускается в `.\tools\Dev.ps1 check` и `.githooks/pre-commit`) проверяет изоляцию `src/domain/`, UTF-8 без BOM, LF/CRLF, чистый ASCII в `.ps1`, валидность `config/Firebird.ini` и `config/Firebird/*.json`, а также `set_version` в `xmake.lua`.
- **Unit tests (нативные C++23 бинарники без Skyrim):**
  - `Firebird.FlightMathTests` — углы/направления Skyrim, фаза `Launch` с `launchPitchOffsetDeg`, переход `Launch -> Homing`, ограничение угловой скорости `turnRateDegPerSec`, разворот на 180°, разгон до `accelerateToSpeed`, завершение по `maxFlightTime`/`Stopped`, интерполяция шагов `FireTrailTracker` и лимит `maxDrops`.
  - `Firebird.CoverageTests` — политики `SurfacePolicy::Actor` vs `SurfacePolicy::Projectile`, исключение невидимых/декалей/биллбордов/rigid-lit без нормалей, контракт `ObjectFadeOpacity`, цветовой градиент `SampleCoolingGradient`.
  - `Firebird.ConfigTests` — парсер `FormSpec`, валидный JSON из `SPEC.md`, отклонение невалидных границ/полей/JSON, парсер `Firebird.ini`.
- **Сборка плагина (`Firebird.dll`):** компиляция SE/AE/VR единой DLL через `xmake` + `CommonLibSSE-NG` с `/W4 /WX` и генерацией `compile_commands.json`.
- **Ручные / полевые проверки:** выполняются в Skyrim SE 1.5.97 / AE 1.6.1170 через MO2 и отмечаются пройденными в `docs/STATUS.md` только после фактического прогона и проверки `Firebird.log`.

## 2. Команды сборки, проверок и диагностики
```powershell
# Полный pre-commit gate (инварианты + unit-тесты + сборка Firebird.dll + compile_commands.json)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 check

# Быстрый цикл unit-тестов (~2 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 test

# Только быстрые авто-инварианты (< 1 с)
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 invariants

# Сборка диагностической DLL с подробными DEBUG-логами
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 build -Diagnostics

# Деплой в MO2
powershell -ExecutionPolicy Bypass -File .\tools\Dev.ps1 deploy
```

## 3. Окружение, переменные и логи
- **Компилятор / сборщик:** MSVC 2022+ (x64), `xmake` 3.0.8+, `Python` 3.10+.
- **CommonLibSSE-NG:** по умолчанию `D:\Games\Issen\CommonLibSSE-NG` (переопределяется переменной `CommonLibSSE_NG` или параметром `-CommonLib`).
- **MO2 деплой:** по умолчанию `D:\Games\stb\[F9] Mod Organizer\mods\Firebird` (переопределяется переменной `FIREBIRD_MO2_MOD` или параметром `-DeployDir`).
- **SkyrimTools:** `D:\Games\SkyrimTools` (`scripts/esp/espscan.py` — используется на этапе 5.1).
- **Логи SKSE:** `%USERPROFILE%\Documents\My Games\Skyrim Special Edition\SKSE\Firebird.log`.

## 4. Ручные / полевые тест-кейсы
| ID | Сценарий | Ожидаемый результат | Связь с требованиями |
|---|---|---|---|
| `TEST-01` | Загрузка игры с `Firebird.dll` на SE 1.5.97 / AE 1.6.1170 | Плагин загружается без ошибок, в `Firebird.log` зафиксированы хуки и загруженные профили | `MVP-1` |
| `TEST-02` | Каст «Огненной птицы» при наличии врага в радиусе | Птица взлетает вверх (`launchDelay`), затем плавно разворачивается к ближайшему врагу носом вперёд и взрывается при контакте | `SPEC §4.1, §8.1` |
| `TEST-03` | Полёт птицы над землёй | За птицей тянется ровная огненная полоса `BGSHazard` с шагом `stepDistance`, без рекурсии и без урона по самой птице | `SPEC §4.2, §8.2` |
| `TEST-04` | Наблюдение 3D-шлейфа крыльев | За машущей птицей остаются 5–10 силуэтов в разных фазах взмаха, остывающих от жёлтого к красному и растворяющихся без артефактов | `SPEC §4.3, §8.3` |
| `TEST-05` | Граничные случаи: стена в упор, небо без врагов, смерть цели в полёте, 5 птиц сразу | Нет крашей, зависших силуэтов, превышения `MaxActiveBirds`/`maxDrops` и просадок FPS | `SPEC §8.4` |
| `TEST-06` | Пауза, загрузка сейва во время полёта птицы, новая игра, выход в меню и на рабочий стол | Чистая синхронная очистка всех птиц и пулов силуэтов, 0 утечек и 0 CTD при выходе | `SPEC §5.2, §8.4` |
