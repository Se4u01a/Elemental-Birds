module;

#include "PCH.h"
#include <Windows.h>

export module Firebird.SettingsMenu;
import Firebird.Config;
import Firebird.Coverage;
import Firebird.FlightMath;
import Firebird.Navigation;
import Firebird.Settings;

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
      void (*Separator)(){ nullptr };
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
      bool (*IsItemDeactivatedAfterEdit)(){ nullptr };
      void (*PushID)(const char*){ nullptr };
      void (*PopID)(){ nullptr };
      void (*PushTextWrapPos)(float){ nullptr };
      void (*PopTextWrapPos)(){ nullptr };
      void (*SetNextItemWidth)(float){ nullptr };
      void* (*GetFont)(){ nullptr };
      const void* (*FindGlyphNoFallback)(void*, std::uint16_t){ nullptr };

      [[nodiscard]] bool Ready() const noexcept
      {
        return AddSectionItem && SeparatorText && Separator && TextUnformatted &&
               Checkbox && SliderFloat && SliderInt && ColorEdit4 && Combo &&
               Button && SameLine && Spacing && BeginDisabled && EndDisabled &&
               IsItemHovered && BeginTooltip && EndTooltip && IsItemDeactivatedAfterEdit &&
               PushID && PopID && PushTextWrapPos && PopTextWrapPos && SetNextItemWidth;
      }
    };

    template <class Fn>
    inline bool BindProc(HMODULE mod, const char* name, Fn& out) noexcept
    {
      out = reinterpret_cast<Fn>(::GetProcAddress(mod, name));
      return out != nullptr;
    }

    struct MenuState
    {
      SmfApi           api{};
      SettingsStore*   settings{ nullptr };
      SettingsSnapshot draft{};
      int              selectedProfile{ 0 };
      RE::FormID       lastObservedCastId{ 0 };
      bool             draftInitialized{ false };
      bool             registered{ false };
      std::string      statusMessage{};
      std::string      trailStatusMessage{};
    };

    inline MenuState g_menu{};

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

    inline void EnsureDraftSynced()
    {
      if (!g_menu.settings) {
        return;
      }
      const std::uint64_t liveRev = g_menu.settings->Revision();
      if (!g_menu.draftInitialized || g_menu.draft.revision != liveRev) {
        RE::FormID previousFormId = 0;
        if (g_menu.draftInitialized &&
            g_menu.selectedProfile >= 0 &&
            static_cast<std::size_t>(g_menu.selectedProfile) < g_menu.draft.profiles.size()) {
          previousFormId = g_menu.draft.profiles[static_cast<std::size_t>(g_menu.selectedProfile)].projectileFormId;
        }

        g_menu.draft = g_menu.settings->Snapshot();
        g_menu.draftInitialized = true;

        if (g_menu.draft.profiles.empty()) {
          g_menu.selectedProfile = 0;
          return;
        }

        int restoredIndex = 0;
        if (previousFormId != 0) {
          for (std::size_t i = 0; i < g_menu.draft.profiles.size(); ++i) {
            if (g_menu.draft.profiles[i].projectileFormId == previousFormId) {
              restoredIndex = static_cast<int>(i);
              break;
            }
          }
        }
        g_menu.selectedProfile = std::clamp(restoredIndex, 0, static_cast<int>(g_menu.draft.profiles.size()) - 1);
      }

      const RE::FormID lastCastId = g_menu.settings->LastCastProjectileId();
      if (lastCastId != 0 && lastCastId != g_menu.lastObservedCastId) {
        g_menu.lastObservedCastId = lastCastId;
        for (std::size_t i = 0; i < g_menu.draft.profiles.size(); ++i) {
          if (g_menu.draft.profiles[i].projectileFormId == lastCastId) {
            g_menu.selectedProfile = static_cast<int>(i);
            break;
          }
        }
      }
    }

    inline ProfileSnapshotEntry* ActiveProfile() noexcept
    {
      if (g_menu.draft.profiles.empty()) {
        return nullptr;
      }
      if (g_menu.selectedProfile < 0 ||
          static_cast<std::size_t>(g_menu.selectedProfile) >= g_menu.draft.profiles.size()) {
        g_menu.selectedProfile = 0;
      }
      return &g_menu.draft.profiles[static_cast<std::size_t>(g_menu.selectedProfile)];
    }

    inline void PushProfileChange(const ProfileSnapshotEntry& entry, bool saveToDisk)
    {
      if (!g_menu.settings) {
        return;
      }
      if (auto* tasks = SKSE::GetTaskInterface()) {
        SettingsStore* store = g_menu.settings;
        const RE::FormID id = entry.projectileFormId;
        const Config::ProjectileProfile cfg = entry.config;
        tasks->AddTask([store, id, cfg, saveToDisk]() {
          store->ApplyProfileConfig(id, cfg);
          if (saveToDisk) {
            store->SaveProfileToDisk(id);
          }
        });
      }
    }

    inline void PushLimitsChange(const Config::GlobalLimits& limits, bool saveToDisk)
    {
      if (!g_menu.settings) {
        return;
      }
      if (auto* tasks = SKSE::GetTaskInterface()) {
        SettingsStore* store = g_menu.settings;
        tasks->AddTask([store, limits, saveToDisk]() {
          store->ApplyGlobalLimits(limits);
          if (saveToDisk) {
            store->SaveIniToDisk();
          }
        });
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
      bool&       changed,
      bool&       commitSave) noexcept
    {
      g_menu.api.SetNextItemWidth(280.0f);
      if (g_menu.api.SliderFloat(Loc(ru, ruLabel, enLabel), &value, minVal, maxVal, fmt, 0)) {
        changed = true;
      }
      if (g_menu.api.IsItemDeactivatedAfterEdit()) {
        commitSave = true;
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
      bool&          changed,
      bool&          commitSave) noexcept
    {
      int v = static_cast<int>(value);
      g_menu.api.SetNextItemWidth(280.0f);
      if (g_menu.api.SliderInt(Loc(ru, ruLabel, enLabel), &v, minVal, maxVal, "%d", 0)) {
        value = static_cast<std::uint32_t>(std::clamp(v, minVal, maxVal));
        changed = true;
      }
      if (g_menu.api.IsItemDeactivatedAfterEdit()) {
        commitSave = true;
      }
      Tooltip(ru, ruTip, enTip);
    }

    inline ProfileSnapshotEntry* DrawProfileHeader(bool ru)
    {
      EnsureDraftSynced();
      if (g_menu.draft.profiles.empty()) {
        TextLine(Loc(
          ru,
          "Активные профили снарядов не найдены. Проверьте Data/SKSE/Plugins/Firebird/*.json и подключённый FirebirdSpell.esp.",
          "No active projectile profiles found. Check Data/SKSE/Plugins/Firebird/*.json and loaded plugins."));
        return nullptr;
      }

      std::vector<const char*> labels;
      labels.reserve(g_menu.draft.profiles.size());
      for (const auto& prof : g_menu.draft.profiles) {
        labels.push_back(prof.displayName.c_str());
      }

      g_menu.api.SetNextItemWidth(360.0f);
      g_menu.api.Combo(
        Loc(ru, "Профиль снаряда##profile", "Projectile Profile##profile"),
        &g_menu.selectedProfile,
        labels.data(),
        static_cast<int>(labels.size()),
        -1);

      auto* active = ActiveProfile();
      if (active) {
        const std::string fileInfo =
          std::string(Loc(ru, "Файл конфигурации: ", "Config file: ")) + active->sourceFileName;
        TextLine(fileInfo.c_str());
      }
      g_menu.api.Separator();
      g_menu.api.Spacing();
      return active;
    }

    inline void __stdcall RenderFlightPage()
    {
      const bool ru = HasCyrillicFont();
      g_menu.api.PushID("FirebirdFlight");

      auto* profile = DrawProfileHeader(ru);
      if (!profile) {
        g_menu.api.PopID();
        return;
      }

      bool changed = false;
      bool commitSave = false;
      auto& cfg = profile->config;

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
          commitSave = true;
        }
        Tooltip(
          ru,
          "Определяет, для чьих выстрелов активируется логика Firebird.",
          "Controls whose casts activate Firebird homing and trails.");
      }

      {
        const char* modeItemsRu[] = { "Ближайший враг", "Ближайший актёр" };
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
          commitSave = true;
        }
        Tooltip(
          ru,
          "Ближайший враг — приоритет врагам в бою и по курсу полёта; Ближайший актёр — любой живой актёр рядом.",
          "Nearest Hostile prioritizes in-combat enemies along flight cone; Nearest Actor targets any living actor.");
      }

      DrawSliderFloat(
        ru,
        "Радиус поиска цели (u)##searchRadius",
        "Target Search Radius (u)##searchRadius",
        "Максимальная дистанция захвата цели в единицах Skyrim (70 u ~= 1 м).",
        "Maximum target acquisition range in Skyrim units (70 u ~= 1 m).",
        cfg.flight.searchRadius,
        150.0f,
        8000.0f,
        "%.0f",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Исчезновение без цели (с)##noTargetTimeout",
        "No-Target Vanish Timeout (s)##noTargetTimeout",
        "Если цель не захвачена в течение этого времени, снаряд чисто исчезает. 0 = отключить.",
        "Projectile vanishes cleanly if no target is locked for this duration. 0 = disabled.",
        cfg.flight.noTargetTimeout,
        0.0f,
        15.0f,
        "%.2f s",
        changed,
        commitSave);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Динамика полёта", "Flight Dynamics"));

      DrawSliderFloat(
        ru,
        "Скорость поворота (град/с)##turnRate",
        "Turn Rate (deg/s)##turnRate",
        "Базовая угловая скорость разворота птицы к цели.",
        "Base angular turning speed toward the locked target.",
        cfg.flight.turnRateDegPerSec,
        30.0f,
        720.0f,
        "%.0f deg/s",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Крейсерская скорость (u/с)##accelSpeed",
        "Cruise Speed (u/s)##accelSpeed",
        "Целевая скорость разгона снаряда в фазе наведения.",
        "Target homing flight speed.",
        cfg.flight.accelerateToSpeed,
        200.0f,
        3500.0f,
        "%.0f u/s",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Задержка старта наведения (с)##launchDelay",
        "Launch Delay (s)##launchDelay",
        "Время начального разгона перед включением наведения (пропускается в ближнем бою).",
        "Initial glide duration before homing engages (bypassed in melee range).",
        cfg.flight.launchDelay,
        0.0f,
        2.0f,
        "%.2f s",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Угол наклона при пуске (град)##launchPitch",
        "Launch Pitch Offset (deg)##launchPitch",
        "0 — ровный полёт без самопроизвольного набора высоты; отрицательные значения поднимают нос вверх.",
        "0 = level flight with no automatic climb; negative values pitch upward on launch.",
        cfg.flight.launchPitchOffsetDeg,
        -60.0f,
        45.0f,
        "%.1f deg",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Множитель гравитации##gravScale",
        "Gravity Scale##gravScale",
        "0.0 — полностью ровный полёт без падения вниз.",
        "0.0 = weightless flight without gravity drop.",
        cfg.flight.gravityScale,
        0.0f,
        3.0f,
        "%.2f",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Макс. время полёта (с)##maxFlight",
        "Max Flight Time (s)##maxFlight",
        "Максимальное время жизни снаряда до принудительного завершения.",
        "Maximum lifetime before the projectile expires.",
        cfg.flight.maxFlightTime,
        1.0f,
        30.0f,
        "%.1f s",
        changed,
        commitSave);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Ближний бой (мили)", "Melee / Close-Range Tuning"));

      DrawSliderFloat(
        ru,
        "Дистанция ближнего боя (u)##meleeDist",
        "Melee Engage Distance (u)##meleeDist",
        "Ближе этой дистанции птица сразу переходит в наведение и усиливает манёвренность.",
        "Within this distance, engages homing immediately and boosts agility.",
        cfg.flight.meleeEngageDistance,
        0.0f,
        900.0f,
        "%.0f u",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Множитель поворота при сближении##meleeTurn",
        "Close-Range Turn Multiplier##meleeTurn",
        "Прогрессивно усиливает способность доворачивать по мере приближения к цели (до 2.8x от этого значения вплотную), чтобы птица не могла промахнуться.",
        "Progressively ramps turn authority as the bird closes in (up to 2.8x this multiplier at point-blank) so it cannot overshoot or miss.",
        cfg.flight.meleeTurnMultiplier,
        1.0f,
        5.0f,
        "%.2fx",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Мин. скорость виража в мили##meleeSpeed",
        "Melee Min Cornering Speed##meleeSpeed",
        "При резком развороте рядом с целью скорость временно снижается до этого порога.",
        "Temporarily trims off-axis speed down toward this floor during tight close-range turns.",
        cfg.flight.meleeMinSpeed,
        200.0f,
        2000.0f,
        "%.0f u/s",
        changed,
        commitSave);

      if (changed || commitSave) {
        PushProfileChange(*profile, commitSave);
      }
      g_menu.api.PopID();
    }

    inline void __stdcall RenderAvoidancePage()
    {
      const bool ru = HasCyrillicFont();
      g_menu.api.PushID("FirebirdAvoidance");

      auto* profile = DrawProfileHeader(ru);
      if (!profile) {
        g_menu.api.PopID();
        return;
      }

      bool changed = false;
      bool commitSave = false;
      auto& a = profile->config.avoidance;

      if (g_menu.api.Checkbox(
            Loc(ru, "Включить обход препятствий и контроль высоты##avoidEn", "Enable Obstacle Avoidance & Altitude##avoidEn"),
            &a.enabled)) {
        changed = true;
        commitSave = true;
      }
      Tooltip(
        ru,
        "Включает 3D-сканирование препятствий Havok, проходы по NavMesh и удержание заданной высоты полёта.",
        "Enables 3D Havok obstacle steering, NavMesh corridor routing, and cruise altitude control.");

      g_menu.api.BeginDisabled(!a.enabled);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Защита от земли (бреющий полёт)", "Ground-Skim Floor Clearance"));

      DrawSliderFloat(
        ru,
        "Высота бреющего полёта над землёй (u)##minGround",
        "Ground-Skim Height (u)##minGround",
        "Вначале птица летит как обычный фаербол без магнита; после срабатывания подушки выравнивания у земли включается плавное притягивание к рельефу на этом уровне (70 u ~= 1 м).",
        "Starts like a normal fireball with zero top-down pull; after the leveling cushion engages near terrain, smoothly hugs downhill and uphill slopes at this height (70 u ~= 1 m).",
        a.minGroundClearance,
        0.0f,
        350.0f,
        "%.0f u",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Дистанция пикирования на взрыв (u)##diveDist",
        "Terminal Dive Distance (u)##diveDist",
        "Когда видимая цель ближе этой дистанции, ограничение высоты и обход снимаются для точного удара.",
        "When visible target is closer than this, altitude hold and avoidance release for direct impact.",
        a.diveDistance,
        60.0f,
        800.0f,
        "%.0f u",
        changed,
        commitSave);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "3D-сканирование препятствий (Havok)", "3D Obstacle Steering (Havok)"));

      DrawSliderFloat(
        ru,
        "Дальность лучей сканирования (u)##probeDist",
        "Probe Distance (u)##probeDist",
        "Базовая дистанция обнаружения стен, колонн и дверных проёмов впереди.",
        "Base look-ahead distance for walls, pillars, and doorways.",
        a.probeDistance,
        120.0f,
        1500.0f,
        "%.0f u",
        changed,
        commitSave);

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
        changed,
        commitSave);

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
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Усиление поворота при обходе##avoidBoost",
        "Avoidance Turn Boost##avoidBoost",
        "Множитель скорости поворота во время облёта препятствия.",
        "Turn-rate multiplier while actively steering around obstacles.",
        a.avoidanceTurnBoost,
        1.0f,
        4.0f,
        "%.2fx",
        changed,
        commitSave);

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Потолочный перелёт и Dubins-разворот", "Vertical Vault & Dubins Overshoot"));

      if (g_menu.api.Checkbox(
            Loc(ru, "Взмывать вверх над препятствиями (Vertical Vault)##vvEn", "Vault Over Obstacles When Sky Open (Vertical Vault)##vvEn"),
            &a.verticalVaultEnabled)) {
        changed = true;
        commitSave = true;
      }
      Tooltip(
        ru,
        "Если впереди стена или камень, а потолок открыт, птица плавно взмывает вверх и перелетает препятствие.",
        "When an obstacle blocks the path and ceiling clearance allows, the bird climbs smoothly over it.");

      g_menu.api.BeginDisabled(!a.verticalVaultEnabled);
      DrawSliderFloat(
        ru,
        "Мин. высота потолка для взлёта (u)##vvCeil",
        "Min Ceiling Clearance for Vault (u)##vvCeil",
        "Минимальный запас пустого пространства над птицей для вертикального перелёта (в низких пещерах отключается автоматически).",
        "Minimum overhead clearance required to vault upward (auto-suppressed in low caves).",
        a.vaultMinCeiling,
        64.0f,
        500.0f,
        "%.0f u",
        changed,
        commitSave);
      g_menu.api.EndDisabled();

      if (g_menu.api.Checkbox(
            Loc(ru, "Пролёт с широким доворотом (Dubins Overshoot)##dubEn", "Overshoot & Wide Re-Entry Turn (Dubins)##dubEn"),
            &a.dubinsOvershootEnabled)) {
        changed = true;
        commitSave = true;
      }
      Tooltip(
        ru,
        "Если цель попала внутрь минимального радиуса разворота R_min = v / omega, птица пролетает чуть дальше и заходит по чистой широкой дуге.",
        "If the target is inside the minimum turning circle R_min = v / omega, extends forward then re-enters on a clean wide arc.");

      g_menu.api.BeginDisabled(!a.dubinsOvershootEnabled);
      DrawSliderFloat(
        ru,
        "Запас радиуса разворота Dubins##dubMargin",
        "Dubins Turn Radius Margin##dubMargin",
        "Множитель радиуса R_min (больше = шире дуга пролёта перед доворотом).",
        "Multiplier on R_min turning circle (higher = wider extension before turning back).",
        a.dubinsTurnMargin,
        0.70f,
        2.00f,
        "%.2fx",
        changed,
        commitSave);
      g_menu.api.EndDisabled();

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Поиск проходов по NavMesh (Clairvoyance / A*)", "NavMesh Corridor Pathing (Clairvoyance / A*)"));

      if (g_menu.api.Checkbox(
            Loc(ru, "Использовать NavMesh для обхода стен и комнат##navEn", "Enable NavMesh Corridor Routing##navEn"),
            &a.navmeshEnabled)) {
        changed = true;
        commitSave = true;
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
        "Высота подъёма путевых точек над полом (автоматически ограничивается ниже потолка и арок).",
        "Lift height of NavMesh waypoints above floor (auto-clamped below ceilings and lintels).",
        a.navmeshFlightHeight,
        40.0f,
        350.0f,
        "%.0f u",
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Интервал пересчёта пути (с)##navRepath",
        "NavMesh Repath Interval (s)##navRepath",
        "Частота обновления маршрута A* пока цель скрыта за препятствием.",
        "How often the A* corridor path refreshes while target LOS is blocked.",
        a.navmeshRepathInterval,
        0.10f,
        2.0f,
        "%.2f s",
        changed,
        commitSave);

      DrawSliderUint(
        ru,
        "Макс. узлов A* за расчёт##navNodes",
        "Max A* Expanded Nodes##navNodes",
        "Лимит треугольников NavMesh на один поиск пути (в подземельях автоматически повышается минимум до 3072).",
        "Triangle expansion budget per A* query (automatically boosted to at least 3072 inside dungeon interiors).",
        a.navmeshMaxNodes,
        64,
        4096,
        changed,
        commitSave);
      g_menu.api.EndDisabled();

      g_menu.api.EndDisabled();

      if (changed || commitSave) {
        PushProfileChange(*profile, commitSave);
      }
      g_menu.api.PopID();
    }

    inline void __stdcall RenderWingsAndTrailsPage()
    {
      const bool ru = HasCyrillicFont();
      g_menu.api.PushID("FirebirdWingsTrails");

      auto* profile = DrawProfileHeader(ru);
      if (!profile) {
        g_menu.api.PopID();
        return;
      }

      bool changed = false;
      bool commitSave = false;
      auto& w = profile->config.wingAnimation.params;
      auto& f = profile->config.fireTrail;
      auto& g = profile->config.ghostTrail;

      g_menu.api.SeparatorText(Loc(ru, "Анимация взмахов крыльев", "Wing Flapping Animation"));
      if (g_menu.api.Checkbox(
            Loc(ru, "Включить анимацию крыльев##wingEn", "Enable Wing Animation##wingEn"),
            &w.enabled)) {
        changed = true;
        commitSave = true;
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
          commitSave = true;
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
        changed,
        commitSave);

      DrawSliderFloat(
        ru,
        "Ускорение при наборе высоты##wingClimb",
        "Climb Frequency Boost##wingClimb",
        "Ускорение взмахов при подъёме вверх и резких манёврах.",
        "Frequency multiplier while climbing or banking hard.",
        w.climbFrequencyBoost,
        1.0f,
        3.0f,
        "%.2fx",
        changed,
        commitSave);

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
        changed,
        commitSave);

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
        changed,
        commitSave);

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
        changed,
        commitSave);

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
        changed,
        commitSave);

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
        changed,
        commitSave);
      g_menu.api.EndDisabled();

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Стихийный след на земле", "Elemental Ground Trail"));

      g_menu.api.BeginDisabled(!profile->hasValidFireTrailSpell);
      if (g_menu.api.Checkbox(
            Loc(ru, "Включить стихийный след на земле##ftEn", "Enable Ground Trail##ftEn"),
            &f.enabled)) {
        changed = true;
        commitSave = true;
      }
      g_menu.api.EndDisabled();
      if (!profile->hasValidFireTrailSpell) {
        Tooltip(
          ru,
          "В профиле не найдено валидное заклинание fireTrail.spell.",
          "Profile does not have a resolved fireTrail.spell form.");
      }

      g_menu.api.BeginDisabled(!f.enabled);
      DrawSliderFloat(
        ru,
        "Шаг пятен следа (u)##ftStep",
        "Ground Trail Spacing (u)##ftStep",
        "Дистанция полёта между сбросами стихийного следа на землю.",
        "Travel distance between ground trail patches.",
        f.stepDistance,
        24.0f,
        600.0f,
        "%.0f u",
        changed,
        commitSave);

      DrawSliderUint(
        ru,
        "Макс. сбросов (0 = весь полёт)##ftMax",
        "Max Drops (0 = full flight)##ftMax",
        "0 — след стелется на протяжении всего полёта, пока старые пятна затухают; > 0 — жёсткий лимит на одну птицу.",
        "0 = continuous trail for the entire flight while old patches fade out; > 0 = hard cap per projectile.",
        f.maxDrops,
        0,
        256,
        changed,
        commitSave);
      g_menu.api.EndDisabled();

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "3D-силуэтный шлейф (Ghost Trail)", "3D Silhouette Ghost Trail"));

      if (g_menu.api.Checkbox(
            Loc(ru, "Включить 3D-шлейф силуэтов##gtEn", "Enable 3D Ghost Trail##gtEn"),
            &g.enabled)) {
        if (!g.enabled) {
          g.hideBaseMesh = false;
        }
        changed = true;
        commitSave = true;
      }
      Tooltip(
        ru,
        "Снимите галочку или нажмите «Без шлейфа (0)», чтобы увидеть чистую птицу вообще без Ghost Trails.",
        "Uncheck or click 'No Trail (0)' to preview the bird with zero Ghost Trails.");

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
        commitSave = true;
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
        commitSave = true;
      }
      Tooltip(
        ru,
        "Классический GhostTrails (18/с) со скрытой базовой моделью птицы — видны только светящиеся силуэты.",
        "Classic GhostTrails (18/s) with the solid bird mesh hidden so only the glowing silhouettes are visible.");

      if (g_menu.api.Button(Loc(ru, "Плавный Smooth (3)##gtPresetSmooth", "Smooth Phantom (3)##gtPresetSmooth"), ImVec2{ 0.0f, 0.0f })) {
        g.enabled = true;
        g.mode = Coverage::GhostTrailMode::SmoothPhantom;
        g.hideBaseMesh = false;
        g.phantomCount = 3;
        g.phantomBaseDelay = 0.045f;
        g.phantomDelayStep = 0.050f;
        g.phantomFadeOut = 0.30f;
        changed = true;
        commitSave = true;
      }
      g_menu.api.SameLine(0.0f, 8.0f);
      if (g_menu.api.Button(Loc(ru, "Редкий (4/с)##gtPresetSparse", "Sparse (4/s)##gtPresetSparse"), ImVec2{ 0.0f, 0.0f })) {
        g.enabled = true;
        g.mode = Coverage::GhostTrailMode::Stepped;
        g.hideBaseMesh = false;
        g.interval = 0.25f;
        g.lifetime = 0.45f;
        changed = true;
        commitSave = true;
      }
      g_menu.api.SameLine(0.0f, 8.0f);
      if (g_menu.api.Button(Loc(ru, "Без шлейфа (0)##gtPresetOff", "No Trail (0)##gtPresetOff"), ImVec2{ 0.0f, 0.0f })) {
        g.enabled = false;
        g.hideBaseMesh = false;
        changed = true;
        commitSave = true;
      }

      if (g_menu.draft.profiles.size() > 1) {
        if (g_menu.api.Button(
              Loc(ru, "Применить шлейф ко всем птицам##gtApplyAll", "Apply Trail To All Birds##gtApplyAll"),
              ImVec2{ 0.0f, 0.0f })) {
          for (auto& entry : g_menu.draft.profiles) {
            auto& dst = entry.config.ghostTrail;
            dst.enabled = g.enabled;
            dst.hideBaseMesh = g.hideBaseMesh;
            dst.mode = g.mode;
            dst.interval = g.interval;
            dst.lifetime = g.lifetime;
            dst.poolSlots = g.poolSlots;
            dst.phantomCount = g.phantomCount;
            dst.phantomBaseDelay = g.phantomBaseDelay;
            dst.phantomDelayStep = g.phantomDelayStep;
            dst.phantomFadeOut = g.phantomFadeOut;
          }
          if (auto* tasks = SKSE::GetTaskInterface(); tasks && g_menu.settings) {
            SettingsStore* store = g_menu.settings;
            const auto profilesCopy = g_menu.draft.profiles;
            tasks->AddTask([store, profilesCopy]() {
              for (const auto& entry : profilesCopy) {
                store->ApplyProfileConfig(entry.projectileFormId, entry.config);
                store->SaveProfileToDisk(entry.projectileFormId);
              }
            });
          }
          g_menu.trailStatusMessage = Loc(
            ru,
            "Настройки шлейфа применены ко всем птицам (цвета стихий сохранены).",
            "Trail settings applied to all birds (elemental colors preserved).");
        }
        Tooltip(
          ru,
          "Копирует включение, режим (Классический GhostTrails / Smooth), скрытие меша, частоту, время жизни и фантомы во все профили птиц, не меняя цвета стихий.",
          "Copies enabled state, mode (Classic GhostTrails / Smooth), hide-mesh option, frequency, lifetime, and phantom settings to every bird while keeping elemental colors.");
        if (!g_menu.trailStatusMessage.empty()) {
          TextLine(g_menu.trailStatusMessage.c_str());
        }
      }

      g_menu.api.BeginDisabled(!g.enabled);
      if (g_menu.api.Checkbox(
            Loc(ru, "Скрыть базовую модель (только силуэты GhostTrails)##gtHideBase", "Hide Base Bird Mesh (GhostTrails Only)##gtHideBase"),
            &g.hideBaseMesh)) {
        changed = true;
        commitSave = true;
      }
      Tooltip(
        ru,
        "Скрывает твёрдую модель птицы, оставляя только светящиеся 3D-силуэты GhostTrails.",
        "Hides the solid live bird mesh so only the glowing 3D GhostTrails silhouettes remain visible.");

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
          commitSave = true;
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
          "Сколько живых интерполированных фантомов летит за птицей.",
          "Number of live interpolated phantom echoes trailing the bird.",
          g.phantomCount,
          1,
          6,
          changed,
          commitSave);

        DrawSliderFloat(
          ru,
          "Базовая задержка 1-го фантома (с)##gtPhBase",
          "First Echo Delay (s)##gtPhBase",
          "Отставание ближайшего фантома от живой птицы.",
          "Trailing delay of the closest phantom echo behind the live bird.",
          g.phantomBaseDelay,
          0.015f,
          0.35f,
          "%.3f s",
          changed,
          commitSave);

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
          changed,
          commitSave);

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
          changed,
          commitSave);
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
        if (g_menu.api.IsItemDeactivatedAfterEdit()) {
          commitSave = true;
        }
        Tooltip(
          ru,
          "Частота появления силуэтов в секунду (меньше = реже шлейф; синхронизировано с интервалом).",
          "Emission rate in silhouettes per second (lower = sparser trail; synced with interval).");

        DrawSliderFloat(
          ru,
          "Интервал силуэтов (с)##gtInt",
          "Silhouette Interval (s)##gtInt",
          "Время между появлением силуэтов позади птицы (больше = реже).",
          "Interval between emitted silhouettes (higher = sparser).",
          g.interval,
          0.015f,
          2.00f,
          "%.3f s",
          changed,
          commitSave);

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
          changed,
          commitSave);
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
        changed,
        commitSave);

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
        if (g_menu.api.IsItemDeactivatedAfterEdit()) {
          commitSave = true;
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
        if (g_menu.api.IsItemDeactivatedAfterEdit()) {
          commitSave = true;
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
        changed,
        commitSave);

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
        changed,
        commitSave);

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
        changed,
        commitSave);
      g_menu.api.EndDisabled();

      if (changed || commitSave) {
        g_menu.trailStatusMessage.clear();
        PushProfileChange(*profile, commitSave);
      }
      g_menu.api.PopID();
    }

    inline void __stdcall RenderLimitsAndSavePage()
    {
      const bool ru = HasCyrillicFont();
      g_menu.api.PushID("FirebirdLimitsSave");
      EnsureDraftSynced();

      bool limitsChanged = false;
      bool saveIni = false;
      auto& lim = g_menu.draft.limits;

      g_menu.api.SeparatorText(Loc(ru, "Глобальные лимиты производительности (Firebird.ini)", "Global Performance Limits (Firebird.ini)"));

      DrawSliderUint(
        ru,
        "Макс. активных птиц одновременно##limBirds",
        "Max Active Birds##limBirds",
        "Сколько снарядов Firebird могут одновременно управляться в полёте.",
        "Maximum number of homing birds tracked simultaneously.",
        lim.maxActiveBirds,
        1,
        64,
        limitsChanged,
        saveIni);

      DrawSliderUint(
        ru,
        "Лимит слотов силуэтов на снаряд##limPerProj",
        "Slots Per Projectile##limPerProj",
        "Верхний предел пула силуэтов на один тип снаряда.",
        "Upper cap on silhouette pool slots per projectile base form.",
        lim.slotsPerProjectile,
        1,
        64,
        limitsChanged,
        saveIni);

      DrawSliderUint(
        ru,
        "Общий лимит слотов силуэтов##limTotal",
        "Total Silhouette Slots##limTotal",
        "Общее максимальное число силуэтов в мире одновременно.",
        "Global maximum number of active silhouettes across all projectiles.",
        lim.totalSlots,
        1,
        512,
        limitsChanged,
        saveIni);

      DrawSliderUint(
        ru,
        "Клонов 3D-модели за кадр##limClones",
        "Clones Per Frame##limClones",
        "Сколько новых 3D-клонов силуэтов можно создать за один кадр при разогреве пула.",
        "Maximum new 3D silhouette clones allocated per frame during pool warm-up.",
        lim.clonesPerFrame,
        1,
        16,
        limitsChanged,
        saveIni);

      DrawSliderFloat(
        ru,
        "Бюджет времени клонирования (мс)##limBudget",
        "Clone Budget (ms)##limBudget",
        "Ограничение времени на клонирование 3D-узлов в одном кадре.",
        "Per-frame time budget for cloning silhouette geometry.",
        lim.cloneBudgetMs,
        1.0f,
        30.0f,
        "%.0f ms",
        limitsChanged,
        saveIni);

      DrawSliderFloat(
        ru,
        "Очистка простоя пула (с)##limIdle",
        "Idle Pool Timeout (s)##limIdle",
        "Через сколько секунд бездействия освобождаются неиспользуемые слоты силуэтов.",
        "Seconds of inactivity before idle silhouette pools are released.",
        lim.idlePoolSeconds,
        1.0f,
        300.0f,
        "%.0f s",
        limitsChanged,
        saveIni);

      if (g_menu.api.Checkbox(
            Loc(ru, "Подробное логирование (только Diagnostics сборка)##limVerbose", "Verbose Logging (Diagnostics Build Only)##limVerbose"),
            &lim.verboseLog)) {
        limitsChanged = true;
        saveIni = true;
      }

      if (limitsChanged || saveIni) {
        PushLimitsChange(lim, saveIni);
      }

      g_menu.api.Spacing();
      g_menu.api.SeparatorText(Loc(ru, "Сохранение и управление конфигурацией", "Save & Configuration Actions"));

      if (g_menu.api.Button(Loc(ru, "Сохранить всё на диск##btnSaveAll", "Save All to Disk##btnSaveAll"), ImVec2{ 0.0f, 0.0f })) {
        if (auto* tasks = SKSE::GetTaskInterface(); tasks && g_menu.settings) {
          SettingsStore* store = g_menu.settings;
          const auto limitsCopy = g_menu.draft.limits;
          const auto profilesCopy = g_menu.draft.profiles;
          tasks->AddTask([store, limitsCopy, profilesCopy]() {
            store->ApplyGlobalLimits(limitsCopy);
            store->SaveIniToDisk();
            for (const auto& entry : profilesCopy) {
              store->ApplyProfileConfig(entry.projectileFormId, entry.config);
              store->SaveProfileToDisk(entry.projectileFormId);
            }
          });
          g_menu.statusMessage = Loc(ru, "Настройки сохранены в Firebird.ini и JSON.", "Settings saved to Firebird.ini and JSON.");
        }
      }

      g_menu.api.SameLine(0.0f, 12.0f);
      if (g_menu.api.Button(Loc(ru, "Перезагрузить с диска##btnReload", "Reload From Disk##btnReload"), ImVec2{ 0.0f, 0.0f })) {
        if (auto* tasks = SKSE::GetTaskInterface(); tasks && g_menu.settings) {
          SettingsStore* store = g_menu.settings;
          tasks->AddTask([store]() {
            store->ReloadAll();
          });
          g_menu.statusMessage = Loc(ru, "Конфигурация перезагружена с диска.", "Configuration reloaded from disk.");
        }
      }

      g_menu.api.Spacing();
      if (g_menu.api.Button(Loc(ru, "Сбросить профиль по умолчанию##btnResetProf", "Reset Active Profile Defaults##btnResetProf"), ImVec2{ 0.0f, 0.0f })) {
        if (auto* active = ActiveProfile()) {
          Config::ProjectileProfile defaults{};
          defaults.projectile = active->config.projectile;
          defaults.flight.launchDelay = 0.22f;
          defaults.flight.launchPitchOffsetDeg = 0.0f;
          defaults.flight.turnRateDegPerSec = 125.0f;
          defaults.flight.meleeEngageDistance = 260.0f;
          defaults.flight.meleeTurnMultiplier = 1.60f;
          defaults.flight.meleeMinSpeed = 620.0f;
          defaults.fireTrail.spell = active->config.fireTrail.spell;
          defaults.fireTrail.enabled = active->hasValidFireTrailSpell;
          defaults.fireTrail.maxDrops = 0u;
          defaults.ghostTrail.enabled = true;
          defaults.ghostTrail.mode = Coverage::GhostTrailMode::SmoothPhantom;
          defaults.ghostTrail.interval = 0.055f;
          defaults.ghostTrail.lifetime = 0.45f;
          defaults.ghostTrail.poolSlots = std::min(16u, g_menu.draft.limits.slotsPerProjectile);
          defaults.ghostTrail.gradient = active->config.ghostTrail.gradient;
          defaults.wingAnimation.params.enabled = true;
          defaults.wingAnimation.params.frequencyHz = 1.96f;
          defaults.wingAnimation.params.innerAmplitudeDeg = 50.0f;
          defaults.wingAnimation.params.outerAmplitudeDeg = 32.0f;
          defaults.wingAnimation.bodyNode = active->config.wingAnimation.bodyNode;
          defaults.wingAnimation.leftInnerNode = active->config.wingAnimation.leftInnerNode;
          defaults.wingAnimation.leftOuterNode = active->config.wingAnimation.leftOuterNode;
          defaults.wingAnimation.rightInnerNode = active->config.wingAnimation.rightInnerNode;
          defaults.wingAnimation.rightOuterNode = active->config.wingAnimation.rightOuterNode;
          defaults.avoidance.enabled = true;
          defaults.avoidance.avoidanceTurnBoost = 1.45f;
          defaults.avoidance.minGroundClearance = 100.0f;
          active->config = std::move(defaults);
          PushProfileChange(*active, true);
          g_menu.statusMessage = Loc(ru, "Активный профиль сброшен к стандартным значениям.", "Active profile reset to defaults.");
        }
      }

      g_menu.api.SameLine(0.0f, 12.0f);
      if (g_menu.api.Button(Loc(ru, "Сбросить INI по умолчанию##btnResetIni", "Reset INI Defaults##btnResetIni"), ImVec2{ 0.0f, 0.0f })) {
        g_menu.draft.limits = Config::GlobalLimits{};
        PushLimitsChange(g_menu.draft.limits, true);
        g_menu.statusMessage = Loc(ru, "Глобальные лимиты сброшены к стандартным значениям.", "Global limits reset to defaults.");
      }

      if (!g_menu.statusMessage.empty()) {
        g_menu.api.Spacing();
        TextLine(g_menu.statusMessage.c_str());
      }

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
    detail::BindProc(smf, "igSeparator", api.Separator);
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
    detail::BindProc(smf, "igIsItemDeactivatedAfterEdit", api.IsItemDeactivatedAfterEdit);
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
    detail::g_menu.lastObservedCastId = 0;
    detail::g_menu.draftInitialized = false;
    detail::g_menu.registered = true;

    api.AddSectionItem("Firebird/Flight & Targeting", &detail::RenderFlightPage);
    api.AddSectionItem("Firebird/Avoidance & Altitude", &detail::RenderAvoidancePage);
    api.AddSectionItem("Firebird/Wings & Trails", &detail::RenderWingsAndTrailsPage);
    api.AddSectionItem("Firebird/Limits & Save", &detail::RenderLimitsAndSavePage);

    logger::info("Firebird: registered 4 settings pages in SKSE Menu Framework");
    return true;
  }

  inline void Unbind() noexcept
  {
    detail::g_menu.settings = nullptr;
    detail::g_menu.lastObservedCastId = 0;
    detail::g_menu.draftInitialized = false;
    detail::g_menu.trailStatusMessage.clear();
  }
}
