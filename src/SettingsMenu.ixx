module;

#include "PCH.h"
#include <Windows.h>
#include <atomic>

export module Firebird.SettingsMenu;
import Firebird.Config;
import Firebird.Coverage;
import Firebird.FlightMath;
import Firebird.Navigation;
import Firebird.Settings;
import Firebird.SpellMenu;
import Firebird.Swarm;

export namespace Firebird::SettingsMenu
{
  namespace detail
  {
    struct ImVec2
    {
      float x{ 0.0f };
      float y{ 0.0f };
    };

    using RenderFn = void(__stdcall*)();

    struct SmfApi
    {
      void (*AddSectionItem)(const char*, RenderFn){ nullptr };
      void (*SeparatorText)(const char*){ nullptr };
      void (*TextUnformatted)(const char*, const char*){ nullptr };
      bool (*Checkbox)(const char*, bool*){ nullptr };
      bool (*SliderFloat)(const char*, float*, float, float, const char*, int){ nullptr };
      bool (*SliderInt)(const char*, int*, int, int, const char*, int){ nullptr };
      bool (*ColorEdit4)(const char*, float[4], int){ nullptr };
      bool (*Combo)(const char*, int*, const char* const[], int, int){ nullptr };
      bool (*Button)(const char*, const ImVec2){ nullptr };
      void (*SameLine)(float, float){ nullptr };
      void (*Spacing)(){ nullptr };
      void (*BeginDisabled)(bool){ nullptr };
      void (*EndDisabled)(){ nullptr };
      bool (*IsItemHovered)(int){ nullptr };
      bool (*BeginTooltip)(){ nullptr };
      void (*EndTooltip)(){ nullptr };
      bool (*CollapsingHeader)(const char*, int){ nullptr };
      void (*PushID)(const char*){ nullptr };
      void (*PopID)(){ nullptr };
      void (*PushTextWrapPos)(float){ nullptr };
      void (*PopTextWrapPos)(){ nullptr };
      void (*SetNextItemWidth)(float){ nullptr };
      void* (*GetFont)(){ nullptr };
      const void* (*FindGlyphNoFallback)(void*, std::uint16_t){ nullptr };

      [[nodiscard]] bool Ready() const noexcept
      {
        return AddSectionItem && SeparatorText && TextUnformatted &&
               Checkbox && SliderFloat && SliderInt && ColorEdit4 && Combo &&
               Button && SameLine && Spacing && BeginDisabled && EndDisabled &&
               IsItemHovered && BeginTooltip && EndTooltip && CollapsingHeader &&
               PushID && PopID && PushTextWrapPos && PopTextWrapPos && SetNextItemWidth;
      }
    };

    template <class Fn>
    inline bool BindProc(HMODULE mod, const char* name, Fn& out) noexcept
    {
      out = reinterpret_cast<Fn>(::GetProcAddress(mod, name));
      return out != nullptr;
    }

    enum class Request { Idle, Saving, Saved, SaveFailed, SaveConflict, Reloading };

    struct MenuState
    {
      SmfApi api{};
      std::atomic<SettingsStore*> settings{ nullptr };
      std::atomic<Request> request{ Request::Idle };

      SettingsSnapshot draft{};
      int selectedSpell{ 0 };
      bool draftInitialized{ false };
      bool dirty{ false };
      bool conflictDetected{ false };
      bool pendingOwnSave{ false };
      bool registered{ false };
    };

    inline MenuState g_menu{};

    inline void SyncDraft(const SettingsStore& settings)
    {
      const auto currentRev = settings.Revision();
      if (g_menu.draftInitialized && g_menu.draft.revision == currentRev) {
        return;
      }
      if (g_menu.draftInitialized && g_menu.dirty) {
        g_menu.conflictDetected = true;
        return;
      }

      std::optional<SpellMenu::Entry> selected;
      if (!g_menu.draft.spells.empty()) {
        selected = g_menu.draft.spells[static_cast<std::size_t>(g_menu.selectedSpell)];
      }
      g_menu.draft = settings.Snapshot();
      g_menu.draftInitialized = true;
      g_menu.dirty = false;
      g_menu.conflictDetected = false;
      g_menu.selectedSpell = 0;
      if (selected) {
        const auto match = std::ranges::find_if(g_menu.draft.spells, [&](const SpellMenu::Entry& entry) {
          return entry.spellFormId == selected->spellFormId && entry.projectileFormId == selected->projectileFormId;
        });
        if (match != g_menu.draft.spells.end()) {
          g_menu.selectedSpell = static_cast<int>(match - g_menu.draft.spells.begin());
        }
      }
    }

    inline bool HasCyrillicFont() noexcept
    {
      if (!g_menu.api.GetFont || !g_menu.api.FindGlyphNoFallback) {
        return false;
      }
      if (void* font = g_menu.api.GetFont()) {
        return g_menu.api.FindGlyphNoFallback(font, 0x0410u) != nullptr;  // Cyrillic 'А'
      }
      return false;
    }

    inline const char* Loc(bool ru, const char* ruText, const char* enText) noexcept
    {
      return ru ? ruText : enText;
    }

    inline void TextLine(const char* text) noexcept
    {
      g_menu.api.TextUnformatted(text, nullptr);
    }

    inline void Tooltip(bool ru, const char* ruText, const char* enText) noexcept
    {
      if (!g_menu.api.IsItemHovered(0)) {
        return;
      }
      if (g_menu.api.BeginTooltip()) {
        g_menu.api.PushTextWrapPos(420.0f);
        g_menu.api.TextUnformatted(Loc(ru, ruText, enText), nullptr);
        g_menu.api.PopTextWrapPos();
        g_menu.api.EndTooltip();
      }
    }

    inline void DrawSliderFloat(
      bool        ru,
      const char* ruLabel,
      const char* enLabel,
      const char* ruTip,
      const char* enTip,
      float&      value,
      float       minVal,
      float       maxVal,
      const char* fmt,
      bool&       changed) noexcept
    {
      g_menu.api.SetNextItemWidth(280.0f);
      if (g_menu.api.SliderFloat(Loc(ru, ruLabel, enLabel), &value, minVal, maxVal, fmt, 0)) {
        changed = true;
      }
      Tooltip(ru, ruTip, enTip);
    }

    inline void DrawSliderUint(
      bool           ru,
      const char*    ruLabel,
      const char*    enLabel,
      const char*    ruTip,
      const char*    enTip,
      std::uint32_t& value,
      int            minVal,
      int            maxVal,
      bool&          changed) noexcept
    {
      int v = static_cast<int>(value);
      g_menu.api.SetNextItemWidth(280.0f);
      if (g_menu.api.SliderInt(Loc(ru, ruLabel, enLabel), &v, minVal, maxVal, "%d", 0)) {
        value = static_cast<std::uint32_t>(std::clamp(v, minVal, maxVal));
        changed = true;
      }
      Tooltip(ru, ruTip, enTip);
    }

    inline void DrawFlight(bool ru, Config::ProjectileProfile& cfg, bool& changed)
    {
      g_menu.api.SeparatorText(Loc(ru, "Выбор цели и кастер", "Targeting & Caster"));
      {
        const char* casterItemsRu[] = { "Все (Игрок и NPC)", "Только игрок", "Только NPC" };
        const char* casterItemsEn[] = { "Both (Player & NPC)", "Player Only", "NPC Only" };
        int casterIdx = static_cast<int>(cfg.casterFilter);
        g_menu.api.SetNextItemWidth(280.0f);
        if (g_menu.api.Combo(
              Loc(ru, "Чьи снаряды отслеживать##cf", "Caster Filter##cf"),
              &casterIdx,
              ru ? casterItemsRu : casterItemsEn,
              3,
              -1)) {
          cfg.casterFilter = static_cast<Config::CasterFilter>(std::clamp(casterIdx, 0, 2));
          changed = true;
        }
        Tooltip(
          ru,
          "Определяет, для чьих выстрелов активируется логика Firebird.",
          "Controls whose casts activate Firebird homing and trails.");
      }

      {
        const char* modeItemsRu[] = { "Ближайший враг", "Ближайший актер" };
        const char* modeItemsEn[] = { "Nearest Hostile", "Nearest Actor" };
        int modeIdx = static_cast<int>(cfg.targetMode);
        g_menu.api.SetNextItemWidth(280.0f);
        if (g_menu.api.Combo(
              Loc(ru, "Режим захвата цели##tm", "Target Mode##tm"),
              &modeIdx,
              ru ? modeItemsRu : modeItemsEn,
              2,
              -1)) {
          cfg.targetMode = static_cast<Config::TargetMode>(std::clamp(modeIdx, 0, 1));
          changed = true;
        }
        Tooltip(
          ru,
          "Ближайший враг — приоритет врагам в бою и по курсу полета; Ближайший актер — любой живой актер рядом.",
          "Nearest Hostile prioritizes in-combat enemies along flight cone; Nearest Actor targets any living actor.");
      }

      DrawSliderFloat(
        ru,
        "Радиус поиска цели (u)##searchRadius",
        "Target Search Radius (u)##searchRadius",
        "Дальность обычного поиска от снаряда в единицах Skyrim (70 u ~= 1 м).",
        "Range for ordinary projectile-centered searches in Skyrim units (70 u ~= 1 m).",
        cfg.flight.searchRadius,
        50.0f,
        20000.0f,
        "%.0f",
        changed);

      {
        const char* modeItemsRu[] = { "По таймеру", "Продолжать в бою", "Патруль возле игрока" };
        const char* modeItemsEn[] = { "Timed", "Continue in Combat", "Patrol Around Player" };
        int modeIdx = static_cast<int>(cfg.flight.playerFlightMode);
        g_menu.api.SetNextItemWidth(280.0f);
        if (g_menu.api.Combo(
              Loc(ru, "Полет снаряда игрока##playerFlightMode", "Player Projectile Flight##playerFlightMode"),
              &modeIdx,
              ru ? modeItemsRu : modeItemsEn,
              3,
              -1)) {
          cfg.flight.playerFlightMode = static_cast<Flight::PlayerFlightMode>(std::clamp(modeIdx, 0, 2));
          changed = true;
        }
        Tooltip(
          ru,
          "Патруль позволяет ждать возле игрока вне боя. В обоих режимах длительного полета снаряд в бою атакует ближайшего к игроку врага в загруженной области.",
          "Patrol allows the projectile to wait around the player outside combat. In both extended modes, it attacks the nearest hostile to the player in the loaded area during combat.");
      }

      DrawSliderFloat(
        ru,
        "Исчезновение без цели (с)##noTargetTimeout",
        "No-Target Vanish Timeout (s)##noTargetTimeout",
        "Если цель не захвачена в течение этого времени, снаряд чисто исчезает. 0 = отключить.",
        "Projectile vanishes cleanly if no target is locked for this duration. 0 = disabled.",
        cfg.flight.noTargetTimeout,
        0.0f,
        60.0f,
        "%.2f s",
        changed);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Динамика полета", "Flight Dynamics"));

      DrawSliderFloat(
        ru,
        "Скорость поворота (град/с)##turnRate",
        "Turn Rate (deg/s)##turnRate",
        "Базовая угловая скорость разворота снаряда к цели.",
        "Base angular turning speed toward the locked target.",
        cfg.flight.turnRateDegPerSec,
        0.0f,
        1440.0f,
        "%.0f deg/s",
        changed);

      DrawSliderFloat(
        ru,
        "Крейсерская скорость (u/с)##accelSpeed",
        "Cruise Speed (u/s)##accelSpeed",
        "Целевая скорость разгона снаряда в фазе наведения.",
        "Target homing flight speed.",
        cfg.flight.accelerateToSpeed,
        0.0f,
        10000.0f,
        "%.0f u/s",
        changed);

      DrawSliderFloat(
        ru,
        "Задержка старта наведения (с)##launchDelay",
        "Launch Delay (s)##launchDelay",
        "Время начального разгона перед включением наведения (пропускается в ближнем бою).",
        "Initial glide duration before homing engages (bypassed in melee range).",
        cfg.flight.launchDelay,
        0.0f,
        10.0f,
        "%.2f s",
        changed);

      DrawSliderFloat(
        ru,
        "Угол наклона при пуске (град)##launchPitch",
        "Launch Pitch Offset (deg)##launchPitch",
        "0 — ровный полет без самопроизвольного набора высоты; отрицательные значения поднимают нос вверх.",
        "0 = level flight with no automatic climb; negative values pitch upward on launch.",
        cfg.flight.launchPitchOffsetDeg,
        -85.0f,
        85.0f,
        "%.1f deg",
        changed);

      DrawSliderFloat(
        ru,
        "Множитель гравитации##gravScale",
        "Gravity Scale##gravScale",
        "0.0 — полностью ровный полет без падения вниз.",
        "0.0 = weightless flight without gravity drop.",
        cfg.flight.gravityScale,
        0.0f,
        10.0f,
        "%.2f",
        changed);

      DrawSliderFloat(
        ru,
        "Макс. время полета (с)##maxFlight",
        "Max Flight Time (s)##maxFlight",
        "Максимальное время жизни снаряда до принудительного завершения.",
        "Maximum lifetime before the projectile expires.",
        cfg.flight.maxFlightTime,
        0.1f,
        60.0f,
        "%.1f s",
        changed);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Ближний бой (мили)", "Melee / Close-Range Tuning"));

      DrawSliderFloat(
        ru,
        "Дистанция ближнего боя (u)##meleeDist",
        "Melee Engage Distance (u)##meleeDist",
        "Ближе этой дистанции снаряд сразу переходит в наведение и усиливает маневренность.",
        "Within this distance, engages homing immediately and boosts agility.",
        cfg.flight.meleeEngageDistance,
        0.0f,
        1500.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Множитель поворота при сближении##meleeTurn",
        "Close-Range Turn Multiplier##meleeTurn",
        "Усиливает доворот по мере приближения к цели.",
        "Increases the turn rate as the projectile approaches its target.",
        cfg.flight.meleeTurnMultiplier,
        1.0f,
        6.0f,
        "%.2fx",
        changed);

      DrawSliderFloat(
        ru,
        "Мин. скорость виража в мили##meleeSpeed",
        "Melee Min Cornering Speed##meleeSpeed",
        "При резком развороте рядом с целью скорость временно снижается до этого порога.",
        "Temporarily trims off-axis speed down toward this floor during tight close-range turns.",
        cfg.flight.meleeMinSpeed,
        100.0f,
        5000.0f,
        "%.0f u/s",
        changed);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Кружение над игроком и коллизии", "Orbit Around Player & Collisions"));

      DrawSliderFloat(
        ru,
        "Радиус кружения патруля (u)##patrolOrbit",
        "Patrol Orbit Radius (u)##patrolOrbit",
        "Радиус круга над игроком для обычных птиц в режиме патруля (70 u ~= 1 м).",
        "Orbit radius above the player for standard Patrol projectiles (70 u ~= 1 m).",
        cfg.flight.patrolOrbitRadius,
        80.0f,
        5000.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Радиус кружения стража (u)##guardianOrbit",
        "Guardian Orbit Radius (u)##guardianOrbit",
        "Радиус круга над заклинателем для птиц-стражей, пока они ждут цель.",
        "Orbit radius around the caster for Guardian birds while waiting for an enemy.",
        cfg.flight.guardianOrbitRadius,
        80.0f,
        5000.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Высота кружения на улице (u)##patrolOutdoorH",
        "Outdoor Orbit Height (u)##patrolOutdoorH",
        "Высота кружения над ногами игрока на открытой местности.",
        "Orbit altitude above the player's feet in exterior cells.",
        cfg.flight.patrolOutdoorHeight,
        0.0f,
        3000.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Высота кружения в помещении (u)##patrolIndoorH",
        "Indoor Orbit Height (u)##patrolIndoorH",
        "Высота кружения над ногами игрока в интерьерах и подземельях.",
        "Orbit altitude above the player's feet in interior cells.",
        cfg.flight.patrolIndoorHeight,
        0.0f,
        1500.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Дистанция прямого возврата к игроку (u)##patrolRetDist",
        "Direct Return-to-Player Distance (u)##patrolRetDist",
        "Если при облете препятствий в патруле птица улетает дальше этой дистанции от игрока, обход временно отключается и она летит по прямой обратно к игроку (0 = выкл.).",
        "If a patrolling bird drifts farther than this distance while avoiding obstacles, avoidance yields and it flies straight back to the player (0 = disabled).",
        cfg.flight.patrolReturnDistance,
        0.0f,
        15000.0f,
        "%.0f u",
        changed);

      if (g_menu.api.Checkbox(
            Loc(ru, "Отключить коллизии до подлета к цели##ignoreCol", "Disable Collisions Until Near Target##ignoreCol"),
            &cfg.flight.ignoreCollisionUntilImpact)) {
        changed = true;
      }
      Tooltip(
        ru,
        "Птица не взрывается при касании стен, деревьев и земли во время патруля и подлета; коллизии включаются только перед самой целью.",
        "Prevents premature explosions against walls, trees, and terrain during patrol and approach; re-enables collisions right before impact with the locked target.");

      g_menu.api.BeginDisabled(!cfg.flight.ignoreCollisionUntilImpact);
      DrawSliderFloat(
        ru,
        "Дистанция включения коллизий (u)##colEnableDist",
        "Collision Enable Distance (u)##colEnableDist",
        "На этой дистанции до захваченной цели коллизии включаются обратно для штатного попадания и взрыва.",
        "Distance to the locked target at which collisions are re-enabled for impact and explosion.",
        cfg.flight.collisionEnableDistance,
        30.0f,
        1000.0f,
        "%.0f u",
        changed);
      g_menu.api.EndDisabled();
    }

    inline void DrawSwarmAndPerch(bool ru, Config::ProjectileProfile& cfg, bool& changed)
    {
      g_menu.api.SeparatorText(Loc(ru, "Рой (количество за каст)", "Swarm (Count Per Cast)"));

      DrawSliderUint(
        ru,
        "Снарядов за 1 каст##swarmCount",
        "Projectiles Per Cast##swarmCount",
        "Сколько бабочек/снарядов выпускается веером за один каст (1 = обычный одиночный выстрел).",
        "How many butterflies/projectiles fan out from a single cast (1 = standard single projectile).",
        cfg.swarm.count,
        static_cast<int>(Swarm::kMinSwarmCount),
        static_cast<int>(Swarm::kMaxSwarmCount),
        changed);

      g_menu.api.BeginDisabled(cfg.swarm.count <= Swarm::kMinSwarmCount);
      DrawSliderFloat(
        ru,
        "Угол веера роя (град)##swarmYaw",
        "Swarm Fan Spread (deg)##swarmYaw",
        "Горизонтальный разброс при пуске роя (300..360 град = круговое облако вокруг кастера).",
        "Horizontal spread when launching a swarm (300..360 deg = full 360 surround cloud around caster).",
        cfg.swarm.spreadYawDeg,
        0.0f,
        Swarm::kMaxSpreadYawDeg,
        "%.0f deg",
        changed);
      g_menu.api.EndDisabled();

      DrawSliderFloat(
        ru,
        "Амплитуда хаотичного порхания (u)##swarmFlutterAmp",
        "Chaotic Flutter Amplitude (u)##swarmFlutterAmp",
        "Боковое и вертикальное виляние бабочек в полете (плавно затихает перед самой посадкой на цель; 0 = выкл.).",
        "3D lateral and vertical butterfly weave during flight (tapers smoothly to zero right before perching; 0 = off).",
        cfg.swarm.flutterAmplitude,
        0.0f,
        300.0f,
        "%.0f u",
        changed);

      g_menu.api.BeginDisabled(cfg.swarm.flutterAmplitude <= 0.01f);
      DrawSliderFloat(
        ru,
        "Частота порхания (Гц)##swarmFlutterHz",
        "Chaotic Flutter Frequency (Hz)##swarmFlutterHz",
        "Как быстро бабочки меняют направление виляния в полете.",
        "How rapidly butterflies weave and bob during approach.",
        cfg.swarm.flutterFrequencyHz,
        0.2f,
        6.0f,
        "%.2f Hz",
        changed);
      g_menu.api.EndDisabled();

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Посадка на врага и детонация", "Perch on Enemy & Detonation"));

      if (g_menu.api.Checkbox(
            Loc(ru, "Садиться на врага и взрываться группой##perchEn", "Perch on Enemy & Group Detonate##perchEn"),
            &cfg.perch.params.enabled)) {
        changed = true;
      }
      Tooltip(
        ru,
        "Вместо мгновенного взрыва снаряд садится на врага; когда на одной цели соберется нужное число снарядов этой стихии, через заданную задержку происходит взрыв.",
        "Instead of exploding on impact, projectiles perch on the target; once enough projectiles of the same element perch on one enemy, they detonate after the countdown.");

      g_menu.api.BeginDisabled(!cfg.perch.params.enabled);
      DrawSliderUint(
        ru,
        "Порог посадки для взрыва (шт)##perchCount",
        "Perch Threshold for Detonation##perchCount",
        "Сколько бабочек одной стихии должно сесть на врага для запуска таймера взрыва.",
        "Number of perched projectiles of the same element required to arm the detonation countdown.",
        cfg.perch.params.detonateCount,
        1,
        32,
        changed);

      DrawSliderFloat(
        ru,
        "Задержка до взрыва (с)##perchDelay",
        "Detonation Delay (s)##perchDelay",
        "Время после накопления порога до взрыва (по умолчанию 1.0 с).",
        "Countdown duration after reaching threshold before detonation (default 1.0 s).",
        cfg.perch.params.detonateDelay,
        0.0f,
        10.0f,
        "%.2f s",
        changed);

      DrawSliderFloat(
        ru,
        "Дистанция посадки на врага (u)##perchAttach",
        "Perch Attach Distance (u)##perchAttach",
        "На какой дистанции до врага бабочка садится на его тело.",
        "Distance to the target at which the projectile transitions to perched state.",
        cfg.perch.params.attachDistance,
        16.0f,
        240.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Радиус урона взрыва (u)##perchRadius",
        "Detonation Blast Radius (u)##perchRadius",
        "Радиус поражения заклинанием детонации вокруг цели (70 u ~= 1 м).",
        "Damage radius around the target when perched swarm detonates (70 u ~= 1 m).",
        cfg.perch.params.detonateRadius,
        32.0f,
        1024.0f,
        "%.0f u",
        changed);
      g_menu.api.EndDisabled();
    }

    inline void DrawAvoidance(bool ru, Navigation::AvoidanceParams& a, bool& changed)
    {
      if (g_menu.api.Checkbox(
            Loc(ru, "Включить обход препятствий и контроль высоты##avoidEn", "Enable Obstacle Avoidance & Altitude##avoidEn"),
            &a.enabled)) {
        changed = true;
      }
      Tooltip(
        ru,
        "Включает 3D-сканирование препятствий Havok, проходы по NavMesh и удержание заданной высоты полета.",
        "Enables 3D Havok obstacle steering, NavMesh corridor routing, and cruise altitude control.");

      g_menu.api.BeginDisabled(!a.enabled);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Финальное сближение", "Terminal Approach"));

      DrawSliderFloat(
        ru,
        "Дистанция пикирования на взрыв (u)##diveDist",
        "Terminal Dive Distance (u)##diveDist",
        "Когда цель ближе этой дистанции, ограничение высоты и обход снимаются для точного удара (работает и в режиме только NavMesh).",
        "When target is closer than this, altitude hold and avoidance release for direct impact (also active in NavMesh-only mode).",
        a.diveDistance,
        60.0f,
        800.0f,
        "%.0f u",
        changed);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "3D-сканирование препятствий (Havok)", "3D Obstacle Steering (Havok)"));

      if (g_menu.api.Checkbox(
            Loc(ru, "Использовать 3D-лучи Havok##havokEn", "Enable 3D Havok Obstacle Raycasts##havokEn"),
            &a.havokEnabled)) {
        changed = true;
      }
      Tooltip(
        ru,
        "Отключите этот флажок, чтобы полностью убрать лучи Havok и оставить чистый поиск пути по NavMesh (если включен NavMesh ниже).",
        "Disable this to turn off all Havok obstacle raycasts and use pure NavMesh pathing only (with NavMesh enabled below).");

      g_menu.api.BeginDisabled(!a.havokEnabled);

      DrawSliderFloat(
        ru,
        "Высота бреющего полета над землей (u)##minGround",
        "Ground-Skim Height (u)##minGround",
        "Вначале снаряд летит как обычный фаербол без магнита; после срабатывания подушки выравнивания у земли включается плавное притягивание к рельефу на этом уровне (70 u ~= 1 м).",
        "Starts like a normal fireball with zero top-down pull; after the leveling cushion engages near terrain, smoothly hugs downhill and uphill slopes at this height (70 u ~= 1 m).",
        a.minGroundClearance,
        0.0f,
        350.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Дальность лучей сканирования (u)##probeDist",
        "Probe Distance (u)##probeDist",
        "Базовая дистанция обнаружения стен, колонн и дверных проемов впереди.",
        "Base look-ahead distance for walls, pillars, and doorways.",
        a.probeDistance,
        120.0f,
        1500.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Запас ширины крыльев (u)##clearRad",
        "Clearance Radius (u)##clearRad",
        "Безопасный отступ от стен и косяков.",
        "Safety buffer distance from walls and doorframes.",
        a.clearanceRadius,
        16.0f,
        180.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Интервал сканирования (с)##probeInt",
        "Probe Interval (s)##probeInt",
        "Как часто обновляются 3D-лучи обхода препятствий (меньше = быстрее реакция).",
        "How frequently 3D obstacle probes refresh (lower = faster reaction).",
        a.probeInterval,
        0.02f,
        0.25f,
        "%.3f s",
        changed);

      DrawSliderFloat(
        ru,
        "Усиление поворота при обходе##avoidBoost",
        "Avoidance Turn Boost##avoidBoost",
        "Множитель скорости поворота во время облета препятствия.",
        "Turn-rate multiplier while actively steering around obstacles.",
        a.avoidanceTurnBoost,
        1.0f,
        4.0f,
        "%.2fx",
        changed);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Потолочный перелет и Dubins-разворот", "Vertical Vault & Dubins Overshoot"));

      if (g_menu.api.Checkbox(
            Loc(ru, "Взмывать вверх над препятствиями (Vertical Vault)##vvEn", "Vault Over Obstacles When Sky Open (Vertical Vault)##vvEn"),
            &a.verticalVaultEnabled)) {
        changed = true;
      }
      Tooltip(
        ru,
        "Когда сверху достаточно места, снаряд набирает высоту для обхода препятствия.",
        "When ceiling clearance allows, the projectile climbs over obstacles.");

      g_menu.api.BeginDisabled(!a.verticalVaultEnabled);
      DrawSliderFloat(
        ru,
        "Мин. высота потолка для взлета (u)##vvCeil",
        "Min Ceiling Clearance for Vault (u)##vvCeil",
        "Минимальная свободная высота над снарядом для обхода препятствия сверху.",
        "Minimum overhead clearance required to vault upward (auto-suppressed in low caves).",
        a.vaultMinCeiling,
        64.0f,
        500.0f,
        "%.0f u",
        changed);
      g_menu.api.EndDisabled();

      if (g_menu.api.Checkbox(
            Loc(ru, "Пролет с широким доворотом (Dubins Overshoot)##dubEn", "Overshoot & Wide Re-Entry Turn (Dubins)##dubEn"),
            &a.dubinsOvershootEnabled)) {
        changed = true;
      }
      Tooltip(
        ru,
        "Когда цель находится внутри минимального радиуса разворота, снаряд заходит по широкой дуге.",
        "If the target is inside the minimum turning circle R_min = v / omega, extends forward then re-enters on a clean wide arc.");

      g_menu.api.BeginDisabled(!a.dubinsOvershootEnabled);
      DrawSliderFloat(
        ru,
        "Запас радиуса разворота Dubins##dubMargin",
        "Dubins Turn Radius Margin##dubMargin",
        "Множитель радиуса R_min (больше = шире дуга пролета перед доворотом).",
        "Multiplier on R_min turning circle (higher = wider extension before turning back).",
        a.dubinsTurnMargin,
        0.70f,
        2.00f,
        "%.2fx",
        changed);
      g_menu.api.EndDisabled();  // dubinsOvershootEnabled
      g_menu.api.EndDisabled();  // havokEnabled

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Поиск проходов по NavMesh (Clairvoyance / A*)", "NavMesh Corridor Pathing (Clairvoyance / A*)"));

      if (g_menu.api.Checkbox(
            Loc(ru, "Использовать NavMesh для обхода стен и комнат##navEn", "Enable NavMesh Corridor Routing##navEn"),
            &a.navmeshEnabled)) {
        changed = true;
      }
      Tooltip(
        ru,
        "Использует нативный поиск BSPathing (как в Ясновидении), приоритетные коридоры и Funnel-сглаживание углов в подземельях.",
        "Uses native BSPathing lookup (Clairvoyance-style), preferred corridors, and Funnel corner smoothing in dungeons.");

      g_menu.api.BeginDisabled(!a.navmeshEnabled);
      DrawSliderFloat(
        ru,
        "Высота точек пути NavMesh (u)##navHeight",
        "NavMesh Waypoint Height (u)##navHeight",
        "Высота подъема путевых точек над полом (автоматически ограничивается ниже потолка и арок).",
        "Lift height of NavMesh waypoints above floor (auto-clamped below ceilings and lintels).",
        a.navmeshFlightHeight,
        40.0f,
        350.0f,
        "%.0f u",
        changed);

      DrawSliderFloat(
        ru,
        "Интервал пересчета пути (с)##navRepath",
        "NavMesh Repath Interval (s)##navRepath",
        "Частота обновления маршрута A* пока цель скрыта за препятствием.",
        "How often the A* corridor path refreshes while target LOS is blocked.",
        a.navmeshRepathInterval,
        0.10f,
        2.0f,
        "%.2f s",
        changed);

      DrawSliderUint(
        ru,
        "Макс. узлов A* за расчет##navNodes",
        "Max A* Expanded Nodes##navNodes",
        "Лимит треугольников NavMesh на один поиск пути.",
        "Triangle expansion budget per A* query.",
        a.navmeshMaxNodes,
        64,
        4096,
        changed);
      g_menu.api.EndDisabled();

      g_menu.api.EndDisabled();
    }

    inline void DrawWings(bool ru, Flight::WingFlapParams& w, bool& changed)
    {
      g_menu.api.SeparatorText(Loc(ru, "Анимация взмахов крыльев", "Wing Flapping Animation"));
      if (g_menu.api.Checkbox(
            Loc(ru, "Включить анимацию крыльев##wingEn", "Enable Wing Animation##wingEn"),
            &w.enabled)) {
        changed = true;
      }

      g_menu.api.BeginDisabled(!w.enabled);
      {
        const char* axisItems[] = { "X", "Y", "Z" };
        int axisIdx = static_cast<int>(w.axis);
        g_menu.api.SetNextItemWidth(120.0f);
        if (g_menu.api.Combo(
              Loc(ru, "Ось вращения крыльев##wingAxis", "Wing Rotation Axis##wingAxis"),
              &axisIdx,
              axisItems,
              3,
              -1)) {
          w.axis = static_cast<Flight::RotationAxis>(std::clamp(axisIdx, 0, 2));
          changed = true;
        }
      }

      DrawSliderFloat(
        ru,
        "Частота взмахов (Гц)##wingHz",
        "Flap Frequency (Hz)##wingHz",
        "Базовая скорость взмахов крыльями (по умолчанию 1.96 Гц).",
        "Base wing-flapping speed in cycles per second (default 1.96 Hz).",
        w.frequencyHz,
        0.3f,
        8.0f,
        "%.2f Hz",
        changed);

      DrawSliderFloat(
        ru,
        "Ускорение при наборе высоты##wingClimb",
        "Climb Frequency Boost##wingClimb",
        "Ускорение взмахов при подъеме вверх и резких маневрах.",
        "Frequency multiplier while climbing or banking hard.",
        w.climbFrequencyBoost,
        1.0f,
        3.0f,
        "%.2fx",
        changed);

      DrawSliderFloat(
        ru,
        "Амплитуда плеча крыла (град)##wingInner",
        "Inner Wing Amplitude (deg)##wingInner",
        "Угол взмаха внутренней части крыла.",
        "Flap amplitude for the inner wing segment.",
        w.innerAmplitudeDeg,
        0.0f,
        80.0f,
        "%.1f deg",
        changed);

      DrawSliderFloat(
        ru,
        "Амплитуда кончика крыла (град)##wingOuter",
        "Outer Wing Amplitude (deg)##wingOuter",
        "Угол сгибания внешней части крыла.",
        "Flap amplitude for the outer wing segment.",
        w.outerAmplitudeDeg,
        0.0f,
        80.0f,
        "%.1f deg",
        changed);

      DrawSliderFloat(
        ru,
        "Запаздывание кончика крыла (град)##wingLag",
        "Outer Wing Phase Lag (deg)##wingLag",
        "Задержка фазы внешнего сегмента для плавной волны крыла.",
        "Phase lag of the outer wing for fluid feather wave motion.",
        w.outerPhaseLagDeg,
        -120.0f,
        120.0f,
        "%.0f deg",
        changed);

      DrawSliderFloat(
        ru,
        "Угол перехода в пикирование (град)##wingGlide",
        "Dive Glide Pitch (deg)##wingGlide",
        "Угол пикирования вниз, при котором птица складывает крылья в планер.",
        "Downward pitch angle at which wings smooth into a dive glide.",
        w.glideDivePitchDeg,
        0.0f,
        80.0f,
        "%.0f deg",
        changed);

      DrawSliderFloat(
        ru,
        "Макс. крен корпуса в повороте (град)##wingBank",
        "Max Turn Bank Roll (deg)##wingBank",
        "Наклон корпуса птицы в сторону виража.",
        "Body roll angle when banking into turns.",
        w.bankMaxDeg,
        0.0f,
        65.0f,
        "%.0f deg",
        changed);
      g_menu.api.EndDisabled();

      g_menu.api.Spacing();
    }

    inline void DrawGroundTrail(bool ru, Config::FireTrailConfig& f, bool& changed)
    {
      if (g_menu.api.Checkbox(
            Loc(ru, "Включить стихийный след на земле##ftEn", "Enable Ground Trail##ftEn"),
            &f.enabled)) {
        changed = true;
      }

      g_menu.api.BeginDisabled(!f.enabled);
      DrawSliderFloat(
        ru,
        "Шаг пятен следа (u)##ftStep",
        "Ground Trail Spacing (u)##ftStep",
        "Дистанция полета между сбросами стихийного следа на землю.",
        "Travel distance between ground trail patches.",
        f.stepDistance,
        24.0f,
        600.0f,
        "%.0f u",
        changed);

      DrawSliderUint(
        ru,
        "Макс. сбросов (0 = весь полет)##ftMax",
        "Max Drops (0 = full flight)##ftMax",
        "0 — след стелется на протяжении всего полета, пока старые пятна затухают; > 0 — лимит на один снаряд.",
        "0 = continuous trail for the entire flight while old patches fade out; > 0 = hard cap per projectile.",
        f.maxDrops,
        0,
        256,
        changed);
      g_menu.api.EndDisabled();

      g_menu.api.Spacing();
    }

    inline void DrawGhostTrail(bool ru, Config::GhostTrailConfig& g, bool& changed)
    {
      if (g_menu.api.Checkbox(
            Loc(ru, "Включить 3D-шлейф силуэтов##gtEn", "Enable 3D Ghost Trail##gtEn"),
            &g.enabled)) {
        if (!g.enabled) {
          g.hideBaseMesh = false;
        }
        changed = true;
      }
      Tooltip(
        ru,
        "Снимите галочку или нажмите «Без шлейфа (0)», чтобы увидеть снаряд без силуэтов.",
        "Uncheck or click 'No Trail (0)' to preview the projectile without silhouettes.");

      const std::uint32_t maxSlotsUint = std::max(1u, g_menu.draft.limits.slotsPerProjectile);

      // Quick 1-click A/B presets in 2 compact rows so buttons never clip off the right side of SMF.
      if (g_menu.api.Button(
            Loc(ru, "Классический GhostTrails (18/с)##gtPresetClassic", "Classic GhostTrails (18/s)##gtPresetClassic"),
            ImVec2{ 0.0f, 0.0f })) {
        g.enabled = true;
        g.mode = Coverage::GhostTrailMode::Stepped;
        g.hideBaseMesh = false;
        g.interval = 0.055f;
        g.lifetime = 0.45f;
        g.poolSlots = std::min(16u, maxSlotsUint);
        changed = true;
      }
      Tooltip(
        ru,
        "Самый первый классический вариант: череда светящихся силуэтов GhostTrails (18/с, 0.45 с) без Smooth-фантомов.",
        "Original classic variant: stepped glowing GhostTrails silhouettes (18/s, 0.45s) without Smooth phantom echoes.");
      g_menu.api.SameLine(0.0f, 8.0f);
      if (g_menu.api.Button(
            Loc(ru, "Только GhostTrails (без меша)##gtPresetOnly", "GhostTrails Only (No Mesh)##gtPresetOnly"),
            ImVec2{ 0.0f, 0.0f })) {
        g.enabled = true;
        g.mode = Coverage::GhostTrailMode::Stepped;
        g.hideBaseMesh = true;
        g.interval = 0.055f;
        g.lifetime = 0.45f;
        g.poolSlots = std::min(16u, maxSlotsUint);
        changed = true;
      }
      Tooltip(
        ru,
        "Классический GhostTrails (18/с) со скрытой базовой моделью снаряда — видны только светящиеся силуэты.",
        "Classic GhostTrails (18/s) with the projectile mesh hidden so only the glowing silhouettes are visible.");

      if (g_menu.api.Button(Loc(ru, "Плавный Smooth (3)##gtPresetSmooth", "Smooth Phantom (3)##gtPresetSmooth"), ImVec2{ 0.0f, 0.0f })) {
        g.enabled = true;
        g.mode = Coverage::GhostTrailMode::SmoothPhantom;
        g.hideBaseMesh = false;
        g.phantomCount = 3;
        g.phantomBaseDelay = 0.045f;
        g.phantomDelayStep = 0.050f;
        g.phantomFadeOut = 0.30f;
        changed = true;
      }
      g_menu.api.SameLine(0.0f, 8.0f);
      if (g_menu.api.Button(Loc(ru, "Редкий (4/с)##gtPresetSparse", "Sparse (4/s)##gtPresetSparse"), ImVec2{ 0.0f, 0.0f })) {
        g.enabled = true;
        g.mode = Coverage::GhostTrailMode::Stepped;
        g.hideBaseMesh = false;
        g.interval = 0.25f;
        g.lifetime = 0.45f;
        changed = true;
      }
      g_menu.api.SameLine(0.0f, 8.0f);
      if (g_menu.api.Button(Loc(ru, "Без шлейфа (0)##gtPresetOff", "No Trail (0)##gtPresetOff"), ImVec2{ 0.0f, 0.0f })) {
        g.enabled = false;
        g.hideBaseMesh = false;
        changed = true;
      }

      g_menu.api.BeginDisabled(!g.enabled);
      if (g_menu.api.Checkbox(
            Loc(ru, "Скрыть базовую модель (только силуэты GhostTrails)##gtHideBase", "Hide Projectile Mesh (GhostTrails Only)##gtHideBase"),
            &g.hideBaseMesh)) {
        changed = true;
      }
      Tooltip(
        ru,
        "Скрывает твердую модель снаряда, оставляя только светящиеся 3D-силуэты GhostTrails.",
        "Hides the projectile mesh while leaving the 3D silhouettes visible.");

      {
        const char* gtModeRu[] = { "Классический GhostTrails (Stepped)", "Плавные фантомы-эхо (SmoothPhantom)" };
        const char* gtModeEn[] = { "Classic GhostTrails (Stepped)", "Smooth Phantom Echoes (Dreamsleeve)" };
        int gtModeIdx = static_cast<int>(g.mode);
        g_menu.api.SetNextItemWidth(310.0f);
        if (g_menu.api.Combo(
              Loc(ru, "Режим 3D-шлейфа##gtMode", "3D Trail Mode##gtMode"),
              &gtModeIdx,
              ru ? gtModeRu : gtModeEn,
              2,
              -1)) {
          g.mode = static_cast<Coverage::GhostTrailMode>(std::clamp(gtModeIdx, 0, 1));
          changed = true;
        }
        Tooltip(
          ru,
          "Stepped — классическая череда застывших силуэтов; SmoothPhantom — 1-6 живых плавных фантомов с интерполяцией поз и взмахов крыльев.",
          "Stepped = frozen snapshot trail; SmoothPhantom = 1-6 continuously interpolated trailing phantom echoes.");
      }

      if (g.mode == Coverage::GhostTrailMode::SmoothPhantom) {
        DrawSliderUint(
          ru,
          "Число плавных фантомов-эхо##gtPhCount",
          "Smooth Phantom Echo Count##gtPhCount",
          "Сколько фантомов летит за снарядом.",
          "Number of interpolated phantoms trailing the projectile.",
          g.phantomCount,
          1,
          6,
          changed);

        DrawSliderFloat(
          ru,
          "Базовая задержка 1-го фантома (с)##gtPhBase",
          "First Echo Delay (s)##gtPhBase",
          "Отставание ближайшего фантома от снаряда.",
          "Delay of the closest phantom behind the projectile.",
          g.phantomBaseDelay,
          0.015f,
          0.35f,
          "%.3f s",
          changed);

        DrawSliderFloat(
          ru,
          "Шаг задержки между фантомами (с)##gtPhStep",
          "Echo Delay Step (s)##gtPhStep",
          "Дополнительное отставание каждого следующего фантома.",
          "Additional trailing delay per subsequent phantom echo.",
          g.phantomDelayStep,
          0.015f,
          0.35f,
          "%.3f s",
          changed);

        DrawSliderFloat(
          ru,
          "Плавное затухание после удара (с)##gtPhFade",
          "Post-Impact Coast Fade-Out (s)##gtPhFade",
          "Сколько секунд фантомы долетают в точку взрыва и мягко растворяются.",
          "Duration over which trailing echoes glide into impact and fade away.",
          g.phantomFadeOut,
          0.05f,
          1.50f,
          "%.2f s",
          changed);
      } else {
        float ratePerSec = std::clamp(1.0f / std::max(0.015f, g.interval), 0.5f, 40.0f);
        g_menu.api.SetNextItemWidth(280.0f);
        if (g_menu.api.SliderFloat(
              Loc(ru, "Силуэтов в секунду (шт/с)##gtRate", "Silhouettes Per Second (/s)##gtRate"),
              &ratePerSec,
              0.5f,
              40.0f,
              "%.1f /s",
              0)) {
          g.interval = std::clamp(1.0f / std::max(0.5f, ratePerSec), 0.015f, 2.0f);
          changed = true;
        }
        Tooltip(
          ru,
          "Частота появления силуэтов в секунду (меньше = реже шлейф; синхронизировано с интервалом).",
          "Emission rate in silhouettes per second (lower = sparser trail; synced with interval).");

        DrawSliderFloat(
          ru,
          "Интервал силуэтов (с)##gtInt",
          "Silhouette Interval (s)##gtInt",
          "Время между появлением силуэтов за снарядом.",
          "Interval between emitted silhouettes (higher = sparser).",
          g.interval,
          0.015f,
          2.00f,
          "%.3f s",
          changed);

        DrawSliderFloat(
          ru,
          "Время жизни силуэта (с)##gtLife",
          "Silhouette Lifetime (s)##gtLife",
          "Сколько секунд каждый силуэт остывает и растворяется.",
          "Duration over which each silhouette cools and fades out.",
          g.lifetime,
          0.05f,
          3.0f,
          "%.2f s",
          changed);
      }

      const int maxPoolSlots = std::max(1, static_cast<int>(g_menu.draft.limits.slotsPerProjectile));
      DrawSliderUint(
        ru,
        "Слотов силуэтов в пуле##gtSlots",
        "Silhouette Pool Slots##gtSlots",
        "Максимальное число силуэтов для этого снаряда (ограничено глобальным лимитом).",
        "Pool slots allocated for this projectile (capped by global limit).",
        g.poolSlots,
        1,
        maxPoolSlots,
        changed);

      {
        float startCol[4]{
          g.gradient.startColor.r,
          g.gradient.startColor.g,
          g.gradient.startColor.b,
          g.gradient.startColor.a
        };
        g_menu.api.SetNextItemWidth(280.0f);
        if (g_menu.api.ColorEdit4(Loc(ru, "Начальный цвет свечения##gtCol0", "Start Glow Color##gtCol0"), startCol, 0)) {
          g.gradient.startColor = { startCol[0], startCol[1], startCol[2], startCol[3] };
          changed = true;
        }

        float endCol[4]{
          g.gradient.endColor.r,
          g.gradient.endColor.g,
          g.gradient.endColor.b,
          g.gradient.endColor.a
        };
        g_menu.api.SetNextItemWidth(280.0f);
        if (g_menu.api.ColorEdit4(Loc(ru, "Конечный цвет затухания##gtCol1", "End Fade Color##gtCol1"), endCol, 0)) {
          g.gradient.endColor = { endCol[0], endCol[1], endCol[2], endCol[3] };
          changed = true;
        }
      }

      DrawSliderFloat(
        ru,
        "Начальная яркость##gtInt0",
        "Start Intensity##gtInt0",
        "Интенсивность свечения свежего силуэта.",
        "Initial emissive glow intensity.",
        g.gradient.startIntensity,
        0.0f,
        15.0f,
        "%.2f",
        changed);

      DrawSliderFloat(
        ru,
        "Конечная яркость##gtInt1",
        "End Intensity##gtInt1",
        "Интенсивность свечения в конце затухания.",
        "Final emissive glow intensity at fade-out.",
        g.gradient.endIntensity,
        0.0f,
        15.0f,
        "%.2f",
        changed);

      DrawSliderFloat(
        ru,
        "Контурное свечение (Rim Power)##gtRim",
        "Rim Power##gtRim",
        "Выраженность стихийной обводки по краям силуэта.",
        "Edge fresnel / rim glow sharpness.",
        g.gradient.rimPower,
        0.0f,
        10.0f,
        "%.2f",
        changed);
      g_menu.api.EndDisabled();
    }

    inline void DrawAnimations(bool ru, Config::ProjectileProfile& profile, bool& changed)
    {
      if (profile.wingAnimation.configured) {
        DrawWings(ru, profile.wingAnimation.params, changed);
      }

      if (!profile.nodeAnimations.empty()) {
        TextLine(Loc(ru, "Дорожки анимации. Изменения действуют со следующего каста.",
          "Animation tracks. Changes take effect on the next cast."));
      }
      for (std::size_t idx = 0; idx < profile.nodeAnimations.size(); ++idx) {
        auto& track = profile.nodeAnimations[idx];
        const std::string trackId = track.node + "#" + std::to_string(idx);
        g_menu.api.PushID(trackId.c_str());
        std::string title = track.node;
        if (track.state != Config::NodeAnimationState::All) {
          title += " (";
          title += Config::detail::NodeAnimationStateToString(track.state);
          title += ")";
        }
        const auto label = SpellMenu::DisplayText(title);
        TextLine(label.c_str());
        DrawSliderFloat(
          ru, "Частота (Гц)##frequency", "Frequency (Hz)##frequency",
          "Количество циклов в секунду.", "Loops per second.",
          track.frequencyHz, 0.05f, 30.0f, "%.2f Hz", changed);
        if (track.amplitudeDeg) {
          DrawSliderFloat(
            ru, "Амплитуда (град)##amplitude", "Amplitude (deg)##amplitude",
            "Максимальный угол качания в каждую сторону.", "Maximum angle to either side.",
            *track.amplitudeDeg, 0.0f, 180.0f, "%.1f deg", changed);
        }
        g_menu.api.PopID();
      }
    }

    inline ProfileSnapshotEntry* SelectSpell(bool ru)
    {
      if (g_menu.draft.spells.empty()) {
        TextLine(Loc(ru, "Нет загруженных заклинаний с профилями Firebird.",
          "No loaded spells have Firebird profiles."));
        return nullptr;
      }

      std::vector<const char*> names;
      names.reserve(g_menu.draft.spells.size());
      for (const auto& entry : g_menu.draft.spells) {
        names.push_back(entry.label.c_str());
      }
      g_menu.api.SetNextItemWidth(360.0f);
      g_menu.api.BeginDisabled(g_menu.dirty);
      if (g_menu.api.Combo(
            Loc(ru, "Заклинание##spell", "Spell##spell"),
            &g_menu.selectedSpell, names.data(), static_cast<int>(names.size()), -1)) {
        g_menu.request.store(Request::Idle);
      }
      g_menu.api.EndDisabled();

      const auto& active = g_menu.draft.spells[static_cast<std::size_t>(g_menu.selectedSpell)];
      const auto profile = std::ranges::find(g_menu.draft.profiles, active.projectileFormId,
        &ProfileSnapshotEntry::projectileFormId);
      return profile == g_menu.draft.profiles.end() ? nullptr : &*profile;
    }

    inline void DrawProfile(bool ru, ProfileSnapshotEntry& profile)
    {
      auto& config = profile.config;
      // DefaultOpen is 1 << 5 in the SKSE Menu Framework SDK.
      if (g_menu.api.CollapsingHeader(Loc(ru, "Полет и цель##flight", "Flight & Targeting##flight"), 1 << 5)) {
        DrawFlight(ru, config, g_menu.dirty);
      }
      if (g_menu.api.CollapsingHeader(Loc(ru, "Рой и посадка со взрывом##swarmPerch", "Swarm & Perch Detonation##swarmPerch"), 0)) {
        DrawSwarmAndPerch(ru, config, g_menu.dirty);
      }
      if (g_menu.api.CollapsingHeader(Loc(ru, "Обход препятствий##avoidance", "Obstacle Avoidance##avoidance"), 0)) {
        DrawAvoidance(ru, config.avoidance, g_menu.dirty);
      }
      if ((config.wingAnimation.configured || !config.nodeAnimations.empty()) &&
          g_menu.api.CollapsingHeader(Loc(ru, "Анимация##animation", "Animation##animation"), 0)) {
        DrawAnimations(ru, config, g_menu.dirty);
      }
      if (profile.hasValidFireTrailSpell &&
          g_menu.api.CollapsingHeader(Loc(ru, "Наземный след##groundTrail", "Ground Trail##groundTrail"), 0)) {
        DrawGroundTrail(ru, config.fireTrail, g_menu.dirty);
      }
      if (g_menu.api.CollapsingHeader(Loc(ru, "Шлейф силуэтов##ghostTrail", "Ghost Trails##ghostTrail"), 0)) {
        DrawGhostTrail(ru, config.ghostTrail, g_menu.dirty);
      }
    }

    inline void __stdcall RenderSpells()
    {
      auto* settings = g_menu.settings.load();
      if (!settings) {
        return;
      }

      const auto request = g_menu.request.load();
      const bool busy = request == Request::Saving || request == Request::Reloading;
      if (!busy) {
        if (g_menu.pendingOwnSave) {
          g_menu.pendingOwnSave = false;
          if (request == Request::Saved) {
            g_menu.dirty = false;
            g_menu.conflictDetected = false;
          } else if (request == Request::SaveConflict) {
            g_menu.conflictDetected = true;
          }
        }
        SyncDraft(*settings);
      }
      const bool ru = HasCyrillicFont();
      auto* tasks = SKSE::GetTaskInterface();
      g_menu.api.PushID("FirebirdSpells");
      g_menu.api.BeginDisabled(busy);

      const auto dispatchSave = [&](RE::FormID id, Config::ProjectileProfile cfg, std::optional<std::uint64_t> expectedRev) {
        g_menu.pendingOwnSave = true;
        g_menu.request.store(Request::Saving);
        tasks->AddTask([settings, id, config = std::move(cfg), expectedRev]() mutable {
          const auto status = settings->SaveProfileConfig(id, std::move(config), expectedRev);
          switch (status) {
            case SaveProfileStatus::Saved:
              g_menu.request.store(Request::Saved);
              break;
            case SaveProfileStatus::Conflict:
              g_menu.request.store(Request::SaveConflict);
              break;
            default:
              g_menu.request.store(Request::SaveFailed);
              break;
          }
        });
      };

      auto* active = SelectSpell(ru);
      if (active) {
        const auto source = SpellMenu::DisplayText(active->sourceFileName);
        TextLine(source.c_str());
        g_menu.api.BeginDisabled(!g_menu.dirty || g_menu.conflictDetected);
        if (g_menu.api.Button(Loc(ru, "Применить и сохранить##save", "Apply and Save##save"), {}) && tasks) {
          dispatchSave(active->projectileFormId, active->config, g_menu.draft.revision);
        }
        g_menu.api.EndDisabled();
        g_menu.api.SameLine(0.0f, 12.0f);
        g_menu.api.BeginDisabled(!g_menu.dirty);
        if (g_menu.api.Button(Loc(ru, "Отменить правки##discard", "Discard Changes##discard"), {})) {
          g_menu.draftInitialized = false;
          g_menu.dirty = false;
          g_menu.conflictDetected = false;
          g_menu.request.store(Request::Idle);
        }
        g_menu.api.EndDisabled();

        if (g_menu.conflictDetected) {
          TextLine(Loc(
            ru,
            "Внимание: профили изменились извне. Отмените правки или перезапишите принудительно.",
            "Warning: profiles changed externally. Discard changes or force overwrite."));
          if (g_menu.api.Button(Loc(ru, "Перезаписать принудительно##forceSave", "Force Overwrite##forceSave"), {}) && tasks) {
            dispatchSave(active->projectileFormId, active->config, std::nullopt);
          }
        }
      }

      g_menu.api.BeginDisabled(g_menu.dirty);
      if (g_menu.api.Button(Loc(ru, "Перечитать профили##reload", "Reload Profiles##reload"), {}) && tasks) {
        g_menu.request.store(Request::Reloading);
        tasks->AddTask([settings]() {
          settings->ReloadAll();
          g_menu.request.store(Request::Idle);
        });
      }
      g_menu.api.EndDisabled();

      if (busy) {
        TextLine(request == Request::Saving ? Loc(ru, "Сохранение...", "Saving...") : Loc(ru, "Загрузка...", "Loading..."));
      } else if (g_menu.request.load() == Request::SaveFailed) {
        TextLine(Loc(ru, "Не удалось записать профиль. Подробности в Firebird.log.",
          "Could not save this profile. See Firebird.log."));
      } else if (!g_menu.dirty && g_menu.request.load() == Request::Saved) {
        TextLine(Loc(ru, "Профиль сохранен.", "Profile saved."));
      }

      if (active) {
        g_menu.api.Spacing();
        DrawProfile(ru, *active);
      }

      g_menu.api.EndDisabled();
      g_menu.api.PopID();
    }
  }  // namespace detail

  // Must be called lazily at kDataLoaded so SKSEMenuFramework.dll is guaranteed to be loaded
  // regardless of alphabetical DLL load order ("Firebird.dll" < "SKSEMenuFramework.dll").
  inline bool Register(SettingsStore& settings)
  {
    if (detail::g_menu.registered) {
      return true;
    }

    HMODULE smf = ::GetModuleHandleW(L"SKSEMenuFramework.dll");
    if (!smf) {
      smf = ::GetModuleHandleW(L"SKSEMenuFramework");
    }
    if (!smf) {
      logger::info("Firebird: SKSE Menu Framework not detected; in-game settings menu disabled");
      return false;
    }

    auto& api = detail::g_menu.api;
    detail::BindProc(smf, "AddSectionItem", api.AddSectionItem);
    detail::BindProc(smf, "igSeparatorText", api.SeparatorText);
    detail::BindProc(smf, "igTextUnformatted", api.TextUnformatted);
    detail::BindProc(smf, "igCheckbox", api.Checkbox);
    detail::BindProc(smf, "igSliderFloat", api.SliderFloat);
    detail::BindProc(smf, "igSliderInt", api.SliderInt);
    detail::BindProc(smf, "igColorEdit4", api.ColorEdit4);
    detail::BindProc(smf, "igCombo_Str_arr", api.Combo);
    detail::BindProc(smf, "igButton", api.Button);
    detail::BindProc(smf, "igSameLine", api.SameLine);
    detail::BindProc(smf, "igSpacing", api.Spacing);
    detail::BindProc(smf, "igBeginDisabled", api.BeginDisabled);
    detail::BindProc(smf, "igEndDisabled", api.EndDisabled);
    detail::BindProc(smf, "igIsItemHovered", api.IsItemHovered);
    detail::BindProc(smf, "igBeginTooltip", api.BeginTooltip);
    detail::BindProc(smf, "igEndTooltip", api.EndTooltip);
    detail::BindProc(smf, "igCollapsingHeader_TreeNodeFlags", api.CollapsingHeader);
    detail::BindProc(smf, "igPushID_Str", api.PushID);
    detail::BindProc(smf, "igPopID", api.PopID);
    detail::BindProc(smf, "igPushTextWrapPos", api.PushTextWrapPos);
    detail::BindProc(smf, "igPopTextWrapPos", api.PopTextWrapPos);
    detail::BindProc(smf, "igSetNextItemWidth", api.SetNextItemWidth);
    detail::BindProc(smf, "igGetFont", api.GetFont);
    detail::BindProc(smf, "ImFont_FindGlyphNoFallback", api.FindGlyphNoFallback);

    if (!api.Ready()) {
      logger::warn("Firebird: SKSE Menu Framework detected, but required C exports are missing");
      return false;
    }

    detail::g_menu.settings = &settings;
    detail::g_menu.registered = true;

    api.AddSectionItem("Firebird/Spells", &detail::RenderSpells);
    logger::info("Firebird: registered spell editor in SKSE Menu Framework");
    return true;
  }

  inline void Unbind() noexcept
  {
    detail::g_menu.settings = nullptr;
  }
}
