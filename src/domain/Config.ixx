module;

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

export module Firebird.Config;
import Firebird.FlightMath;
import Firebird.Coverage;
import Firebird.Guardian;
import Firebird.Json;
import Firebird.Navigation;
import Firebird.ProjectileModes;
import Firebird.Swarm;

export namespace Firebird::Config
{
  struct ConfigError
  {
    std::string message;
    std::size_t line{ 1 };
    std::size_t column{ 1 };
  };

  struct FormSpec
  {
    std::string   plugin;
    std::uint32_t localFormId{};

    bool operator==(const FormSpec&) const = default;
  };

  enum class CasterFilter : std::uint8_t
  {
    Both = 0,
    Player,
    NPC
  };

  enum class TargetMode : std::uint8_t
  {
    NearestHostile = 0,
    Nearest
  };

  struct FireTrailConfig
  {
    bool                    enabled{ false };
    std::optional<FormSpec> spell;
    float                   stepDistance{ 140.0f };
    std::uint32_t           maxDrops{ 0 };  // 0 = unlimited drops for entire flight
  };

  struct GhostTrailConfig
  {
    bool                      enabled{ false };
    bool                      hideBaseMesh{ false };
    Coverage::GhostTrailMode  mode{ Coverage::GhostTrailMode::SmoothPhantom };
    float                     interval{ 0.055f };
    float                     lifetime{ 0.45f };
    std::uint32_t             poolSlots{ 16 };
    std::uint32_t             phantomCount{ 3 };
    float                     phantomBaseDelay{ 0.045f };
    float                     phantomDelayStep{ 0.050f };
    float                     phantomFadeOut{ 0.30f };
    Coverage::CoolingGradient gradient{};
  };

  struct WingAnimationConfig
  {
    bool                   configured{ false };
    Flight::WingFlapParams params{};
    std::string            bodyNode{ "BirdOPreyBody01" };
    std::string            leftInnerNode{ "bopWingL05" };
    std::string            leftOuterNode{ "bopWingL06" };
    std::string            rightInnerNode{ "bopWingR05" };
    std::string            rightOuterNode{ "bopWingR06" };
  };

  enum class NodeAnimationChannel : std::uint8_t
  {
    Rotate = 0,
    Translate = 1
  };

  enum class NodeAnimationState : std::uint8_t
  {
    All = 0,
    Flight = 1,
    Perched = 2,
    Armed = 3
  };

  struct NodeAnimationConfig
  {
    std::string               node;
    Flight::RotationAxis      axis{ Flight::RotationAxis::Y };
    float                     frequencyHz{ 1.0f };
    std::optional<float>      amplitudeDeg;
    std::vector<float>        samplesDeg{};
    NodeAnimationChannel      channel{ NodeAnimationChannel::Rotate };
    NodeAnimationState        state{ NodeAnimationState::All };
    std::optional<float>      amplitude;
    float                     bias{ 0.0f };
    std::vector<float>        samples{};
    std::vector<Flight::Vec3> samplesVec3{};
  };

  struct PerchConfig
  {
    Swarm::PerchParams      params{};
    std::optional<FormSpec> detonateSpell{};
    std::optional<FormSpec> detonateExplosion{};
  };

  struct ProjectileProfile
  {
    FormSpec                         projectile;
    CasterFilter                     casterFilter{ CasterFilter::Both };
    TargetMode                       targetMode{ TargetMode::NearestHostile };
    Flight::FlightParams             flight{};
    FireTrailConfig                  fireTrail{};
    GhostTrailConfig                 ghostTrail{};
    WingAnimationConfig              wingAnimation{};
    Navigation::AvoidanceParams      avoidance{};
    Swarm::SwarmParams               swarm{};
    PerchConfig                      perch{};
    std::vector<NodeAnimationConfig> nodeAnimations;
  };

  struct GuardianProfile
  {
    std::optional<FormSpec> enhancementSpell{};
    FormSpec                enhancementEffect{};
    FormSpec                attackSpell{};
    std::optional<FormSpec> guardianProjectile{};
    std::optional<FormSpec> quotaGlobal{};
    float                   spawnInterval{ Guardian::kSpawnInterval };
    float                   enemyRadius{ Guardian::kEnemyRadius };
    std::optional<float>    orbitRadius{};
    std::optional<float>    waitingSpeed{};
    std::optional<float>    outdoorHeight{};
    std::optional<float>    indoorHeight{};
  };

  struct ProfileBundle
  {
    std::vector<ProjectileProfile> projectiles{};
    std::vector<GuardianProfile>   guardians{};
  };

  struct GlobalLimits
  {
    std::uint32_t maxActiveBirds{ 16 };
    std::uint32_t maxPlayerPatrols{ 6 };
    std::uint32_t slotsPerProjectile{ 16 };
    std::uint32_t totalSlots{ 64 };
    std::uint32_t clonesPerFrame{ 1 };
    float         cloneBudgetMs{ 4.0f };
    float         idlePoolSeconds{ 15.0f };
    bool          verboseLog{ false };
  };

  struct IniParseResult
  {
    GlobalLimits             limits{};
    std::vector<std::string> warnings;
  };

  inline std::string FormatFormSpec(const FormSpec& spec)
  {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out = spec.plugin;
    out += "|0x";
    const std::uint32_t id = spec.localFormId & 0x00FFFFFFu;
    for (int shift = 20; shift >= 0; shift -= 4) {
      out.push_back(kHex[(id >> shift) & 0x0Fu]);
    }
    return out;
  }

  inline std::expected<FormSpec, ConfigError> ParseFormSpec(std::string_view spec)
  {
    const auto sep = spec.find('|');
    if (sep == spec.npos) {
      return std::unexpected(ConfigError{ "FormSpec must use 'Plugin.esp|0xFormID' format" });
    }
    const auto plugin = Json::Trim(spec.substr(0, sep));
    auto idText = Json::Trim(spec.substr(sep + 1));
    if (plugin.empty() ||
        !(Json::EndsWithIgnoreCase(plugin, ".esp") ||
          Json::EndsWithIgnoreCase(plugin, ".esm") ||
          Json::EndsWithIgnoreCase(plugin, ".esl"))) {
      return std::unexpected(ConfigError{ "FormSpec plugin name must end with .esp, .esm, or .esl" });
    }
    if (idText.empty()) {
      return std::unexpected(ConfigError{ "FormSpec is missing FormID" });
    }

    if (idText.size() >= 2 && idText[0] == '0' && (idText[1] == 'x' || idText[1] == 'X')) {
      idText.remove_prefix(2);
    }
    if (idText.empty()) {
      return std::unexpected(ConfigError{ "FormSpec has empty hex FormID" });
    }

    std::uint32_t formId{};
    const auto [ptr, ec] = std::from_chars(idText.data(), idText.data() + idText.size(), formId, 16);
    if (ec != std::errc{} || ptr != idText.data() + idText.size() || formId == 0 || formId > 0x00FFFFFFu) {
      return std::unexpected(ConfigError{ "FormSpec local FormID must be in 0x000001..0x00FFFFFF" });
    }
    return FormSpec{ std::string(plugin), formId };
  }

  namespace detail
  {
    inline ConfigError FromJsonError(const Json::Error& err)
    {
      return ConfigError{ err.message, err.line, err.column };
    }

    inline std::expected<float, ConfigError> ReadFloat(
      const Json::Object& obj,
      std::string_view    key,
      float               defaultValue,
      float               minVal,
      float               maxVal)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return defaultValue;
      }
      const auto num = it->second.AsNumber();
      if (!num || !std::isfinite(*num)) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a finite number" });
      }
      const auto val = static_cast<float>(*num);
      if (val < minVal || val > maxVal) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' is out of allowed range" });
      }
      return val;
    }

    inline std::expected<std::uint32_t, ConfigError> ReadUint(
      const Json::Object& obj,
      std::string_view    key,
      std::uint32_t       defaultValue,
      std::uint32_t       minVal,
      std::uint32_t       maxVal)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return defaultValue;
      }
      const auto num = it->second.AsNumber();
      if (!num || !std::isfinite(*num) || *num < 0.0 || std::floor(*num) != *num) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a non-negative integer" });
      }
      if (*num > static_cast<double>(maxVal) || *num < static_cast<double>(minVal)) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' is out of allowed range" });
      }
      return static_cast<std::uint32_t>(*num);
    }

    inline std::expected<bool, ConfigError> ReadBool(
      const Json::Object& obj,
      std::string_view    key,
      bool                defaultValue)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return defaultValue;
      }
      const auto b = it->second.AsBool();
      if (!b) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a boolean" });
      }
      return *b;
    }

    inline std::expected<std::string, ConfigError> ReadString(
      const Json::Object& obj,
      std::string_view    key,
      std::string_view    defaultValue)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return std::string(defaultValue);
      }
      const auto* s = it->second.AsString();
      if (!s) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a string" });
      }
      return *s;
    }

    inline std::expected<Coverage::ColorRGBA, ConfigError> ReadColor(
      const Json::Object&        obj,
      std::string_view           key,
      const Coverage::ColorRGBA& defaultValue)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return defaultValue;
      }
      const auto* arr = it->second.AsArray();
      if (!arr || arr->size() != 4) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a 4-element RGBA array" });
      }
      std::array<float, 4> c{};
      for (std::size_t i = 0; i < 4; ++i) {
        const auto num = (*arr)[i].AsNumber();
        if (!num || !std::isfinite(*num) || *num < 0.0 || *num > 1.0) {
          return std::unexpected(ConfigError{ "color channel in '" + std::string(key) + "' must be in [0.0, 1.0]" });
        }
        c[i] = static_cast<float>(*num);
      }
      return Coverage::ColorRGBA{ c[0], c[1], c[2], c[3] };
    }

    inline std::string_view CasterFilterToString(CasterFilter filter) noexcept
    {
      switch (filter) {
        case CasterFilter::Player: return "Player";
        case CasterFilter::NPC: return "NPC";
        default: return "Both";
      }
    }

    inline std::string_view TargetModeToString(TargetMode mode) noexcept
    {
      switch (mode) {
        case TargetMode::Nearest: return "Nearest";
        default: return "NearestHostile";
      }
    }

    inline std::string_view PlayerFlightModeToString(Flight::PlayerFlightMode mode) noexcept
    {
      switch (mode) {
        case Flight::PlayerFlightMode::Combat: return "Combat";
        case Flight::PlayerFlightMode::Patrol: return "Patrol";
        default: return "Timed";
      }
    }

    inline std::expected<Flight::PlayerFlightMode, ConfigError> ReadPlayerFlightMode(
      const Json::Object&      flight,
      Flight::PlayerFlightMode fallback)
    {
      const auto it = flight.find("playerFlightMode");
      if (it == flight.end()) {
        if (flight.contains("continueInPlayerCombat")) {
          const auto legacy = ReadBool(flight, "continueInPlayerCombat", false);
          if (!legacy) return std::unexpected(legacy.error());
          return *legacy ? Flight::PlayerFlightMode::Combat : Flight::PlayerFlightMode::Timed;
        }
        return fallback;
      }
      const auto* mode = it->second.AsString();
      if (!mode) {
        return std::unexpected(ConfigError{ "field 'playerFlightMode' must be a string" });
      }
      if (*mode == "Timed") return Flight::PlayerFlightMode::Timed;
      if (*mode == "Combat") return Flight::PlayerFlightMode::Combat;
      if (*mode == "Patrol") return Flight::PlayerFlightMode::Patrol;
      return std::unexpected(ConfigError{ "unknown 'playerFlightMode' value: " + *mode });
    }

    inline std::string_view GhostTrailModeToString(Coverage::GhostTrailMode mode) noexcept
    {
      switch (mode) {
        case Coverage::GhostTrailMode::SmoothPhantom:
          return "SmoothPhantom";
        case Coverage::GhostTrailMode::Stepped:
        default:
          return "Stepped";
      }
    }

    inline std::expected<Flight::RotationAxis, ConfigError> ReadRotationAxis(
      const Json::Object&  obj,
      std::string_view     section,
      Flight::RotationAxis fallback)
    {
      const auto it = obj.find("axis");
      if (it == obj.end()) {
        return fallback;
      }
      const auto* axis = it->second.AsString();
      if (!axis) {
        return std::unexpected(ConfigError{ "'" + std::string(section) + ".axis' must be a string" });
      }
      if (*axis == "X" || *axis == "x") return Flight::RotationAxis::X;
      if (*axis == "Y" || *axis == "y") return Flight::RotationAxis::Y;
      if (*axis == "Z" || *axis == "z") return Flight::RotationAxis::Z;
      return std::unexpected(ConfigError{ "unknown '" + std::string(section) + ".axis' value: " + *axis });
    }

    inline std::string_view RotationAxisToString(Flight::RotationAxis axis) noexcept
    {
      switch (axis) {
        case Flight::RotationAxis::X: return "X";
        case Flight::RotationAxis::Z: return "Z";
        default: return "Y";
      }
    }

    inline std::expected<NodeAnimationChannel, ConfigError> ReadNodeAnimationChannel(const Json::Object& obj)
    {
      const auto it = obj.find("channel");
      if (it == obj.end()) {
        return NodeAnimationChannel::Rotate;
      }
      const auto* ch = it->second.AsString();
      if (!ch) {
        return std::unexpected(ConfigError{ "'nodeAnimations.channel' must be a string" });
      }
      if (*ch == "rotate" || *ch == "Rotate") return NodeAnimationChannel::Rotate;
      if (*ch == "translate" || *ch == "Translate") return NodeAnimationChannel::Translate;
      return std::unexpected(ConfigError{ "unknown 'nodeAnimations.channel' value: " + *ch });
    }

    inline std::string_view NodeAnimationChannelToString(NodeAnimationChannel channel) noexcept
    {
      switch (channel) {
        case NodeAnimationChannel::Translate: return "translate";
        default: return "rotate";
      }
    }

    inline std::expected<NodeAnimationState, ConfigError> ReadNodeAnimationState(const Json::Object& obj)
    {
      const auto it = obj.find("state");
      if (it == obj.end()) {
        return NodeAnimationState::All;
      }
      const auto* st = it->second.AsString();
      if (!st) {
        return std::unexpected(ConfigError{ "'nodeAnimations.state' must be a string" });
      }
      if (*st == "all" || *st == "All") return NodeAnimationState::All;
      if (*st == "flight" || *st == "Flight") return NodeAnimationState::Flight;
      if (*st == "perched" || *st == "Perched") return NodeAnimationState::Perched;
      if (*st == "armed" || *st == "Armed") return NodeAnimationState::Armed;
      return std::unexpected(ConfigError{ "unknown 'nodeAnimations.state' value: " + *st });
    }

    inline std::string_view NodeAnimationStateToString(NodeAnimationState state) noexcept
    {
      switch (state) {
        case NodeAnimationState::Flight: return "flight";
        case NodeAnimationState::Perched: return "perched";
        case NodeAnimationState::Armed: return "armed";
        default: return "all";
      }
    }

    inline std::expected<Json::Object, ConfigError> ResolveExtends(
      const Json::Object&    entry,
      const Json::Object*    presets,
      std::set<std::string>& visiting,
      std::size_t            depth = 0)
    {
      if (depth > 16) {
        return std::unexpected(ConfigError{ "preset inheritance depth exceeds limit" });
      }
      const auto extIt = entry.find("extends");
      if (extIt == entry.end()) {
        return entry;
      }
      if (!presets) {
        return std::unexpected(ConfigError{ "'extends' used without top-level 'presets' object" });
      }

      std::vector<std::string> parentNames;
      if (const auto* single = extIt->second.AsString()) {
        parentNames.push_back(*single);
      } else if (const auto* arr = extIt->second.AsArray()) {
        for (const auto& item : *arr) {
          const auto* s = item.AsString();
          if (!s) {
            return std::unexpected(ConfigError{ "'extends' array elements must be preset names" });
          }
          parentNames.push_back(*s);
        }
      } else {
        return std::unexpected(ConfigError{ "'extends' must be a preset name or array of preset names" });
      }

      Json::Object merged{};
      for (const auto& name : parentNames) {
        if (visiting.contains(name)) {
          return std::unexpected(ConfigError{ "cyclic preset inheritance involving '" + name + "'" });
        }
        const auto presetIt = presets->find(name);
        if (presetIt == presets->end()) {
          return std::unexpected(ConfigError{ "unknown preset '" + name + "'" });
        }
        const auto* presetObj = presetIt->second.AsObject();
        if (!presetObj) {
          return std::unexpected(ConfigError{ "preset '" + name + "' must be an object" });
        }
        visiting.insert(name);
        auto resolvedParent = ResolveExtends(*presetObj, presets, visiting, depth + 1);
        visiting.erase(name);
        if (!resolvedParent) {
          return std::unexpected(resolvedParent.error());
        }
        Json::MergeObjects(merged, *resolvedParent);
      }
      Json::MergeObjects(merged, entry);
      return merged;
    }

    inline std::expected<ProjectileProfile, ConfigError> ApplyProjectileObject(
      const Json::Object& entry,
      ProjectileProfile   profile,
      bool                requireProjectile)
    {
      if (const auto idIt = entry.find("projectile"); idIt != entry.end()) {
        const auto* idStr = idIt->second.AsString();
        if (!idStr) {
          return std::unexpected(ConfigError{ "projectile profile requires string 'projectile'" });
        }
        auto formSpec = ParseFormSpec(*idStr);
        if (!formSpec) {
          return std::unexpected(formSpec.error());
        }
        profile.projectile = std::move(*formSpec);
      } else if (requireProjectile) {
        return std::unexpected(ConfigError{ "projectile profile requires string 'projectile'" });
      }

      if (const auto cfIt = entry.find("casterFilter"); cfIt != entry.end()) {
        const auto* cfStr = cfIt->second.AsString();
        if (!cfStr) {
          return std::unexpected(ConfigError{ "'casterFilter' must be a string" });
        }
        if (*cfStr == "Both") {
          profile.casterFilter = CasterFilter::Both;
        } else if (*cfStr == "Player") {
          profile.casterFilter = CasterFilter::Player;
        } else if (*cfStr == "NPC") {
          profile.casterFilter = CasterFilter::NPC;
        } else {
          return std::unexpected(ConfigError{ "unknown 'casterFilter' value: " + *cfStr });
        }
      }

      if (const auto flightIt = entry.find("flight"); flightIt != entry.end()) {
        const auto* flightObj = flightIt->second.AsObject();
        if (!flightObj) {
          return std::unexpected(ConfigError{ "'flight' must be an object" });
        }
        auto gravity = ReadFloat(*flightObj, "gravityScale", profile.flight.gravityScale, 0.0f, 10.0f);
        if (!gravity) return std::unexpected(gravity.error());
        auto launchDelay = ReadFloat(*flightObj, "launchDelay", profile.flight.launchDelay, 0.0f, 10.0f);
        if (!launchDelay) return std::unexpected(launchDelay.error());
        auto launchPitch = ReadFloat(*flightObj, "launchPitchOffsetDeg", profile.flight.launchPitchOffsetDeg, -85.0f, 85.0f);
        if (!launchPitch) return std::unexpected(launchPitch.error());
        auto maxFlight = ReadFloat(*flightObj, "maxFlightTime", profile.flight.maxFlightTime, 0.1f, 60.0f);
        if (!maxFlight) return std::unexpected(maxFlight.error());
        auto noTargetTimeout = ReadFloat(*flightObj, "noTargetTimeout", profile.flight.noTargetTimeout, 0.0f, 60.0f);
        if (!noTargetTimeout) return std::unexpected(noTargetTimeout.error());
        auto playerFlightMode = ReadPlayerFlightMode(*flightObj, profile.flight.playerFlightMode);
        if (!playerFlightMode) return std::unexpected(playerFlightMode.error());
        auto searchRadius = ReadFloat(*flightObj, "searchRadius", profile.flight.searchRadius, 50.0f, 20000.0f);
        if (!searchRadius) return std::unexpected(searchRadius.error());
        auto turnRate = ReadFloat(*flightObj, "turnRateDegPerSec", profile.flight.turnRateDegPerSec, 0.0f, 1440.0f);
        if (!turnRate) return std::unexpected(turnRate.error());
        auto accelSpeed = ReadFloat(*flightObj, "accelerateToSpeed", profile.flight.accelerateToSpeed, 0.0f, 10000.0f);
        if (!accelSpeed) return std::unexpected(accelSpeed.error());
        auto meleeDist = ReadFloat(*flightObj, "meleeEngageDistance", profile.flight.meleeEngageDistance, 0.0f, 1500.0f);
        if (!meleeDist) return std::unexpected(meleeDist.error());
        auto meleeTurn = ReadFloat(*flightObj, "meleeTurnMultiplier", profile.flight.meleeTurnMultiplier, 1.0f, 6.0f);
        if (!meleeTurn) return std::unexpected(meleeTurn.error());
        auto meleeMinSpd = ReadFloat(*flightObj, "meleeMinSpeed", profile.flight.meleeMinSpeed, 100.0f, 5000.0f);
        if (!meleeMinSpd) return std::unexpected(meleeMinSpd.error());
        auto patrolRadius = ReadFloat(*flightObj, "patrolOrbitRadius", profile.flight.patrolOrbitRadius, 80.0f, 5000.0f);
        if (!patrolRadius) return std::unexpected(patrolRadius.error());
        auto guardianRadius = ReadFloat(*flightObj, "guardianOrbitRadius", profile.flight.guardianOrbitRadius, 80.0f, 5000.0f);
        if (!guardianRadius) return std::unexpected(guardianRadius.error());
        auto outdoorHeight = ReadFloat(*flightObj, "patrolOutdoorHeight", profile.flight.patrolOutdoorHeight, 0.0f, 3000.0f);
        if (!outdoorHeight) return std::unexpected(outdoorHeight.error());
        auto indoorHeight = ReadFloat(*flightObj, "patrolIndoorHeight", profile.flight.patrolIndoorHeight, 0.0f, 1500.0f);
        if (!indoorHeight) return std::unexpected(indoorHeight.error());
        auto returnDist = ReadFloat(*flightObj, "patrolReturnDistance", profile.flight.patrolReturnDistance, 0.0f, 15000.0f);
        if (!returnDist) return std::unexpected(returnDist.error());
        auto ignoreCollision = ReadBool(*flightObj, "ignoreCollisionUntilImpact", profile.flight.ignoreCollisionUntilImpact);
        if (!ignoreCollision) return std::unexpected(ignoreCollision.error());
        auto collisionDist = ReadFloat(*flightObj, "collisionEnableDistance", profile.flight.collisionEnableDistance, 30.0f, 1000.0f);
        if (!collisionDist) return std::unexpected(collisionDist.error());

        if (const auto tmIt = flightObj->find("targetMode"); tmIt != flightObj->end()) {
          const auto* tmStr = tmIt->second.AsString();
          if (!tmStr) {
            return std::unexpected(ConfigError{ "'targetMode' must be a string" });
          }
          if (*tmStr == "NearestHostile") {
            profile.targetMode = TargetMode::NearestHostile;
          } else if (*tmStr == "Nearest") {
            profile.targetMode = TargetMode::Nearest;
          } else {
            return std::unexpected(ConfigError{ "unknown 'targetMode' value: " + *tmStr });
          }
        }

        profile.flight.gravityScale = *gravity;
        profile.flight.launchDelay = *launchDelay;
        profile.flight.launchPitchOffsetDeg = *launchPitch;
        profile.flight.maxFlightTime = *maxFlight;
        profile.flight.noTargetTimeout = *noTargetTimeout;
        profile.flight.playerFlightMode = *playerFlightMode;
        profile.flight.searchRadius = *searchRadius;
        profile.flight.turnRateDegPerSec = *turnRate;
        profile.flight.accelerateToSpeed = *accelSpeed;
        profile.flight.meleeEngageDistance = *meleeDist;
        profile.flight.meleeTurnMultiplier = *meleeTurn;
        profile.flight.meleeMinSpeed = *meleeMinSpd;
        profile.flight.patrolOrbitRadius = *patrolRadius;
        profile.flight.guardianOrbitRadius = *guardianRadius;
        profile.flight.patrolOutdoorHeight = *outdoorHeight;
        profile.flight.patrolIndoorHeight = *indoorHeight;
        profile.flight.patrolReturnDistance = *returnDist;
        profile.flight.ignoreCollisionUntilImpact = *ignoreCollision;
        profile.flight.collisionEnableDistance = *collisionDist;
      }

      if (const auto fireIt = entry.find("fireTrail"); fireIt != entry.end()) {
        const auto* fireObj = fireIt->second.AsObject();
        if (!fireObj) {
          return std::unexpected(ConfigError{ "'fireTrail' must be an object" });
        }
        auto enabled = ReadBool(*fireObj, "enabled", profile.fireTrail.enabled);
        if (!enabled) return std::unexpected(enabled.error());
        auto stepDist = ReadFloat(*fireObj, "stepDistance", profile.fireTrail.stepDistance, 16.0f, 5000.0f);
        if (!stepDist) return std::unexpected(stepDist.error());
        auto maxDrops = ReadUint(*fireObj, "maxDrops", profile.fireTrail.maxDrops, 0u, 1024u);
        if (!maxDrops) return std::unexpected(maxDrops.error());

        profile.fireTrail.enabled = *enabled;
        profile.fireTrail.stepDistance = *stepDist;
        profile.fireTrail.maxDrops = *maxDrops;

        if (const auto spellIt = fireObj->find("spell"); spellIt != fireObj->end()) {
          const auto* spellStr = spellIt->second.AsString();
          if (!spellStr) {
            return std::unexpected(ConfigError{ "'fireTrail.spell' must be a string" });
          }
          auto spellSpec = ParseFormSpec(*spellStr);
          if (!spellSpec) return std::unexpected(spellSpec.error());
          profile.fireTrail.spell = std::move(*spellSpec);
        }
        if (profile.fireTrail.enabled && !profile.fireTrail.spell) {
          return std::unexpected(ConfigError{ "'fireTrail.spell' is required when fireTrail is enabled" });
        }
      }

      if (const auto ghostIt = entry.find("ghostTrail"); ghostIt != entry.end()) {
        const auto* ghostObj = ghostIt->second.AsObject();
        if (!ghostObj) {
          return std::unexpected(ConfigError{ "'ghostTrail' must be an object" });
        }
        auto enabled = ReadBool(*ghostObj, "enabled", profile.ghostTrail.enabled);
        if (!enabled) return std::unexpected(enabled.error());
        auto hideBaseMesh = ReadBool(*ghostObj, "hideBaseMesh", profile.ghostTrail.hideBaseMesh);
        if (!hideBaseMesh) return std::unexpected(hideBaseMesh.error());
        if (const auto modeIt = ghostObj->find("mode"); modeIt != ghostObj->end()) {
          const auto* modeStr = modeIt->second.AsString();
          if (!modeStr) {
            return std::unexpected(ConfigError{ "'ghostTrail.mode' must be a string" });
          }
          if (*modeStr == "Stepped") {
            profile.ghostTrail.mode = Coverage::GhostTrailMode::Stepped;
          } else if (*modeStr == "SmoothPhantom") {
            profile.ghostTrail.mode = Coverage::GhostTrailMode::SmoothPhantom;
          } else {
            return std::unexpected(ConfigError{ "unknown 'ghostTrail.mode' value: " + *modeStr });
          }
        }
        auto interval = ReadFloat(*ghostObj, "interval", profile.ghostTrail.interval, 0.01f, 5.0f);
        if (!interval) return std::unexpected(interval.error());
        auto lifetime = ReadFloat(*ghostObj, "lifetime", profile.ghostTrail.lifetime, 0.05f, 10.0f);
        if (!lifetime) return std::unexpected(lifetime.error());
        auto poolSlots = ReadUint(*ghostObj, "poolSlots", profile.ghostTrail.poolSlots, 1u, 128u);
        if (!poolSlots) return std::unexpected(poolSlots.error());
        auto phantomCount = ReadUint(*ghostObj, "phantomCount", profile.ghostTrail.phantomCount, 1u, 6u);
        if (!phantomCount) return std::unexpected(phantomCount.error());
        auto phantomBaseDelay = ReadFloat(*ghostObj, "phantomBaseDelay", profile.ghostTrail.phantomBaseDelay, 0.01f, 0.50f);
        if (!phantomBaseDelay) return std::unexpected(phantomBaseDelay.error());
        auto phantomDelayStep = ReadFloat(*ghostObj, "phantomDelayStep", profile.ghostTrail.phantomDelayStep, 0.01f, 0.50f);
        if (!phantomDelayStep) return std::unexpected(phantomDelayStep.error());
        auto phantomFadeOut = ReadFloat(*ghostObj, "phantomFadeOut", profile.ghostTrail.phantomFadeOut, 0.02f, 2.0f);
        if (!phantomFadeOut) return std::unexpected(phantomFadeOut.error());
        auto startColor = ReadColor(*ghostObj, "startColor", profile.ghostTrail.gradient.startColor);
        if (!startColor) return std::unexpected(startColor.error());
        auto endColor = ReadColor(*ghostObj, "endColor", profile.ghostTrail.gradient.endColor);
        if (!endColor) return std::unexpected(endColor.error());
        auto startIntensity = ReadFloat(*ghostObj, "startIntensity", profile.ghostTrail.gradient.startIntensity, 0.0f, 50.0f);
        if (!startIntensity) return std::unexpected(startIntensity.error());
        auto endIntensity = ReadFloat(*ghostObj, "endIntensity", profile.ghostTrail.gradient.endIntensity, 0.0f, 50.0f);
        if (!endIntensity) return std::unexpected(endIntensity.error());
        auto rimPower = ReadFloat(*ghostObj, "rimPower", profile.ghostTrail.gradient.rimPower, 0.0f, 20.0f);
        if (!rimPower) return std::unexpected(rimPower.error());

        profile.ghostTrail.enabled = *enabled;
        profile.ghostTrail.hideBaseMesh = *hideBaseMesh;
        profile.ghostTrail.interval = *interval;
        profile.ghostTrail.lifetime = *lifetime;
        profile.ghostTrail.poolSlots = *poolSlots;
        profile.ghostTrail.phantomCount = *phantomCount;
        profile.ghostTrail.phantomBaseDelay = *phantomBaseDelay;
        profile.ghostTrail.phantomDelayStep = *phantomDelayStep;
        profile.ghostTrail.phantomFadeOut = *phantomFadeOut;
        profile.ghostTrail.gradient.startColor = *startColor;
        profile.ghostTrail.gradient.endColor = *endColor;
        profile.ghostTrail.gradient.startIntensity = *startIntensity;
        profile.ghostTrail.gradient.endIntensity = *endIntensity;
        profile.ghostTrail.gradient.rimPower = *rimPower;
      }

      if (const auto wingIt = entry.find("wingAnimation"); wingIt != entry.end()) {
        const auto* wingObj = wingIt->second.AsObject();
        if (!wingObj) {
          return std::unexpected(ConfigError{ "'wingAnimation' must be an object" });
        }
        auto& w = profile.wingAnimation;
        auto enabled = ReadBool(*wingObj, "enabled", w.params.enabled);
        if (!enabled) return std::unexpected(enabled.error());
        auto freq = ReadFloat(*wingObj, "frequencyHz", w.params.frequencyHz, 0.1f, 20.0f);
        if (!freq) return std::unexpected(freq.error());
        auto boost = ReadFloat(*wingObj, "climbFrequencyBoost", w.params.climbFrequencyBoost, 1.0f, 4.0f);
        if (!boost) return std::unexpected(boost.error());
        auto innerAmp = ReadFloat(*wingObj, "innerAmplitudeDeg", w.params.innerAmplitudeDeg, 0.0f, 85.0f);
        if (!innerAmp) return std::unexpected(innerAmp.error());
        auto outerAmp = ReadFloat(*wingObj, "outerAmplitudeDeg", w.params.outerAmplitudeDeg, 0.0f, 85.0f);
        if (!outerAmp) return std::unexpected(outerAmp.error());
        auto outerBias = ReadFloat(*wingObj, "outerBiasDeg", w.params.outerBiasDeg, -45.0f, 45.0f);
        if (!outerBias) return std::unexpected(outerBias.error());
        auto phaseLag = ReadFloat(*wingObj, "outerPhaseLagDeg", w.params.outerPhaseLagDeg, -180.0f, 180.0f);
        if (!phaseLag) return std::unexpected(phaseLag.error());
        auto glidePitch = ReadFloat(*wingObj, "glideDivePitchDeg", w.params.glideDivePitchDeg, 0.0f, 85.0f);
        if (!glidePitch) return std::unexpected(glidePitch.error());
        auto bankMax = ReadFloat(*wingObj, "bankMaxDeg", w.params.bankMaxDeg, 0.0f, 75.0f);
        if (!bankMax) return std::unexpected(bankMax.error());

        auto axis = ReadRotationAxis(*wingObj, "wingAnimation", w.params.axis);
        if (!axis) return std::unexpected(axis.error());

        auto bodyNode = ReadString(*wingObj, "bodyNode", w.bodyNode);
        if (!bodyNode) return std::unexpected(bodyNode.error());
        auto leftInner = ReadString(*wingObj, "leftInnerNode", w.leftInnerNode);
        if (!leftInner) return std::unexpected(leftInner.error());
        auto leftOuter = ReadString(*wingObj, "leftOuterNode", w.leftOuterNode);
        if (!leftOuter) return std::unexpected(leftOuter.error());
        auto rightInner = ReadString(*wingObj, "rightInnerNode", w.rightInnerNode);
        if (!rightInner) return std::unexpected(rightInner.error());
        auto rightOuter = ReadString(*wingObj, "rightOuterNode", w.rightOuterNode);
        if (!rightOuter) return std::unexpected(rightOuter.error());

        w.configured = true;
        w.params.enabled = *enabled;
        w.params.axis = *axis;
        w.params.frequencyHz = *freq;
        w.params.climbFrequencyBoost = *boost;
        w.params.innerAmplitudeDeg = *innerAmp;
        w.params.outerAmplitudeDeg = *outerAmp;
        w.params.outerBiasDeg = *outerBias;
        w.params.outerPhaseLagDeg = *phaseLag;
        w.params.glideDivePitchDeg = *glidePitch;
        w.params.bankMaxDeg = *bankMax;
        w.bodyNode = std::move(*bodyNode);
        w.leftInnerNode = std::move(*leftInner);
        w.leftOuterNode = std::move(*leftOuter);
        w.rightInnerNode = std::move(*rightInner);
        w.rightOuterNode = std::move(*rightOuter);
      }

      if (const auto nodesIt = entry.find("nodeAnimations"); nodesIt != entry.end()) {
        const auto* nodes = nodesIt->second.AsArray();
        if (!nodes) {
          return std::unexpected(ConfigError{ "'nodeAnimations' must be an array" });
        }
        profile.nodeAnimations.clear();
        for (const auto& value : *nodes) {
          const auto* nodeObj = value.AsObject();
          if (!nodeObj) {
            return std::unexpected(ConfigError{ "each element of 'nodeAnimations' must be an object" });
          }
          auto name = ReadString(*nodeObj, "node", "");
          if (!name) return std::unexpected(name.error());
          if (Json::Trim(*name).empty() || name->find('\0') != std::string::npos) {
            return std::unexpected(ConfigError{ "'nodeAnimations' requires a non-empty node name" });
          }
          auto channel = ReadNodeAnimationChannel(*nodeObj);
          if (!channel) return std::unexpected(channel.error());
          auto state = ReadNodeAnimationState(*nodeObj);
          if (!state) return std::unexpected(state.error());
          if (std::ranges::any_of(profile.nodeAnimations, [&](const auto& existing) {
            return existing.channel == *channel && existing.state == *state &&
                   existing.node.size() == name->size() && Json::EndsWithIgnoreCase(existing.node, *name);
          })) {
            return std::unexpected(ConfigError{ "duplicate node in 'nodeAnimations': " + *name });
          }
          auto axis = ReadRotationAxis(*nodeObj, "nodeAnimations", Flight::RotationAxis::Y);
          if (!axis) return std::unexpected(axis.error());
          auto freq = ReadFloat(*nodeObj, "frequencyHz", 1.0f, 0.05f, 30.0f);
          if (!freq) return std::unexpected(freq.error());

          NodeAnimationConfig animation{};
          animation.node = std::move(*name);
          animation.axis = *axis;
          animation.frequencyHz = *freq;
          animation.channel = *channel;
          animation.state = *state;

          if (*channel == NodeAnimationChannel::Rotate) {
            if (nodeObj->contains("amplitudeDeg")) {
              auto amplitude = ReadFloat(*nodeObj, "amplitudeDeg", 0.0f, 0.0f, 180.0f);
              if (!amplitude) return std::unexpected(amplitude.error());
              animation.amplitudeDeg = *amplitude;
            }
            if (const auto samples = nodeObj->find("samplesDeg"); samples != nodeObj->end()) {
              const auto* values = samples->second.AsArray();
              if (animation.amplitudeDeg || !values || values->size() < 2 || values->size() > 256) {
                return std::unexpected(ConfigError{ "samplesDeg requires 2..256 samples and excludes amplitudeDeg" });
              }
              for (const auto& sample : *values) {
                const auto angle = sample.AsNumber();
                if (!angle || !std::isfinite(*angle) || std::abs(*angle) > 360.0) {
                  return std::unexpected(ConfigError{ "sample angle must be within -360..360 degrees" });
                }
                animation.samplesDeg.push_back(static_cast<float>(*angle));
              }
            }
          } else {
            auto bias = ReadFloat(*nodeObj, "bias", 0.0f, -500.0f, 500.0f);
            if (!bias) return std::unexpected(bias.error());
            animation.bias = *bias;

            int translateSources = 0;
            if (nodeObj->contains("amplitude")) {
              auto amplitude = ReadFloat(*nodeObj, "amplitude", 0.0f, -500.0f, 500.0f);
              if (!amplitude) return std::unexpected(amplitude.error());
              animation.amplitude = *amplitude;
              ++translateSources;
            }
            if (const auto samples = nodeObj->find("samples"); samples != nodeObj->end()) {
              const auto* values = samples->second.AsArray();
              if (!values || values->empty() || values->size() > 256) {
                return std::unexpected(ConfigError{ "translate 'samples' requires 1..256 finite numbers" });
              }
              for (const auto& sample : *values) {
                const auto num = sample.AsNumber();
                if (!num || !std::isfinite(*num) || std::abs(*num) > 500.0) {
                  return std::unexpected(ConfigError{ "translate sample must be within -500..500 units" });
                }
                animation.samples.push_back(static_cast<float>(*num));
              }
              ++translateSources;
            }
            if (const auto samples3 = nodeObj->find("samplesVec3"); samples3 != nodeObj->end()) {
              const auto* values = samples3->second.AsArray();
              if (!values || values->empty() || values->size() > 256) {
                return std::unexpected(ConfigError{ "translate 'samplesVec3' requires 1..256 [x,y,z] vectors" });
              }
              for (const auto& sample : *values) {
                const auto* vec = sample.AsArray();
                if (!vec || vec->size() != 3) {
                  return std::unexpected(ConfigError{ "each element of 'samplesVec3' must be a 3-number array" });
                }
                std::array<float, 3> v{};
                for (std::size_t i = 0; i < 3; ++i) {
                  const auto num = (*vec)[i].AsNumber();
                  if (!num || !std::isfinite(*num) || std::abs(*num) > 500.0) {
                    return std::unexpected(ConfigError{ "samplesVec3 component must be within -500..500 units" });
                  }
                  v[i] = static_cast<float>(*num);
                }
                animation.samplesVec3.push_back(Flight::Vec3{ v[0], v[1], v[2] });
              }
              ++translateSources;
            }
            if (translateSources != 1) {
              return std::unexpected(ConfigError{
                "translate nodeAnimation requires exactly one of 'amplitude', 'samples', or 'samplesVec3'" });
            }
          }

          profile.nodeAnimations.push_back(std::move(animation));
        }
      }

      if (const auto avoidIt = entry.find("avoidance"); avoidIt != entry.end()) {
        const auto* avoidObj = avoidIt->second.AsObject();
        if (!avoidObj) {
          return std::unexpected(ConfigError{ "'avoidance' must be an object" });
        }
        auto& a = profile.avoidance;
        auto enabled = ReadBool(*avoidObj, "enabled", a.enabled);
        if (!enabled) return std::unexpected(enabled.error());
        auto havokEnabled = ReadBool(*avoidObj, "havokEnabled", a.havokEnabled);
        if (!havokEnabled) return std::unexpected(havokEnabled.error());
        auto probeDist = ReadFloat(*avoidObj, "probeDistance", a.probeDistance, 64.0f, 3000.0f);
        if (!probeDist) return std::unexpected(probeDist.error());
        auto clearance = ReadFloat(*avoidObj, "clearanceRadius", a.clearanceRadius, 8.0f, 500.0f);
        if (!clearance) return std::unexpected(clearance.error());
        auto probeInterval = ReadFloat(*avoidObj, "probeInterval", a.probeInterval, 0.01f, 1.0f);
        if (!probeInterval) return std::unexpected(probeInterval.error());
        auto turnBoost = ReadFloat(*avoidObj, "avoidanceTurnBoost", a.avoidanceTurnBoost, 1.0f, 5.0f);
        if (!turnBoost) return std::unexpected(turnBoost.error());
        auto minGround = ReadFloat(*avoidObj, "minGroundClearance", a.minGroundClearance, 0.0f, 500.0f);
        if (!minGround) return std::unexpected(minGround.error());
        auto diveDist = ReadFloat(*avoidObj, "diveDistance", a.diveDistance, 60.0f, 1500.0f);
        if (!diveDist) return std::unexpected(diveDist.error());
        auto navEnabled = ReadBool(*avoidObj, "navmeshEnabled", a.navmeshEnabled);
        if (!navEnabled) return std::unexpected(navEnabled.error());
        auto navHeight = ReadFloat(*avoidObj, "navmeshFlightHeight", a.navmeshFlightHeight, 24.0f, 600.0f);
        if (!navHeight) return std::unexpected(navHeight.error());
        auto navRepath = ReadFloat(*avoidObj, "navmeshRepathInterval", a.navmeshRepathInterval, 0.05f, 5.0f);
        if (!navRepath) return std::unexpected(navRepath.error());
        auto navMaxNodes = ReadUint(*avoidObj, "navmeshMaxNodes", a.navmeshMaxNodes, 16u, 4096u);
        if (!navMaxNodes) return std::unexpected(navMaxNodes.error());
        auto verticalVault = ReadBool(*avoidObj, "verticalVaultEnabled", a.verticalVaultEnabled);
        if (!verticalVault) return std::unexpected(verticalVault.error());
        auto vaultCeiling = ReadFloat(*avoidObj, "vaultMinCeiling", a.vaultMinCeiling, 64.0f, 800.0f);
        if (!vaultCeiling) return std::unexpected(vaultCeiling.error());
        auto dubinsOvershoot = ReadBool(*avoidObj, "dubinsOvershootEnabled", a.dubinsOvershootEnabled);
        if (!dubinsOvershoot) return std::unexpected(dubinsOvershoot.error());
        auto dubinsMargin = ReadFloat(*avoidObj, "dubinsTurnMargin", a.dubinsTurnMargin, 0.70f, 2.0f);
        if (!dubinsMargin) return std::unexpected(dubinsMargin.error());

        a.enabled = *enabled;
        a.havokEnabled = *havokEnabled;
        a.probeDistance = *probeDist;
        a.clearanceRadius = *clearance;
        a.probeInterval = *probeInterval;
        a.avoidanceTurnBoost = *turnBoost;
        a.minGroundClearance = *minGround;
        a.diveDistance = *diveDist;
        a.navmeshEnabled = *navEnabled;
        a.navmeshFlightHeight = *navHeight;
        a.navmeshRepathInterval = *navRepath;
        a.navmeshMaxNodes = *navMaxNodes;
        a.verticalVaultEnabled = *verticalVault;
        a.vaultMinCeiling = *vaultCeiling;
        a.dubinsOvershootEnabled = *dubinsOvershoot;
        a.dubinsTurnMargin = *dubinsMargin;
      }

      if (const auto swarmIt = entry.find("swarm"); swarmIt != entry.end()) {
        const auto* swarmObj = swarmIt->second.AsObject();
        if (!swarmObj) {
          return std::unexpected(ConfigError{ "'swarm' must be an object" });
        }
        auto& s = profile.swarm;
        auto count = ReadUint(*swarmObj, "count", s.count, Swarm::kMinSwarmCount, Swarm::kMaxSwarmCount);
        if (!count) return std::unexpected(count.error());
        auto spreadYaw = ReadFloat(*swarmObj, "spreadYawDeg", s.spreadYawDeg, 0.0f, Swarm::kMaxSpreadYawDeg);
        if (!spreadYaw) return std::unexpected(spreadYaw.error());
        auto spreadPitch = ReadFloat(*swarmObj, "spreadPitchDeg", s.spreadPitchDeg, 0.0f, 90.0f);
        if (!spreadPitch) return std::unexpected(spreadPitch.error());
        auto spawnRadius = ReadFloat(*swarmObj, "spawnOffsetRadius", s.spawnOffsetRadius, 0.0f, Swarm::kMaxSpawnOffsetRadius);
        if (!spawnRadius) return std::unexpected(spawnRadius.error());
        auto speedJitter = ReadFloat(*swarmObj, "speedJitter", s.speedJitter, 0.0f, 0.4f);
        if (!speedJitter) return std::unexpected(speedJitter.error());
        auto flutterAmp = ReadFloat(*swarmObj, "flutterAmplitude", s.flutterAmplitude, 0.0f, 300.0f);
        if (!flutterAmp) return std::unexpected(flutterAmp.error());
        auto flutterFreq = ReadFloat(*swarmObj, "flutterFrequencyHz", s.flutterFrequencyHz, 0.2f, 6.0f);
        if (!flutterFreq) return std::unexpected(flutterFreq.error());

        s.count = *count;
        s.spreadYawDeg = *spreadYaw;
        s.spreadPitchDeg = *spreadPitch;
        s.spawnOffsetRadius = *spawnRadius;
        s.speedJitter = *speedJitter;
        s.flutterAmplitude = *flutterAmp;
        s.flutterFrequencyHz = *flutterFreq;
      }

      if (const auto perchIt = entry.find("perch"); perchIt != entry.end()) {
        const auto* perchObj = perchIt->second.AsObject();
        if (!perchObj) {
          return std::unexpected(ConfigError{ "'perch' must be an object" });
        }
        auto& p = profile.perch;
        auto enabled = ReadBool(*perchObj, "enabled", p.params.enabled);
        if (!enabled) return std::unexpected(enabled.error());
        auto attachDist = ReadFloat(*perchObj, "attachDistance", p.params.attachDistance, 16.0f, 300.0f);
        if (!attachDist) return std::unexpected(attachDist.error());
        auto surfOffset = ReadFloat(*perchObj, "surfaceOffset", p.params.surfaceOffset, 0.0f, 80.0f);
        if (!surfOffset) return std::unexpected(surfOffset.error());
        auto maxTime = ReadFloat(*perchObj, "maxPerchTime", p.params.maxPerchTime, 0.5f, 120.0f);
        if (!maxTime) return std::unexpected(maxTime.error());
        auto detCount = ReadUint(*perchObj, "detonateCount", p.params.detonateCount, 1u, 32u);
        if (!detCount) return std::unexpected(detCount.error());
        auto detDelay = ReadFloat(*perchObj, "detonateDelay", p.params.detonateDelay, 0.0f, 30.0f);
        if (!detDelay) return std::unexpected(detDelay.error());
        auto detRadius = ReadFloat(*perchObj, "detonateRadius", p.params.detonateRadius, 32.0f, 2000.0f);
        if (!detRadius) return std::unexpected(detRadius.error());

        if (const auto spellIt = perchObj->find("detonateSpell"); spellIt != perchObj->end()) {
          if (spellIt->second.IsNull()) {
            p.detonateSpell.reset();
          } else {
            const auto* spellStr = spellIt->second.AsString();
            if (!spellStr) {
              return std::unexpected(ConfigError{ "'perch.detonateSpell' must be a string" });
            }
            auto spec = ParseFormSpec(*spellStr);
            if (!spec) return std::unexpected(spec.error());
            p.detonateSpell = std::move(*spec);
          }
        }
        if (const auto explIt = perchObj->find("detonateExplosion"); explIt != perchObj->end()) {
          if (explIt->second.IsNull()) {
            p.detonateExplosion.reset();
          } else {
            const auto* explStr = explIt->second.AsString();
            if (!explStr) {
              return std::unexpected(ConfigError{ "'perch.detonateExplosion' must be a string" });
            }
            auto spec = ParseFormSpec(*explStr);
            if (!spec) return std::unexpected(spec.error());
            p.detonateExplosion = std::move(*spec);
          }
        }

        p.params.enabled = *enabled;
        p.params.attachDistance = *attachDist;
        p.params.surfaceOffset = *surfOffset;
        p.params.maxPerchTime = *maxTime;
        p.params.detonateCount = *detCount;
        p.params.detonateDelay = *detDelay;
        p.params.detonateRadius = *detRadius;
      }

      return profile;
    }

    inline std::expected<GuardianProfile, ConfigError> ParseGuardianObject(const Json::Object& obj)
    {
      GuardianProfile g{};
      const auto readRequiredForm = [&](std::string_view key) -> std::expected<FormSpec, ConfigError> {
        const auto it = obj.find(key);
        if (it == obj.end() || !it->second.IsString()) {
          return std::unexpected(ConfigError{ "guardian requires string '" + std::string(key) + "'" });
        }
        return ParseFormSpec(*it->second.AsString());
      };
      const auto readOptionalForm = [&](std::string_view key) -> std::expected<std::optional<FormSpec>, ConfigError> {
        const auto it = obj.find(key);
        if (it == obj.end() || it->second.IsNull()) {
          return std::optional<FormSpec>{};
        }
        const auto* s = it->second.AsString();
        if (!s) {
          return std::unexpected(ConfigError{ "guardian '" + std::string(key) + "' must be a string" });
        }
        auto parsed = ParseFormSpec(*s);
        if (!parsed) return std::unexpected(parsed.error());
        return std::optional<FormSpec>{ std::move(*parsed) };
      };

      auto effect = readRequiredForm("enhancementEffect");
      if (!effect) return std::unexpected(effect.error());
      auto attack = readRequiredForm("attackSpell");
      if (!attack) return std::unexpected(attack.error());
      auto enhancement = readOptionalForm("enhancementSpell");
      if (!enhancement) return std::unexpected(enhancement.error());
      auto proj = readOptionalForm("guardianProjectile");
      if (!proj) return std::unexpected(proj.error());
      auto quota = readOptionalForm("quotaGlobal");
      if (!quota) return std::unexpected(quota.error());

      auto interval = ReadFloat(obj, "spawnInterval", g.spawnInterval, Guardian::kMinSpawnInterval, Guardian::kMaxSpawnInterval);
      if (!interval) return std::unexpected(interval.error());
      auto radius = ReadFloat(obj, "enemyRadius", g.enemyRadius, 0.0f, Guardian::kMaxEnemyRadius);
      if (!radius) return std::unexpected(radius.error());

      const auto readOptionalFloat = [&](std::string_view key, float minVal, float maxVal)
        -> std::expected<std::optional<float>, ConfigError> {
        const auto it = obj.find(key);
        if (it == obj.end() || it->second.IsNull()) {
          return std::optional<float>{};
        }
        auto val = ReadFloat(obj, key, minVal, minVal, maxVal);
        if (!val) return std::unexpected(val.error());
        return std::optional<float>{ *val };
      };

      auto orbitRad = readOptionalFloat("orbitRadius", Guardian::kMinOrbitRadius, Guardian::kMaxOrbitRadius);
      if (!orbitRad) return std::unexpected(orbitRad.error());
      auto waitSpd = readOptionalFloat("waitingSpeed", Guardian::kMinWaitingSpeed, Guardian::kMaxWaitingSpeed);
      if (!waitSpd) return std::unexpected(waitSpd.error());
      auto outHeight = readOptionalFloat("outdoorHeight", 0.0f, 3000.0f);
      if (!outHeight) return std::unexpected(outHeight.error());
      auto inHeight = readOptionalFloat("indoorHeight", 0.0f, 1500.0f);
      if (!inHeight) return std::unexpected(inHeight.error());

      g.enhancementEffect = std::move(*effect);
      g.attackSpell = std::move(*attack);
      g.enhancementSpell = std::move(*enhancement);
      g.guardianProjectile = std::move(*proj);
      g.quotaGlobal = std::move(*quota);
      g.spawnInterval = *interval;
      g.enemyRadius = *radius;
      g.orbitRadius = *orbitRad;
      g.waitingSpeed = *waitSpd;
      g.outdoorHeight = *outHeight;
      g.indoorHeight = *inHeight;
      return g;
    }

    inline std::string SerializeProfileEntry(const ProjectileProfile& p, std::string_view indent)
    {
      const auto formatColor = [](const Coverage::ColorRGBA& c) {
        return "[" + Json::FormatFloat(c.r) + ", " +
               Json::FormatFloat(c.g) + ", " +
               Json::FormatFloat(c.b) + ", " +
               Json::FormatFloat(c.a) + "]";
      };
      const std::string ind(indent);
      const std::string ind2 = ind + "  ";
      const std::string ind4 = ind + "    ";

      std::string out;
      out.reserve(1600);
      out += ind + "{\n";
      if (!p.projectile.plugin.empty() && p.projectile.localFormId != 0) {
        out += ind2 + "\"projectile\": " + Json::EscapeString(FormatFormSpec(p.projectile)) + ",\n";
      }
      out += ind2 + "\"casterFilter\": " + Json::EscapeString(CasterFilterToString(p.casterFilter)) + ",\n";

      out += ind2 + "\"flight\": {\n";
      out += ind4 + "\"gravityScale\": " + Json::FormatFloat(p.flight.gravityScale) + ",\n";
      out += ind4 + "\"launchDelay\": " + Json::FormatFloat(p.flight.launchDelay) + ",\n";
      out += ind4 + "\"launchPitchOffsetDeg\": " + Json::FormatFloat(p.flight.launchPitchOffsetDeg) + ",\n";
      out += ind4 + "\"maxFlightTime\": " + Json::FormatFloat(p.flight.maxFlightTime) + ",\n";
      out += ind4 + "\"noTargetTimeout\": " + Json::FormatFloat(p.flight.noTargetTimeout) + ",\n";
      out += ind4 + "\"playerFlightMode\": " + Json::EscapeString(PlayerFlightModeToString(p.flight.playerFlightMode)) + ",\n";
      out += ind4 + "\"targetMode\": " + Json::EscapeString(TargetModeToString(p.targetMode)) + ",\n";
      out += ind4 + "\"searchRadius\": " + Json::FormatFloat(p.flight.searchRadius) + ",\n";
      out += ind4 + "\"turnRateDegPerSec\": " + Json::FormatFloat(p.flight.turnRateDegPerSec) + ",\n";
      out += ind4 + "\"accelerateToSpeed\": " + Json::FormatFloat(p.flight.accelerateToSpeed) + ",\n";
      out += ind4 + "\"meleeEngageDistance\": " + Json::FormatFloat(p.flight.meleeEngageDistance) + ",\n";
      out += ind4 + "\"meleeTurnMultiplier\": " + Json::FormatFloat(p.flight.meleeTurnMultiplier) + ",\n";
      out += ind4 + "\"meleeMinSpeed\": " + Json::FormatFloat(p.flight.meleeMinSpeed) + ",\n";
      out += ind4 + "\"patrolOrbitRadius\": " + Json::FormatFloat(p.flight.patrolOrbitRadius) + ",\n";
      out += ind4 + "\"guardianOrbitRadius\": " + Json::FormatFloat(p.flight.guardianOrbitRadius) + ",\n";
      out += ind4 + "\"patrolOutdoorHeight\": " + Json::FormatFloat(p.flight.patrolOutdoorHeight) + ",\n";
      out += ind4 + "\"patrolIndoorHeight\": " + Json::FormatFloat(p.flight.patrolIndoorHeight) + ",\n";
      out += ind4 + "\"patrolReturnDistance\": " + Json::FormatFloat(p.flight.patrolReturnDistance) + ",\n";
      out += ind4 + "\"ignoreCollisionUntilImpact\": " + (p.flight.ignoreCollisionUntilImpact ? "true" : "false") + ",\n";
      out += ind4 + "\"collisionEnableDistance\": " + Json::FormatFloat(p.flight.collisionEnableDistance) + "\n";
      out += ind2 + "},\n";

      out += ind2 + "\"fireTrail\": {\n";
      out += ind4 + "\"enabled\": " + (p.fireTrail.enabled ? "true" : "false") + ",\n";
      if (p.fireTrail.spell) {
        out += ind4 + "\"spell\": " + Json::EscapeString(FormatFormSpec(*p.fireTrail.spell)) + ",\n";
      }
      out += ind4 + "\"stepDistance\": " + Json::FormatFloat(p.fireTrail.stepDistance) + ",\n";
      out += ind4 + "\"maxDrops\": " + Json::FormatUint(p.fireTrail.maxDrops) + "\n";
      out += ind2 + "},\n";

      out += ind2 + "\"ghostTrail\": {\n";
      out += ind4 + "\"enabled\": " + (p.ghostTrail.enabled ? "true" : "false") + ",\n";
      out += ind4 + "\"hideBaseMesh\": " + (p.ghostTrail.hideBaseMesh ? "true" : "false") + ",\n";
      out += ind4 + "\"mode\": " + Json::EscapeString(GhostTrailModeToString(p.ghostTrail.mode)) + ",\n";
      out += ind4 + "\"interval\": " + Json::FormatFloat(p.ghostTrail.interval) + ",\n";
      out += ind4 + "\"lifetime\": " + Json::FormatFloat(p.ghostTrail.lifetime) + ",\n";
      out += ind4 + "\"poolSlots\": " + Json::FormatUint(p.ghostTrail.poolSlots) + ",\n";
      out += ind4 + "\"phantomCount\": " + Json::FormatUint(p.ghostTrail.phantomCount) + ",\n";
      out += ind4 + "\"phantomBaseDelay\": " + Json::FormatFloat(p.ghostTrail.phantomBaseDelay) + ",\n";
      out += ind4 + "\"phantomDelayStep\": " + Json::FormatFloat(p.ghostTrail.phantomDelayStep) + ",\n";
      out += ind4 + "\"phantomFadeOut\": " + Json::FormatFloat(p.ghostTrail.phantomFadeOut) + ",\n";
      out += ind4 + "\"startColor\": " + formatColor(p.ghostTrail.gradient.startColor) + ",\n";
      out += ind4 + "\"endColor\": " + formatColor(p.ghostTrail.gradient.endColor) + ",\n";
      out += ind4 + "\"startIntensity\": " + Json::FormatFloat(p.ghostTrail.gradient.startIntensity) + ",\n";
      out += ind4 + "\"endIntensity\": " + Json::FormatFloat(p.ghostTrail.gradient.endIntensity) + ",\n";
      out += ind4 + "\"rimPower\": " + Json::FormatFloat(p.ghostTrail.gradient.rimPower) + "\n";
      out += ind2 + "},\n";

      if (p.wingAnimation.configured || p.wingAnimation.params.enabled) {
        out += ind2 + "\"wingAnimation\": {\n";
        out += ind4 + "\"enabled\": " + (p.wingAnimation.params.enabled ? "true" : "false") + ",\n";
        out += ind4 + "\"axis\": " + Json::EscapeString(RotationAxisToString(p.wingAnimation.params.axis)) + ",\n";
        out += ind4 + "\"frequencyHz\": " + Json::FormatFloat(p.wingAnimation.params.frequencyHz) + ",\n";
        out += ind4 + "\"climbFrequencyBoost\": " + Json::FormatFloat(p.wingAnimation.params.climbFrequencyBoost) + ",\n";
        out += ind4 + "\"innerAmplitudeDeg\": " + Json::FormatFloat(p.wingAnimation.params.innerAmplitudeDeg) + ",\n";
        out += ind4 + "\"outerAmplitudeDeg\": " + Json::FormatFloat(p.wingAnimation.params.outerAmplitudeDeg) + ",\n";
        out += ind4 + "\"outerBiasDeg\": " + Json::FormatFloat(p.wingAnimation.params.outerBiasDeg) + ",\n";
        out += ind4 + "\"outerPhaseLagDeg\": " + Json::FormatFloat(p.wingAnimation.params.outerPhaseLagDeg) + ",\n";
        out += ind4 + "\"glideDivePitchDeg\": " + Json::FormatFloat(p.wingAnimation.params.glideDivePitchDeg) + ",\n";
        out += ind4 + "\"bankMaxDeg\": " + Json::FormatFloat(p.wingAnimation.params.bankMaxDeg) + ",\n";
        out += ind4 + "\"bodyNode\": " + Json::EscapeString(p.wingAnimation.bodyNode) + ",\n";
        out += ind4 + "\"leftInnerNode\": " + Json::EscapeString(p.wingAnimation.leftInnerNode) + ",\n";
        out += ind4 + "\"leftOuterNode\": " + Json::EscapeString(p.wingAnimation.leftOuterNode) + ",\n";
        out += ind4 + "\"rightInnerNode\": " + Json::EscapeString(p.wingAnimation.rightInnerNode) + ",\n";
        out += ind4 + "\"rightOuterNode\": " + Json::EscapeString(p.wingAnimation.rightOuterNode) + "\n";
        out += ind2 + "},\n";
      }

      if (!p.nodeAnimations.empty()) {
        out += ind2 + "\"nodeAnimations\": [\n";
        for (std::size_t nodeIndex = 0; nodeIndex < p.nodeAnimations.size(); ++nodeIndex) {
          const auto& animation = p.nodeAnimations[nodeIndex];
          out += ind4 + "{ \"node\": " + Json::EscapeString(animation.node);
          if (animation.channel != NodeAnimationChannel::Rotate) {
            out += ", \"channel\": " + Json::EscapeString(NodeAnimationChannelToString(animation.channel));
          }
          if (animation.state != NodeAnimationState::All) {
            out += ", \"state\": " + Json::EscapeString(NodeAnimationStateToString(animation.state));
          }
          out += ", \"axis\": " + Json::EscapeString(RotationAxisToString(animation.axis));
          out += ", \"frequencyHz\": " + Json::FormatFloat(animation.frequencyHz);
          if (animation.channel == NodeAnimationChannel::Rotate) {
            if (!animation.samplesDeg.empty()) {
              out += ", \"samplesDeg\": [";
              for (std::size_t i = 0; i < animation.samplesDeg.size(); ++i) {
                if (i > 0) out += ", ";
                out += Json::FormatFloat(animation.samplesDeg[i]);
              }
              out += "]";
            }
            if (animation.amplitudeDeg) {
              out += ", \"amplitudeDeg\": " + Json::FormatFloat(*animation.amplitudeDeg);
            }
          } else {
            if (animation.bias != 0.0f) {
              out += ", \"bias\": " + Json::FormatFloat(animation.bias);
            }
            if (animation.amplitude) {
              out += ", \"amplitude\": " + Json::FormatFloat(*animation.amplitude);
            }
            if (!animation.samples.empty()) {
              out += ", \"samples\": [";
              for (std::size_t i = 0; i < animation.samples.size(); ++i) {
                if (i > 0) out += ", ";
                out += Json::FormatFloat(animation.samples[i]);
              }
              out += "]";
            }
            if (!animation.samplesVec3.empty()) {
              out += ", \"samplesVec3\": [";
              for (std::size_t i = 0; i < animation.samplesVec3.size(); ++i) {
                if (i > 0) out += ", ";
                const auto& v = animation.samplesVec3[i];
                out += "[" + Json::FormatFloat(v.x) + ", " + Json::FormatFloat(v.y) + ", " + Json::FormatFloat(v.z) + "]";
              }
              out += "]";
            }
          }
          out += nodeIndex + 1 < p.nodeAnimations.size() ? " },\n" : " }\n";
        }
        out += ind2 + "],\n";
      }

      if (p.swarm.count > Swarm::kMinSwarmCount || p.swarm.flutterAmplitude > 0.0f) {
        out += ind2 + "\"swarm\": {\n";
        out += ind4 + "\"count\": " + Json::FormatUint(p.swarm.count) + ",\n";
        out += ind4 + "\"spreadYawDeg\": " + Json::FormatFloat(p.swarm.spreadYawDeg) + ",\n";
        out += ind4 + "\"spreadPitchDeg\": " + Json::FormatFloat(p.swarm.spreadPitchDeg) + ",\n";
        out += ind4 + "\"spawnOffsetRadius\": " + Json::FormatFloat(p.swarm.spawnOffsetRadius) + ",\n";
        out += ind4 + "\"speedJitter\": " + Json::FormatFloat(p.swarm.speedJitter) + ",\n";
        out += ind4 + "\"flutterAmplitude\": " + Json::FormatFloat(p.swarm.flutterAmplitude) + ",\n";
        out += ind4 + "\"flutterFrequencyHz\": " + Json::FormatFloat(p.swarm.flutterFrequencyHz) + "\n";
        out += ind2 + "},\n";
      }

      if (p.perch.params.enabled || p.perch.detonateSpell || p.perch.detonateExplosion) {
        out += ind2 + "\"perch\": {\n";
        out += ind4 + "\"enabled\": " + (p.perch.params.enabled ? "true" : "false") + ",\n";
        out += ind4 + "\"attachDistance\": " + Json::FormatFloat(p.perch.params.attachDistance) + ",\n";
        out += ind4 + "\"surfaceOffset\": " + Json::FormatFloat(p.perch.params.surfaceOffset) + ",\n";
        out += ind4 + "\"maxPerchTime\": " + Json::FormatFloat(p.perch.params.maxPerchTime) + ",\n";
        out += ind4 + "\"detonateCount\": " + Json::FormatUint(p.perch.params.detonateCount) + ",\n";
        out += ind4 + "\"detonateDelay\": " + Json::FormatFloat(p.perch.params.detonateDelay) + ",\n";
        out += ind4 + "\"detonateRadius\": " + Json::FormatFloat(p.perch.params.detonateRadius);
        if (p.perch.detonateSpell) {
          out += ",\n" + ind4 + "\"detonateSpell\": " + Json::EscapeString(FormatFormSpec(*p.perch.detonateSpell));
        }
        if (p.perch.detonateExplosion) {
          out += ",\n" + ind4 + "\"detonateExplosion\": " + Json::EscapeString(FormatFormSpec(*p.perch.detonateExplosion));
        }
        out += "\n" + ind2 + "},\n";
      }

      out += ind2 + "\"avoidance\": {\n";
      out += ind4 + "\"enabled\": " + (p.avoidance.enabled ? "true" : "false") + ",\n";
      out += ind4 + "\"havokEnabled\": " + (p.avoidance.havokEnabled ? "true" : "false") + ",\n";
      out += ind4 + "\"probeDistance\": " + Json::FormatFloat(p.avoidance.probeDistance) + ",\n";
      out += ind4 + "\"clearanceRadius\": " + Json::FormatFloat(p.avoidance.clearanceRadius) + ",\n";
      out += ind4 + "\"probeInterval\": " + Json::FormatFloat(p.avoidance.probeInterval) + ",\n";
      out += ind4 + "\"avoidanceTurnBoost\": " + Json::FormatFloat(p.avoidance.avoidanceTurnBoost) + ",\n";
      out += ind4 + "\"minGroundClearance\": " + Json::FormatFloat(p.avoidance.minGroundClearance) + ",\n";
      out += ind4 + "\"diveDistance\": " + Json::FormatFloat(p.avoidance.diveDistance) + ",\n";
      out += ind4 + "\"navmeshEnabled\": " + (p.avoidance.navmeshEnabled ? "true" : "false") + ",\n";
      out += ind4 + "\"navmeshFlightHeight\": " + Json::FormatFloat(p.avoidance.navmeshFlightHeight) + ",\n";
      out += ind4 + "\"navmeshRepathInterval\": " + Json::FormatFloat(p.avoidance.navmeshRepathInterval) + ",\n";
      out += ind4 + "\"navmeshMaxNodes\": " + Json::FormatUint(p.avoidance.navmeshMaxNodes) + ",\n";
      out += ind4 + "\"verticalVaultEnabled\": " + (p.avoidance.verticalVaultEnabled ? "true" : "false") + ",\n";
      out += ind4 + "\"vaultMinCeiling\": " + Json::FormatFloat(p.avoidance.vaultMinCeiling) + ",\n";
      out += ind4 + "\"dubinsOvershootEnabled\": " + (p.avoidance.dubinsOvershootEnabled ? "true" : "false") + ",\n";
      out += ind4 + "\"dubinsTurnMargin\": " + Json::FormatFloat(p.avoidance.dubinsTurnMargin) + "\n";
      out += ind2 + "}\n";
      out += ind + "}";
      return out;
    }
  }  // namespace detail

  inline std::expected<ProfileBundle, ConfigError> ParseProfileBundleJson(std::string_view jsonText)
  {
    auto rootVal = Json::Parse(jsonText);
    if (!rootVal) {
      return std::unexpected(detail::FromJsonError(rootVal.error));
    }
    const auto* rootObj = rootVal->AsObject();
    if (!rootObj) {
      return std::unexpected(ConfigError{ "JSON root must be an object" });
    }

    if (const auto version = rootObj->find("schemaVersion"); version != rootObj->end()) {
      const auto num = version->second.AsNumber();
      if (!num || (*num != 1.0 && *num != 2.0)) {
        return std::unexpected(ConfigError{ "unsupported projectile profile schemaVersion" });
      }
    }

    const Json::Object* presets = nullptr;
    if (const auto presetsIt = rootObj->find("presets"); presetsIt != rootObj->end()) {
      presets = presetsIt->second.AsObject();
      if (!presets) {
        return std::unexpected(ConfigError{ "'presets' must be an object" });
      }
    }

    const auto projIt = rootObj->find("projectiles");
    const auto guardIt = rootObj->find("guardians");
    if (projIt == rootObj->end() && guardIt == rootObj->end()) {
      return std::unexpected(ConfigError{ "JSON root must contain a 'projectiles' array" });
    }

    ProfileBundle bundle{};
    if (projIt != rootObj->end()) {
      const auto* items = projIt->second.AsArray();
      if (!items) {
        return std::unexpected(ConfigError{ "JSON root must contain a 'projectiles' array" });
      }
      bundle.projectiles.reserve(items->size());
      for (const auto& item : *items) {
        const auto* entry = item.AsObject();
        if (!entry) {
          return std::unexpected(ConfigError{ "each element of 'projectiles' must be an object" });
        }
        std::set<std::string> visiting;
        auto resolved = detail::ResolveExtends(*entry, presets, visiting);
        if (!resolved) {
          return std::unexpected(resolved.error());
        }
        auto parsed = detail::ApplyProjectileObject(*resolved, ProjectileProfile{}, true);
        if (!parsed) {
          return std::unexpected(parsed.error());
        }
        bundle.projectiles.push_back(std::move(*parsed));
      }
    }

    if (guardIt != rootObj->end()) {
      const auto* items = guardIt->second.AsArray();
      if (!items) {
        return std::unexpected(ConfigError{ "'guardians' must be an array" });
      }
      bundle.guardians.reserve(items->size());
      for (const auto& item : *items) {
        const auto* entry = item.AsObject();
        if (!entry) {
          return std::unexpected(ConfigError{ "each element of 'guardians' must be an object" });
        }
        auto parsed = detail::ParseGuardianObject(*entry);
        if (!parsed) {
          return std::unexpected(parsed.error());
        }
        bundle.guardians.push_back(std::move(*parsed));
      }
    }

    return bundle;
  }

  inline std::expected<std::vector<ProjectileProfile>, ConfigError> ParseProfilesJson(std::string_view jsonText)
  {
    auto rootVal = Json::Parse(jsonText);
    if (!rootVal) {
      return std::unexpected(detail::FromJsonError(rootVal.error));
    }
    const auto* rootObj = rootVal->AsObject();
    if (!rootObj) {
      return std::unexpected(ConfigError{ "JSON root must be an object" });
    }
    if (const auto projIt = rootObj->find("projectiles"); projIt == rootObj->end() || !projIt->second.IsArray()) {
      return std::unexpected(ConfigError{ "JSON root must contain a 'projectiles' array" });
    }
    auto bundle = ParseProfileBundleJson(jsonText);
    if (!bundle) {
      return std::unexpected(bundle.error());
    }
    return std::move(bundle->projectiles);
  }

  inline std::expected<ProjectileProfile, ConfigError> ParseSingleProfileJson(
    std::string_view jsonText,
    FormSpec         fallbackProjectile = {})
  {
    auto rootVal = Json::Parse(jsonText);
    if (!rootVal) {
      return std::unexpected(detail::FromJsonError(rootVal.error));
    }
    const auto* rootObj = rootVal->AsObject();
    if (!rootObj) {
      return std::unexpected(ConfigError{ "single profile JSON root must be an object" });
    }
    ProjectileProfile base{};
    base.projectile = std::move(fallbackProjectile);
    return detail::ApplyProjectileObject(*rootObj, std::move(base), false);
  }

  inline std::expected<ProjectileProfile, ConfigError> PatchSingleProfileJson(
    const ProjectileProfile& existing,
    std::string_view         patchJson)
  {
    auto rootVal = Json::Parse(patchJson);
    if (!rootVal) {
      return std::unexpected(detail::FromJsonError(rootVal.error));
    }
    const auto* rootObj = rootVal->AsObject();
    if (!rootObj) {
      return std::unexpected(ConfigError{ "profile patch JSON root must be an object" });
    }
    return detail::ApplyProjectileObject(*rootObj, existing, false);
  }

  inline std::string SerializeSingleProfileJson(const ProjectileProfile& profile)
  {
    return detail::SerializeProfileEntry(profile, "") + "\n";
  }

  inline std::string SerializeProfilesJson(std::span<const ProjectileProfile> profiles)
  {
    std::string out;
    out.reserve(profiles.size() * 1400 + 64);
    out += "{\n  \"schemaVersion\": 1,\n  \"projectiles\": [\n";
    for (std::size_t idx = 0; idx < profiles.size(); ++idx) {
      out += detail::SerializeProfileEntry(profiles[idx], "    ");
      out += idx + 1 < profiles.size() ? ",\n" : "\n";
    }
    out += "  ]\n}\n";
    return out;
  }

  namespace detail
  {
    inline std::expected<Json::Object, ConfigError> ResolvePresetBaseOnly(
      const Json::Object& entry,
      const Json::Object* presets)
    {
      const auto extIt = entry.find("extends");
      if (extIt == entry.end()) {
        return Json::Object{};
      }
      if (!presets) {
        return std::unexpected(ConfigError{ "'extends' used without top-level 'presets' object" });
      }
      Json::Object onlyExtends{};
      onlyExtends.emplace("extends", extIt->second);
      std::set<std::string> visiting;
      return ResolveExtends(onlyExtends, presets, visiting);
    }

    inline bool ApproxEqualJson(const Json::Value& a, const Json::Value& b) noexcept
    {
      if (a.IsNumber() && b.IsNumber()) {
        return std::abs(*a.AsNumber() - *b.AsNumber()) <= 1.0e-4;
      }
      if (const auto* arrA = a.AsArray()) {
        const auto* arrB = b.AsArray();
        if (!arrB || arrA->size() != arrB->size()) {
          return false;
        }
        for (std::size_t i = 0; i < arrA->size(); ++i) {
          if (!ApproxEqualJson((*arrA)[i], (*arrB)[i])) {
            return false;
          }
        }
        return true;
      }
      if (const auto* objA = a.AsObject()) {
        const auto* objB = b.AsObject();
        if (!objB || objA->size() != objB->size()) {
          return false;
        }
        for (const auto& [k, v] : *objA) {
          const auto it = objB->find(k);
          if (it == objB->end() || !ApproxEqualJson(v, it->second)) {
            return false;
          }
        }
        return true;
      }
      return a == b;
    }

    inline Json::Object DiffObjectAgainstBase(const Json::Object& base, const Json::Object& full)
    {
      Json::Object diff{};
      for (const auto& [key, val] : full) {
        const auto baseIt = base.find(key);
        if (baseIt == base.end()) {
          diff.emplace(key, val);
          continue;
        }
        if (ApproxEqualJson(baseIt->second, val)) {
          continue;
        }
        if (const auto* fullSub = val.AsObject()) {
          if (const auto* baseSub = baseIt->second.AsObject()) {
            auto subDiff = DiffObjectAgainstBase(*baseSub, *fullSub);
            if (!subDiff.empty()) {
              diff.emplace(key, Json::Value{ std::move(subDiff) });
            }
            continue;
          }
        }
        diff.emplace(key, val);
      }
      return diff;
    }

    inline bool IsKnownProfileEntryKey(std::string_view key) noexcept
    {
      return key == "projectile" || key == "extends" || key == "casterFilter" ||
             key == "flight" || key == "fireTrail" || key == "ghostTrail" ||
             key == "wingAnimation" || key == "nodeAnimations" || key == "swarm" ||
             key == "perch" || key == "avoidance";
    }

    inline void NormalizeForPresetBase(Json::Object& fullObj, const Json::Object& presetFull)
    {
      if (presetFull.contains("wingAnimation") && !fullObj.contains("wingAnimation")) {
        Json::Object disabled{};
        disabled.emplace("enabled", Json::Value{ false });
        fullObj.emplace("wingAnimation", Json::Value{ std::move(disabled) });
      }
      if (presetFull.contains("nodeAnimations") && !fullObj.contains("nodeAnimations")) {
        fullObj.emplace("nodeAnimations", Json::Value{ Json::Array{} });
      }
      if (presetFull.contains("swarm") && !fullObj.contains("swarm")) {
        Json::Object disabled{};
        disabled.emplace("count", Json::Value{ 1.0 });
        disabled.emplace("flutterAmplitude", Json::Value{ 0.0 });
        fullObj.emplace("swarm", Json::Value{ std::move(disabled) });
      }
      if (const auto presetPerchIt = presetFull.find("perch"); presetPerchIt != presetFull.end()) {
        if (!fullObj.contains("perch")) {
          Json::Object disabled{};
          disabled.emplace("enabled", Json::Value{ false });
          disabled.emplace("detonateSpell", Json::Value{ nullptr });
          disabled.emplace("detonateExplosion", Json::Value{ nullptr });
          fullObj.emplace("perch", Json::Value{ std::move(disabled) });
        } else if (auto* fullPerch = fullObj["perch"].AsObject()) {
          if (const auto* presetPerch = presetPerchIt->second.AsObject()) {
            if (presetPerch->contains("detonateSpell") && !fullPerch->contains("detonateSpell")) {
              fullPerch->emplace("detonateSpell", Json::Value{ nullptr });
            }
            if (presetPerch->contains("detonateExplosion") && !fullPerch->contains("detonateExplosion")) {
              fullPerch->emplace("detonateExplosion", Json::Value{ nullptr });
            }
          }
        }
      }
    }
  }  // namespace detail

  inline std::expected<std::string, ConfigError> UpdateProfileJson(
    std::string_view text, const ProjectileProfile& updated)
  {
    auto validated = ParseProfileBundleJson(text);
    if (!validated) {
      return std::unexpected(validated.error());
    }

    auto rootVal = Json::Parse(text);
    if (!rootVal) {
      return std::unexpected(detail::FromJsonError(rootVal.error));
    }
    auto* rootObj = rootVal->AsObject();
    if (!rootObj) {
      return std::unexpected(ConfigError{ "JSON root must be an object" });
    }
    const auto projIt = rootObj->find("projectiles");
    if (projIt == rootObj->end() || !projIt->second.IsArray()) {
      return std::unexpected(ConfigError{ "JSON root must contain a 'projectiles' array" });
    }
    auto* items = projIt->second.AsArray();
    const Json::Object* presets = nullptr;
    if (const auto presetsIt = rootObj->find("presets"); presetsIt != rootObj->end()) {
      presets = presetsIt->second.AsObject();
    }

    auto fullVal = Json::Parse(detail::SerializeProfileEntry(updated, ""));
    if (!fullVal || !fullVal->IsObject()) {
      return std::unexpected(ConfigError{ "failed to serialize updated profile entry" });
    }
    auto fullObj = std::move(*fullVal->AsObject());

    // The last matching definition is the active one when a file contains duplicates.
    for (std::size_t idx = items->size(); idx-- > 0;) {
      auto* entry = (*items)[idx].AsObject();
      if (!entry) {
        continue;
      }
      std::set<std::string> visiting;
      auto resolved = detail::ResolveExtends(*entry, presets, visiting);
      if (!resolved) {
        return std::unexpected(resolved.error());
      }
      const auto idIt = resolved->find("projectile");
      if (idIt == resolved->end() || !idIt->second.IsString()) {
        continue;
      }
      const auto spec = ParseFormSpec(*idIt->second.AsString());
      if (!spec || *spec != updated.projectile) {
        continue;
      }

      if (entry->contains("extends")) {
        auto presetBase = detail::ResolvePresetBaseOnly(*entry, presets);
        if (!presetBase) {
          return std::unexpected(presetBase.error());
        }
        auto presetProfile = detail::ApplyProjectileObject(*presetBase, ProjectileProfile{}, false);
        if (!presetProfile) {
          return std::unexpected(presetProfile.error());
        }
        auto presetFullVal = Json::Parse(detail::SerializeProfileEntry(*presetProfile, ""));
        if (!presetFullVal || !presetFullVal->IsObject()) {
          return std::unexpected(ConfigError{ "failed to normalize preset base" });
        }
        auto& presetFull = *presetFullVal->AsObject();
        detail::NormalizeForPresetBase(fullObj, presetFull);

        Json::Object updatedEntry = detail::DiffObjectAgainstBase(presetFull, fullObj);
        updatedEntry.insert_or_assign("extends", entry->at("extends"));
        if (entry->contains("projectile") || !presetFull.contains("projectile") ||
            !detail::ApproxEqualJson(presetFull.at("projectile"), fullObj.at("projectile"))) {
          updatedEntry.insert_or_assign("projectile", Json::Value{ FormatFormSpec(updated.projectile) });
        }
        for (const auto& [k, v] : *entry) {
          if (!detail::IsKnownProfileEntryKey(k)) {
            updatedEntry.insert_or_assign(k, v);
          }
        }
        *entry = std::move(updatedEntry);
      } else {
        Json::Object updatedEntry = *entry;
        if (auto flIt = updatedEntry.find("flight"); flIt != updatedEntry.end()) {
          if (auto* flObj = flIt->second.AsObject()) {
            flObj->erase("continueInPlayerCombat");
          }
        }
        if (!fullObj.contains("wingAnimation")) updatedEntry.erase("wingAnimation");
        if (!fullObj.contains("nodeAnimations")) updatedEntry.erase("nodeAnimations");
        if (!fullObj.contains("swarm")) updatedEntry.erase("swarm");
        if (!fullObj.contains("perch")) {
          updatedEntry.erase("perch");
        } else if (auto pIt = updatedEntry.find("perch"); pIt != updatedEntry.end()) {
          if (auto* pObj = pIt->second.AsObject()) {
            const auto* fullPerch = fullObj.at("perch").AsObject();
            if (!fullPerch || !fullPerch->contains("detonateSpell")) pObj->erase("detonateSpell");
            if (!fullPerch || !fullPerch->contains("detonateExplosion")) pObj->erase("detonateExplosion");
          }
        }
        if (auto ftIt = updatedEntry.find("fireTrail"); ftIt != updatedEntry.end()) {
          if (auto* ftObj = ftIt->second.AsObject()) {
            const auto* fullFt = fullObj.at("fireTrail").AsObject();
            if (!fullFt || !fullFt->contains("spell")) ftObj->erase("spell");
          }
        }
        Json::MergeObjects(updatedEntry, fullObj);
        *entry = std::move(updatedEntry);
      }

      std::string serialized = Json::Serialize(*rootVal, 2);
      auto verify = ParseProfileBundleJson(serialized);
      if (!verify) {
        return std::unexpected(verify.error());
      }
      return serialized;
    }

    return std::unexpected(ConfigError{ "no profile for " + FormatFormSpec(updated.projectile) });
  }

  inline IniParseResult ParseGlobalIni(std::string_view iniText)
  {
    IniParseResult result{};
    std::size_t pos = 0;
    while (pos < iniText.size()) {
      auto eol = iniText.find('\n', pos);
      if (eol == iniText.npos) {
        eol = iniText.size();
      }
      const std::string_view rawLine = iniText.substr(pos, eol - pos);
      pos = eol < iniText.size() ? eol + 1 : iniText.size();

      const auto commentPos = rawLine.find_first_of(";#");
      const auto text = Json::Trim(rawLine.substr(0, commentPos));
      if (text.empty() || text.front() == '[') {
        continue;
      }

      const auto eq = text.find('=');
      if (eq == text.npos) {
        result.warnings.push_back("INI line lacks '=': " + std::string(text));
        continue;
      }

      const auto key = Json::Trim(text.substr(0, eq));
      const auto value = Json::Trim(text.substr(eq + 1));

      std::uint32_t number{};
      const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
      if (ec != std::errc{} || ptr != value.data() + value.size()) {
        result.warnings.push_back("INI invalid integer for " + std::string(key) + ": " + std::string(value));
        continue;
      }

      if (key == "MaxActiveBirds" && number >= 1 && number <= Flight::kMaxActiveBirds) {
        result.limits.maxActiveBirds = number;
      } else if (key == "MaxPlayerPatrols" && number >= 1 && number <= Flight::kMaxActiveBirds) {
        result.limits.maxPlayerPatrols = number;
      } else if (key == "SlotsPerProjectile" && number >= 1 && number <= 256) {
        result.limits.slotsPerProjectile = number;
      } else if (key == "TotalSlots" && number >= 1 && number <= 2048) {
        result.limits.totalSlots = number;
      } else if (key == "ClonesPerFrame" && number >= 1 && number <= 32) {
        result.limits.clonesPerFrame = number;
      } else if (key == "CloneBudgetMs" && number >= 1 && number <= 100) {
        result.limits.cloneBudgetMs = static_cast<float>(number);
      } else if (key == "IdlePoolSeconds" && number >= 1 && number <= 3600) {
        result.limits.idlePoolSeconds = static_cast<float>(number);
      } else if (key == "VerboseLog" && number <= 1) {
        result.limits.verboseLog = number == 1;
      } else {
        result.warnings.push_back("INI unknown key or out-of-range value: " + std::string(key) + "=" + std::string(value));
      }
    }
    return result;
  }

  inline std::string SerializeGlobalIni(const GlobalLimits& limits)
  {
    const auto clampUint = [](std::uint32_t v, std::uint32_t lo, std::uint32_t hi) {
      return std::clamp(v, lo, hi);
    };
    const auto clampFloatToUint = [](float v, std::uint32_t lo, std::uint32_t hi) {
      if (!std::isfinite(v)) {
        return lo;
      }
      const long long rounded = static_cast<long long>(std::llround(v));
      if (rounded < static_cast<long long>(lo)) {
        return lo;
      }
      if (rounded > static_cast<long long>(hi)) {
        return hi;
      }
      return static_cast<std::uint32_t>(rounded);
    };

    std::string out;
    out.reserve(256);
    out += "[General]\r\n";
    out += "MaxActiveBirds = " + Json::FormatUint(clampUint(limits.maxActiveBirds, 1u, Flight::kMaxActiveBirds)) + "\r\n";
    out += "MaxPlayerPatrols = " + Json::FormatUint(clampUint(limits.maxPlayerPatrols, 1u, Flight::kMaxActiveBirds)) + "\r\n";
    out += "SlotsPerProjectile = " + Json::FormatUint(clampUint(limits.slotsPerProjectile, 1u, 256u)) + "\r\n";
    out += "TotalSlots = " + Json::FormatUint(clampUint(limits.totalSlots, 1u, 2048u)) + "\r\n";
    out += "ClonesPerFrame = " + Json::FormatUint(clampUint(limits.clonesPerFrame, 1u, 32u)) + "\r\n";
    out += "CloneBudgetMs = " + Json::FormatUint(clampFloatToUint(limits.cloneBudgetMs, 1u, 100u)) + "\r\n";
    out += "IdlePoolSeconds = " + Json::FormatUint(clampFloatToUint(limits.idlePoolSeconds, 1u, 3600u)) + "\r\n";
    out += std::string("VerboseLog = ") + (limits.verboseLog ? "1" : "0") + "\r\n";
    return out;
  }
}
