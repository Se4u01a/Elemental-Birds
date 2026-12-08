#include "Firebird/FirebirdBuilder.hpp"
#include "ProfileFile.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

import Firebird.Config;
import Firebird.FlightMath;
import Firebird.Json;
import Firebird.Navigation;
import Firebird.SpellMenu;
import Firebird.SpellPatch;

namespace
{
  namespace Cfg = Firebird::Config;
  namespace Patch = Firebird::Patch;

  int failures = 0;

  void Check(bool condition, std::string_view label)
  {
    if (!condition) {
      std::fprintf(stderr, "FAIL: %.*s\n", static_cast<int>(label.size()), label.data());
      ++failures;
    }
  }

  bool Near(float a, float b, float eps = 1.0e-3f)
  {
    return std::abs(a - b) <= eps;
  }

  void TestSpellMenu()
  {
    // Two effects can use the same projectile. Two spells can also share its profile.
    using Firebird::SpellMenu::Entry;
    std::vector entries{
      Entry{ 4, 10, "Ёлочный полёт" },
      Entry{ 4, 10, "Ёлочный полёт" },
      Entry{ 4, 11, "Ёлочный полёт" },
      Entry{ 7, 10, "Firebird" },
      Entry{ 8, 12, "Arc Ring" },
      Entry{ 9, 13, "" }
    };
    Firebird::SpellMenu::Finalize(entries);
    Check(entries.size() == 5, "index deduplicates effects while keeping distinct spell and projectile bindings");
    if (entries.size() != 5) {
      return;
    }
    Check(entries[0].label == "00000009" && entries[1].label == "Arc Ring" && entries[2].label == "Firebird",
      "unnamed forms get a fallback and spells are sorted by display name");
    Check(entries[3].label == "Елочный полет [00000004/0000000A]" &&
            entries[4].label == "Елочный полет [00000004/0000000B]",
      "missing Cyrillic glyphs are replaced and distinct bindings stay selectable");
  }

  void TestUpdateSingleProfile()
  {
    constexpr std::string_view original = R"({"projectiles":[
      {"projectile":"Test.esp|0x800","flight":{"turnRateDegPerSec":55}},
      {"projectile":"Test.esp|0x801","ghostTrail":{"enabled":true},"nodeAnimations":[{"node":"Rotor","samplesDeg":[0,15,0,-15]}]},
      {"projectile":"Test.esp|0x800","flight":{"turnRateDegPerSec":80},"wingAnimation":{"enabled":false},
        "ghostTrail":{"enabled":true,"hideBaseMesh":true},"fireTrail":{"enabled":true,"spell":"Test.esp|0x810"}}
    ]})";
    const auto parsed = Cfg::ParseProfilesJson(original);
    if (!parsed || parsed->size() != 3) {
      Check(false, "opens three profiles in one file");
      return;
    }
    auto active = parsed->back();
    active.flight.turnRateDegPerSec = 120.0f;
    active.flight.ignoreCollisionUntilImpact = true;
    active.flight.collisionEnableDistance = 205.0f;
    active.ghostTrail.enabled = false;
    active.ghostTrail.hideBaseMesh = false;
    active.fireTrail.enabled = false;
    const auto stored = Cfg::UpdateProfileJson(original, active);
    const auto updated = stored ? Cfg::ParseProfilesJson(*stored) : parsed;
    Check(stored && updated && updated->size() == 3 && updated->back().flight.turnRateDegPerSec == 120.0f,
      "save updates the last, active definition of the selected projectile");
    if (updated && updated->size() == 3) {
      const auto& tracks = (*updated)[1].nodeAnimations;
      Check(updated->front().flight.turnRateDegPerSec == 55.0f &&
              (*updated)[1].ghostTrail.enabled &&
              tracks.size() == 1 && tracks.front().samplesDeg == (*parsed)[1].nodeAnimations.front().samplesDeg,
        "save preserves other profiles and earlier definitions in the same file");
      const auto& saved = updated->back();
      Check(saved.flight.ignoreCollisionUntilImpact && Near(saved.flight.collisionEnableDistance, 205.0f) &&
              !saved.ghostTrail.enabled && !saved.ghostTrail.hideBaseMesh && !saved.fireTrail.enabled,
        "saved menu edits retain collision and trail settings when the profile is reloaded");
      Check(updated->back().wingAnimation.configured && !updated->back().wingAnimation.params.enabled &&
              !(*updated)[1].wingAnimation.configured,
        "wing controls remain available for the configured rig and absent for a node clip");
    }
    active.projectile.localFormId = 0x803;
    Check(!Cfg::UpdateProfileJson(original, active) && !Cfg::UpdateProfileJson("{", active),
      "save refuses to overwrite an invalid file or append a profile after its definition disappears");
  }

  void TestProfileFileReplacement()
  {
    const auto directory = std::filesystem::temp_directory_path() /
      (L"Firebird.ConfigTests." + std::to_wstring(::GetCurrentProcessId()));
    std::error_code error;
    if (!std::filesystem::create_directory(directory, error)) {
      Check(false, "creates an isolated directory for profile save tests");
      return;
    }

    const auto file = directory / "Spells.json";
    constexpr std::string_view original = R"({"projectiles":[]})";
    constexpr std::string_view edited = R"({"projectiles":[{"projectile":"Test.esp|0x800"}]})";
    {
      std::ofstream out(file, std::ios::binary);
      out << original;
      out.close();
      Check(out.good(), "seeds an existing profile file");
    }
    const auto readProfile = [&] {
      std::ifstream input(file, std::ios::binary);
      return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };

    const auto locked = ::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
      FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(locked != INVALID_HANDLE_VALUE, "opens the test profile without delete sharing");
    if (locked != INVALID_HANDLE_VALUE) {
      Check(static_cast<bool>(Firebird::ProfileFile::Replace(file, edited)), "reports a failed replacement");
      ::CloseHandle(locked);
      Check(readProfile() == original, "failed replacement leaves the original profile readable and unchanged");
    }

    Check(!Firebird::ProfileFile::Replace(file, edited) && readProfile() == edited,
      "atomically replaces a profile after the file can be replaced");
    Check(std::filesystem::remove(file, error) && !error, "cleans up the test profile file");
    Check(std::filesystem::remove(directory, error) && !error, "leaves no staging files after save or failure");
  }

  void TestFormSpecParsing()
  {
    const auto ok = Cfg::ParseFormSpec("FirebirdSpell.esp|0x000800");
    Check(ok.has_value() && ok->plugin == "FirebirdSpell.esp" && ok->localFormId == 0x800u,
      "parses standard Plugin.esp|0xFormID");
    if (ok) {
      Check(Cfg::FormatFormSpec(*ok) == "FirebirdSpell.esp|0x000800", "FormatFormSpec round-trips canonical hex");
    }

    const auto noPrefix = Cfg::ParseFormSpec("Skyrim.esm|012FCD");
    Check(noPrefix.has_value() && noPrefix->plugin == "Skyrim.esm" && noPrefix->localFormId == 0x012FCDu,
      "parses hex FormID without 0x prefix");

    Check(!Cfg::ParseFormSpec("FirebirdSpell.esp").has_value(), "rejects missing separator");
    Check(!Cfg::ParseFormSpec("NotAPlugin.txt|0x800").has_value(), "rejects non-plugin extension");
    Check(!Cfg::ParseFormSpec("FirebirdSpell.esp|0x0").has_value(), "rejects zero FormID");
    Check(!Cfg::ParseFormSpec("FirebirdSpell.esp|0x1000000").has_value(), "rejects FormID > 24 bits");
  }

  void TestValidSpecJson()
  {
    constexpr std::string_view kSpecSample = R"json({
  "projectiles": [
    {
      "projectile": "FirebirdSpell.esp|0x000800",
      "casterFilter": "Both",
      "flight": {
        "gravityScale": 0.0,
        "launchDelay": 0.12,
        "launchPitchOffsetDeg": 0.0,
        "maxFlightTime": 8.0,
        "noTargetTimeout": 3.0,
        "targetMode": "NearestHostile",
        "searchRadius": 3000.0,
        "turnRateDegPerSec": 240.0,
        "accelerateToSpeed": 1400.0,
        "meleeEngageDistance": 360.0,
        "meleeTurnMultiplier": 2.5,
        "meleeMinSpeed": 650.0
      },
      "fireTrail": {
        "enabled": true,
        "spell": "FirebirdSpell.esp|0x000810",
        "stepDistance": 140.0,
        "maxDrops": 0
      },
      "ghostTrail": {
        "enabled": true,
        "interval": 0.07,
        "lifetime": 0.45,
        "poolSlots": 16,
        "startColor": [1.0, 0.85, 0.25, 0.65],
        "endColor": [0.9, 0.12, 0.02, 0.0],
        "startIntensity": 3.5,
        "endIntensity": 0.8,
        "rimPower": 2.0
      },
      "wingAnimation": {
        "enabled": true,
        "axis": "Y",
        "frequencyHz": 1.96,
        "climbFrequencyBoost": 1.35,
        "innerAmplitudeDeg": 50.0,
        "outerAmplitudeDeg": 32.0,
        "outerBiasDeg": 10.0,
        "outerPhaseLagDeg": 42.0,
        "glideDivePitchDeg": 38.0,
        "bankMaxDeg": 35.0,
        "bodyNode": "BirdOPreyBody01",
        "leftInnerNode": "bopWingL05",
        "leftOuterNode": "bopWingL06",
        "rightInnerNode": "bopWingR05",
        "rightOuterNode": "bopWingR06"
      },
      "avoidance": {
        "enabled": true,
        "probeDistance": 420.0,
        "clearanceRadius": 52.0,
        "probeInterval": 0.05,
        "avoidanceTurnBoost": 1.85,
        "minGroundClearance": 100.0,
        "diveDistance": 260.0,
        "navmeshEnabled": true,
        "navmeshFlightHeight": 105.0,
        "navmeshRepathInterval": 0.30,
        "navmeshMaxNodes": 1536
      }
    },
    {
      "projectile": "FirebirdSpell.esp|0x000860",
      "casterFilter": "Both",
      "fireTrail": {
        "enabled": true,
        "spell": "FirebirdSpell.esp|0x000830",
        "stepDistance": 140.0,
        "maxDrops": 0
      },
      "ghostTrail": {
        "enabled": true,
        "interval": 0.055,
        "lifetime": 0.45,
        "poolSlots": 16,
        "startColor": [0.75, 0.95, 1.0, 0.70],
        "endColor": [0.08, 0.30, 0.95, 0.0],
        "startIntensity": 3.5,
        "endIntensity": 0.9,
        "rimPower": 2.2
      },
      "wingAnimation": {
        "enabled": true,
        "axis": "Y",
        "frequencyHz": 1.96,
        "bodyNode": "BirdOPreyBody01",
        "leftInnerNode": "bopWingL05",
        "leftOuterNode": "bopWingL06",
        "rightInnerNode": "bopWingR05",
        "rightOuterNode": "bopWingR06"
      }
    }
  ]
})json";

    const auto parsed = Cfg::ParseProfilesJson(kSpecSample);
    Check(parsed.has_value(), "parses valid SPEC JSON without error");
    if (!parsed) {
      std::fprintf(stderr, "  error: %s\n", parsed.error().message.c_str());
      return;
    }

    Check(parsed->size() == 2, "produces two projectile profiles (Firebird + FrostBird)");
    const auto& p = (*parsed)[0];
    Check(p.projectile.plugin == "FirebirdSpell.esp" && p.projectile.localFormId == 0x800u, "projectile FormSpec matches");
    Check(p.casterFilter == Cfg::CasterFilter::Both, "casterFilter matches");
    Check(p.targetMode == Cfg::TargetMode::NearestHostile, "targetMode matches");
    Check(Near(p.flight.gravityScale, 0.0f) && Near(p.flight.launchDelay, 0.12f) && Near(p.flight.launchPitchOffsetDeg, 0.0f),
      "flight launch settings match");
    Check(Near(p.flight.maxFlightTime, 8.0f) && Near(p.flight.noTargetTimeout, 3.0f) &&
            Near(p.flight.searchRadius, 3000.0f) && Near(p.flight.turnRateDegPerSec, 240.0f),
      "flight homing settings match");
    Check(Near(p.flight.accelerateToSpeed, 1400.0f) && Near(p.flight.meleeEngageDistance, 360.0f) &&
            Near(p.flight.meleeTurnMultiplier, 2.5f) && Near(p.flight.meleeMinSpeed, 650.0f),
      "flight speed and melee settings match");
    Check(p.fireTrail.enabled && p.fireTrail.spell.has_value() && p.fireTrail.spell->localFormId == 0x810u,
      "fireTrail spell matches");
    Check(Near(p.fireTrail.stepDistance, 140.0f) && p.fireTrail.maxDrops == 0u, "fireTrail unlimited maxDrops=0 matches");
    Check(p.ghostTrail.enabled && Near(p.ghostTrail.interval, 0.07f) && Near(p.ghostTrail.lifetime, 0.45f) && p.ghostTrail.poolSlots == 16u,
      "ghostTrail timings match");
    Check(Near(p.ghostTrail.gradient.startColor.g, 0.85f) && Near(p.ghostTrail.gradient.endColor.r, 0.9f),
      "ghostTrail gradient colors match");
    Check(Near(p.ghostTrail.gradient.startIntensity, 3.5f) && Near(p.ghostTrail.gradient.endIntensity, 0.8f) &&
            Near(p.ghostTrail.gradient.rimPower, 2.0f),
      "ghostTrail intensities match");
    Check(p.wingAnimation.params.enabled && p.wingAnimation.params.axis == Firebird::Flight::RotationAxis::Y &&
            Near(p.wingAnimation.params.frequencyHz, 1.96f) && Near(p.wingAnimation.params.bankMaxDeg, 35.0f),
      "wingAnimation params match");
    Check(p.wingAnimation.leftInnerNode == "bopWingL05" && p.wingAnimation.rightOuterNode == "bopWingR06",
      "wingAnimation node names match");
    Check(p.avoidance.enabled && Near(p.avoidance.probeDistance, 420.0f) && Near(p.avoidance.clearanceRadius, 52.0f) &&
            Near(p.avoidance.avoidanceTurnBoost, 1.85f) && Near(p.avoidance.minGroundClearance, 100.0f) &&
            Near(p.avoidance.diveDistance, 260.0f) && p.avoidance.navmeshEnabled &&
            Near(p.avoidance.navmeshFlightHeight, 105.0f) && p.avoidance.navmeshMaxNodes == 1536u,
      "avoidance params match");

    const auto& frost = (*parsed)[1];
    Check(frost.projectile.plugin == "FirebirdSpell.esp" && frost.projectile.localFormId == 0x860u, "FrostBird projectile FormSpec matches");
    Check(frost.fireTrail.enabled && frost.fireTrail.spell.has_value() && frost.fireTrail.spell->localFormId == 0x830u,
      "FrostBird trail spell matches");
    Check(Near(frost.ghostTrail.gradient.startColor.b, 1.0f) && Near(frost.ghostTrail.gradient.endColor.b, 0.95f) &&
            Near(frost.ghostTrail.gradient.rimPower, 2.2f),
      "FrostBird icy ghost gradient matches");
    Check(frost.wingAnimation.bodyNode == "BirdOPreyBody01" && frost.wingAnimation.leftInnerNode == "bopWingL05" &&
            frost.wingAnimation.rightOuterNode == "bopWingR06",
      "FrostBird hawk wing node names match");
  }

  void TestJsonAndIniRoundTripSerialization()
  {
    Cfg::ProjectileProfile orig{};
    orig.projectile = { "FirebirdSpell.esp", 0x000800u };
    orig.casterFilter = Cfg::CasterFilter::Player;
    orig.targetMode = Cfg::TargetMode::Nearest;
    orig.flight.noTargetTimeout = 2.75f;
    orig.flight.playerFlightMode = Firebird::Flight::PlayerFlightMode::Patrol;
    orig.flight.meleeEngageDistance = 400.0f;
    orig.flight.meleeTurnMultiplier = 3.1f;
    orig.flight.meleeMinSpeed = 580.0f;
    orig.fireTrail.enabled = true;
    orig.fireTrail.spell = Cfg::FormSpec{ "FirebirdSpell.esp", 0x000810u };
    orig.fireTrail.stepDistance = 125.0f;
    orig.fireTrail.maxDrops = 0u;
    orig.ghostTrail.enabled = true;
    orig.ghostTrail.hideBaseMesh = true;
    orig.ghostTrail.mode = Firebird::Coverage::GhostTrailMode::SmoothPhantom;
    orig.ghostTrail.interval = 0.055f;
    orig.ghostTrail.lifetime = 0.5f;
    orig.ghostTrail.poolSlots = 12u;
    orig.ghostTrail.phantomCount = 3u;
    orig.ghostTrail.phantomBaseDelay = 0.04f;
    orig.ghostTrail.phantomDelayStep = 0.06f;
    orig.ghostTrail.phantomFadeOut = 0.35f;
    orig.wingAnimation.params.enabled = true;
    orig.wingAnimation.params.frequencyHz = 1.96f;
    orig.avoidance.minGroundClearance = 100.0f;
    orig.avoidance.diveDistance = 240.0f;
    orig.avoidance.navmeshMaxNodes = 1536u;
    orig.avoidance.verticalVaultEnabled = false;
    orig.avoidance.vaultMinCeiling = 210.0f;
    orig.avoidance.dubinsOvershootEnabled = true;
    orig.avoidance.dubinsTurnMargin = 1.15f;

    Cfg::ProjectileProfile shock{};
    shock.projectile = { "FirebirdSpell.esp", 0x000870u };
    shock.fireTrail.enabled = true;
    shock.fireTrail.spell = Cfg::FormSpec{ "FirebirdSpell.esp", 0x000880u };
    shock.fireTrail.maxDrops = 18u;
    shock.wingAnimation.params.enabled = true;

    const std::vector<Cfg::ProjectileProfile> pair{ orig, shock };
    const std::string json = Cfg::SerializeProfilesJson(pair);
    Check(json.find('\r') == std::string::npos, "serialized JSON uses LF-only line endings");

    const auto reparsed = Cfg::ParseProfilesJson(json);
    Check(reparsed.has_value() && reparsed->size() == 2, "serialized multi-profile JSON re-parses cleanly");
    if (reparsed && reparsed->size() == 2) {
      const auto& p = (*reparsed)[0];
      Check(p.projectile == orig.projectile, "round-trip preserves projectile FormSpec");
      Check(p.casterFilter == orig.casterFilter && p.targetMode == orig.targetMode, "round-trip preserves enums");
      Check(Near(p.flight.noTargetTimeout, 2.75f) && Near(p.flight.meleeEngageDistance, 400.0f) &&
              Near(p.flight.meleeTurnMultiplier, 3.1f) && Near(p.flight.meleeMinSpeed, 580.0f),
        "round-trip preserves flight tuning");
      Check(p.flight.playerFlightMode == Firebird::Flight::PlayerFlightMode::Patrol &&
              (*reparsed)[1].flight.playerFlightMode == Firebird::Flight::PlayerFlightMode::Timed,
        "round-trip preserves each profile's player flight mode");
      Check(p.fireTrail.enabled && p.fireTrail.spell == orig.fireTrail.spell && p.fireTrail.maxDrops == 0u,
        "round-trip preserves unlimited fireTrail (maxDrops=0)");
      Check(p.ghostTrail.enabled &&
              p.ghostTrail.hideBaseMesh &&
              p.ghostTrail.mode == Firebird::Coverage::GhostTrailMode::SmoothPhantom &&
              Near(p.ghostTrail.interval, 0.055f) && p.ghostTrail.poolSlots == 12u &&
              p.ghostTrail.phantomCount == 3u && Near(p.ghostTrail.phantomBaseDelay, 0.04f) &&
              Near(p.ghostTrail.phantomDelayStep, 0.06f) && Near(p.ghostTrail.phantomFadeOut, 0.35f),
        "round-trip preserves ghostTrail and SmoothPhantom params");
      Check(p.wingAnimation.params.enabled && Near(p.wingAnimation.params.frequencyHz, 1.96f),
        "round-trip preserves wingAnimation");
      Check(Near(p.avoidance.minGroundClearance, 100.0f) && Near(p.avoidance.diveDistance, 240.0f) &&
              p.avoidance.navmeshMaxNodes == 1536u && !p.avoidance.verticalVaultEnabled &&
              Near(p.avoidance.vaultMinCeiling, 210.0f) && p.avoidance.dubinsOvershootEnabled &&
              Near(p.avoidance.dubinsTurnMargin, 1.15f),
        "round-trip preserves avoidance including VerticalVault and Dubins params");

      const auto& p2 = (*reparsed)[1];
      Check(p2.projectile == shock.projectile && p2.fireTrail.spell == shock.fireTrail.spell &&
              p2.fireTrail.maxDrops == 18u,
        "round-trip preserves second profile (LightningBird)");
    }

    Cfg::GlobalLimits lim{};
    lim.maxActiveBirds = 20u;
    lim.maxPlayerPatrols = 4u;
    lim.slotsPerProjectile = 14u;
    lim.totalSlots = 80u;
    lim.clonesPerFrame = 3u;
    lim.cloneBudgetMs = 6.0f;
    lim.idlePoolSeconds = 25.0f;
    lim.verboseLog = true;

    const std::string ini = Cfg::SerializeGlobalIni(lim);
    Check(ini.find("\r\n") != std::string::npos, "serialized INI uses CRLF line endings");
    const auto parsedIni = Cfg::ParseGlobalIni(ini);
    Check(parsedIni.warnings.empty(), "serialized INI parses with zero warnings");
    Check(parsedIni.limits.maxActiveBirds == 20u && parsedIni.limits.maxPlayerPatrols == 4u &&
            parsedIni.limits.slotsPerProjectile == 14u &&
            parsedIni.limits.totalSlots == 80u && parsedIni.limits.clonesPerFrame == 3u &&
            Near(parsedIni.limits.cloneBudgetMs, 6.0f) && Near(parsedIni.limits.idlePoolSeconds, 25.0f) &&
            parsedIni.limits.verboseLog,
      "serialized INI round-trips all global limits");
  }

  void TestPlayerFlightModeMigration()
  {
    using Firebird::Flight::PlayerFlightMode;
    const auto parsed = Cfg::ParseProfilesJson(R"({"projectiles":[
      {"projectile":"A.esp|0x800","flight":{"continueInPlayerCombat":true}},
      {"projectile":"A.esp|0x801","flight":{"continueInPlayerCombat":false}},
      {"projectile":"A.esp|0x802","flight":{"continueInPlayerCombat":true,"playerFlightMode":"Patrol"}}
    ]})");
    Check(parsed && parsed->size() == 3, "profiles with the legacy combat flight flag parse");
    if (parsed && parsed->size() == 3) {
      Check((*parsed)[0].flight.playerFlightMode == PlayerFlightMode::Combat &&
              (*parsed)[1].flight.playerFlightMode == PlayerFlightMode::Timed &&
              (*parsed)[2].flight.playerFlightMode == PlayerFlightMode::Patrol,
        "legacy booleans migrate and the explicit mode takes precedence");
      const auto saved = Cfg::ParseProfilesJson(Cfg::SerializeProfilesJson(*parsed));
      Check(saved && saved->size() == 3 && saved->front().flight.playerFlightMode == PlayerFlightMode::Combat,
        "migrated combat mode survives saving the profile");
    }
  }

  void TestInvalidJsonRejected()
  {
    Check(!Cfg::ParseProfilesJson("{ bad json").has_value(), "rejects malformed JSON");
    Check(!Cfg::ParseProfilesJson("{}").has_value(), "rejects missing projectiles array");

    // Out-of-range searchRadius
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","flight":{"searchRadius":1.0}}]})").has_value(),
      "rejects out-of-range searchRadius");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","flight":{"continueInPlayerCombat":"true"}}]})").has_value(),
      "rejects a non-boolean legacy combat flight flag");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","flight":{"playerFlightMode":"Hover"}}]})").has_value() &&
          !Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","flight":{"playerFlightMode":true}}]})").has_value(),
      "rejects unknown and non-string player flight modes");

    // Out-of-range noTargetTimeout and meleeTurnMultiplier
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","flight":{"noTargetTimeout":-1.0}}]})").has_value(),
      "rejects negative noTargetTimeout");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","flight":{"meleeTurnMultiplier":0.5}}]})").has_value(),
      "rejects meleeTurnMultiplier < 1.0");

    // Enabled fireTrail without spell
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","fireTrail":{"enabled":true}}]})").has_value(),
      "rejects enabled fireTrail missing spell");

    // Invalid color channel > 1.0
    Check(!Cfg::ParseProfilesJson(
            R"({"projectiles":[{"projectile":"A.esp|0x800","ghostTrail":{"enabled":true,"startColor":[1.5,0.0,0.0,1.0]}}]})")
             .has_value(),
      "rejects color channel > 1.0");

    // Unknown casterFilter
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","casterFilter":"Dragon"}]})").has_value(),
      "rejects unknown casterFilter");

    // Unknown wingAnimation axis
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","wingAnimation":{"enabled":true,"axis":"W"}}]})").has_value(),
      "rejects unknown wingAnimation axis");

    // Out-of-range avoidance fields
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","avoidance":{"probeDistance":5.0}}]})").has_value(),
      "rejects out-of-range avoidance probeDistance");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","avoidance":{"minGroundClearance":-5.0}}]})").has_value(),
      "rejects negative minGroundClearance");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","avoidance":{"diveDistance":10.0}}]})").has_value(),
      "rejects out-of-range diveDistance");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","avoidance":{"navmeshMaxNodes":99999}}]})").has_value(),
      "rejects out-of-range avoidance navmeshMaxNodes");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","ghostTrail":{"enabled":true,"mode":"Teleport"}}]})").has_value(),
      "rejects unknown ghostTrail mode");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","ghostTrail":{"enabled":true,"phantomCount":12}}]})").has_value(),
      "rejects out-of-range phantomCount");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","avoidance":{"dubinsTurnMargin":0.1}}]})").has_value(),
      "rejects out-of-range dubinsTurnMargin");
  }

  void TestNodeAnimations()
  {
    const auto parsed = Cfg::ParseProfilesJson(R"({"projectiles":[{
      "projectile":"Test.esp|0x800",
      "nodeAnimations":[
        {"node":"Rotor","axis":"z","frequencyHz":2.5},
        {"node":"Tail","amplitudeDeg":35}
      ]
    }]})");
    Check(parsed && parsed->size() == 1, "accepts a managed projectile with node animations");
    if (parsed && parsed->size() == 1) {
      const auto roundTrip = Cfg::ParseProfilesJson(Cfg::SerializeProfilesJson(*parsed));
      Check(roundTrip && roundTrip->size() == 1, "serialized node animation profile parses");
      if (roundTrip && roundTrip->size() == 1) {
        const auto& profile = roundTrip->front();
        const auto& animations = profile.nodeAnimations;
        Check(!profile.wingAnimation.params.enabled, "node animations work without wing animation");
        Check(animations.size() == 2, "round-trip preserves both node animations");
        if (animations.size() == 2) {
          using Firebird::Flight::RotationAxis;
          Check(animations[0].node == "Rotor" && animations[0].axis == RotationAxis::Z &&
                  Near(animations[0].frequencyHz, 2.5f) && !animations[0].amplitudeDeg,
            "round-trip preserves continuous rotation settings");
          Check(animations[1].node == "Tail" && animations[1].axis == RotationAxis::Y &&
                  Near(animations[1].frequencyHz, 1.0f) && animations[1].amplitudeDeg == 35.0f,
            "round-trip preserves oscillation settings and fills defaults");
        }
      }
    }

    constexpr std::string_view invalid[] = {
      "{}",
      "[0]",
      R"([{"axis":"X"}])",
      R"([{"node":" \t"}])",
      R"([{"node":"Rotor\u0000"}])",
      R"([{"node":"Rotor"},{"node":"rotor"}])",
      R"([{"node":"Rotor","axis":"W"}])",
      R"([{"node":"Rotor","samplesDeg":[1]}])",
      R"([{"node":"Rotor","samplesDeg":[0,361]}])",
      R"([{"node":"Rotor","samplesDeg":[0,20],"amplitudeDeg":5}])",
      R"([{"node":"Rotor","frequencyHz":0}])",
      R"([{"node":"Rotor","amplitudeDeg":181}])"
    };
    for (const auto nodes : invalid) {
      std::string json = R"({"projectiles":[{"projectile":"Test.esp|0x800","nodeAnimations":)";
      json += nodes;
      json += "}]}";
      Check(!Cfg::ParseProfilesJson(json), nodes);
    }
  }

  void TestPresetsAndExtends()
  {
    constexpr std::string_view kPresetDoc = R"json({
  "schemaVersion": 2,
  "presets": {
    "baseHoming": {
      "flight": {
        "turnRateDegPerSec": 150.0,
        "searchRadius": 2800.0,
        "playerFlightMode": "Patrol"
      },
      "avoidance": {
        "enabled": true,
        "minGroundClearance": 95.0
      }
    },
    "fastFire": {
      "extends": "baseHoming",
      "flight": {
        "accelerateToSpeed": 1550.0
      },
      "ghostTrail": {
        "enabled": true,
        "phantomCount": 4
      }
    }
  },
  "projectiles": [
    {
      "projectile": "MyMod.esp|0x800",
      "extends": ["fastFire"],
      "flight": {
        "turnRateDegPerSec": 210.0
      }
    }
  ]
})json";

    const auto bundle = Cfg::ParseProfileBundleJson(kPresetDoc);
    Check(bundle.has_value() && bundle->projectiles.size() == 1, "parses schemaVersion 2 with nested presets/extends");
    if (bundle && bundle->projectiles.size() == 1) {
      const auto& p = bundle->projectiles.front();
      Check(Near(p.flight.turnRateDegPerSec, 210.0f), "local entry overrides preset flight.turnRateDegPerSec");
      Check(Near(p.flight.searchRadius, 2800.0f), "nested base preset flight.searchRadius inherited");
      Check(Near(p.flight.accelerateToSpeed, 1550.0f), "intermediate preset accelerateToSpeed inherited");
      Check(p.flight.playerFlightMode == Firebird::Flight::PlayerFlightMode::Patrol, "base preset playerFlightMode inherited");
      Check(p.ghostTrail.enabled && p.ghostTrail.phantomCount == 4u, "intermediate preset ghostTrail inherited");
      Check(p.avoidance.enabled && Near(p.avoidance.minGroundClearance, 95.0f), "base preset avoidance inherited");
    }

    // Reject unknown preset
    Check(!Cfg::ParseProfileBundleJson(R"({"presets":{},"projectiles":[{"projectile":"A.esp|0x800","extends":"missing"}]})").has_value(),
      "rejects unknown preset name");

    // Reject cyclic preset inheritance
    Check(!Cfg::ParseProfileBundleJson(
            R"({"presets":{"a":{"extends":"b"},"b":{"extends":"a"}},"projectiles":[{"projectile":"A.esp|0x800","extends":"a"}]})")
             .has_value(),
      "rejects cyclic preset inheritance");
  }

  void TestGuardianBundleParsing()
  {
    constexpr std::string_view kGuardiansDoc = R"json({
  "schemaVersion": 2,
  "guardians": [
    {
      "enhancementSpell": "MyMod.esp|0x810",
      "enhancementEffect": "MyMod.esp|0x811",
      "attackSpell": "MyMod.esp|0x812",
      "guardianProjectile": "MyMod.esp|0x813",
      "quotaGlobal": "MyMod.esp|0x814",
      "spawnInterval": 1.75,
      "enemyRadius": 1800.0
    },
    {
      "enhancementEffect": "MyMod.esp|0x820",
      "attackSpell": "MyMod.esp|0x821"
    }
  ]
})json";

    const auto bundle = Cfg::ParseProfileBundleJson(kGuardiansDoc);
    Check(bundle.has_value() && bundle->guardians.size() == 2, "parses guardian-only bundle with optional fields");
    if (bundle && bundle->guardians.size() == 2) {
      const auto& g0 = bundle->guardians[0];
      Check(g0.enhancementEffect == Cfg::FormSpec{ "MyMod.esp", 0x811u } &&
              g0.attackSpell == Cfg::FormSpec{ "MyMod.esp", 0x812u } &&
              g0.enhancementSpell == Cfg::FormSpec{ "MyMod.esp", 0x810u } &&
              g0.guardianProjectile == Cfg::FormSpec{ "MyMod.esp", 0x813u } &&
              g0.quotaGlobal == Cfg::FormSpec{ "MyMod.esp", 0x814u } &&
              Near(g0.spawnInterval, 1.75f) && Near(g0.enemyRadius, 1800.0f),
        "guardian[0] preserves all explicit FormSpecs and custom cadence/radius");

      const auto& g1 = bundle->guardians[1];
      Check(!g1.enhancementSpell && !g1.guardianProjectile && !g1.quotaGlobal &&
              Near(g1.spawnInterval, 3.0f) && Near(g1.enemyRadius, 1200.0f),
        "guardian[1] fills default interval=3.0s and enemyRadius=1200u");
    }

    // Invalid guardian ranges rejected
    Check(!Cfg::ParseProfileBundleJson(
            R"({"guardians":[{"enhancementEffect":"A.esp|0x800","attackSpell":"A.esp|0x801","spawnInterval":0.01}]})")
             .has_value(),
      "rejects guardian spawnInterval < 0.1s");
    Check(!Cfg::ParseProfileBundleJson(
            R"({"guardians":[{"enhancementEffect":"A.esp|0x800","attackSpell":"A.esp|0x801","enemyRadius":-10}]})")
             .has_value(),
      "rejects negative guardian enemyRadius");
  }

  void TestSingleProfileAndBuilderRoundTrip()
  {
    Firebird::SDK::ProfileBuilder builder;
    builder
      .CasterFilter("Player")
      .TurnRate(195.0f)
      .Speed(1250.0f)
      .PlayerFlightMode(FirebirdPlayerFlightMode_Combat)
      .Avoidance(true, true)
      .GroundSkim(85.0f, 210.0f)
      .GhostTrail(true, "SmoothPhantom", 3, false)
      .GhostColors({ 0.2f, 0.9f, 1.0f, 0.8f }, { 0.0f, 0.2f, 0.8f, 0.0f }, 3.2f, 0.6f, 2.1f);

    const std::string builtJson = builder.BuildJson();
    const auto parsed = Cfg::ParseSingleProfileJson(builtJson, Cfg::FormSpec{ "MyMod.esp", 0x800u });
    Check(parsed.has_value(), "ProfileBuilder::BuildJson parses cleanly via ParseSingleProfileJson");
    if (!parsed) {
      std::fprintf(stderr, "  builder parse error: %s\n", parsed.error().message.c_str());
      return;
    }
    Check(parsed->casterFilter == Cfg::CasterFilter::Player &&
            Near(parsed->flight.turnRateDegPerSec, 195.0f) &&
            Near(parsed->flight.accelerateToSpeed, 1250.0f) &&
            parsed->flight.playerFlightMode == Firebird::Flight::PlayerFlightMode::Combat &&
            parsed->ghostTrail.enabled && parsed->ghostTrail.phantomCount == 3u,
      "ParseSingleProfileJson preserves all ProfileBuilder fields");

    const auto patched = Cfg::PatchSingleProfileJson(*parsed, R"({"flight":{"turnRateDegPerSec":260.0}})");
    Check(patched.has_value(), "PatchSingleProfileJson merges partial JSON cleanly");
    if (patched) {
      Check(Near(patched->flight.turnRateDegPerSec, 260.0f) && Near(patched->flight.accelerateToSpeed, 1250.0f),
        "PatchSingleProfileJson updates target field while preserving untouched fields");
      const std::string exported = Cfg::SerializeSingleProfileJson(*patched);
      const auto reimported = Cfg::ParseSingleProfileJson(exported);
      Check(reimported.has_value() && Near(reimported->flight.turnRateDegPerSec, 260.0f),
        "SerializeSingleProfileJson round-trips cleanly");
    }
  }

  void TestSpellPatchParsingAndValidation()
  {
    constexpr std::string_view kPatchJson = R"json({
  "schemaVersion": 1,
  "spells": [
    {
      "target": "Skyrim.esm|0x01C789",
      "costOverride": 35,
      "chargeTime": 0.25,
      "ignoreResistance": true,
      "effects": [
        { "op": "modify", "index": 0, "magnitude": 85.0, "area": 18, "duration": 2 },
        { "op": "add", "effect": "Skyrim.esm|0x0153D3", "magnitude": 0.5, "duration": 1 },
        { "op": "remove", "index": 2 },
        { "op": "replaceBase", "index": 0, "effect": "FirebirdSpell.esp|0x802", "magnitude": 70.0 }
      ]
    }
  ],
  "magicEffects": [
    {
      "target": "FirebirdSpell.esp|0x802",
      "baseCost": 1.2,
      "taperWeight": 0.5,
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
})json";

    const auto parsed = Patch::ParsePatchDocumentJson(kPatchJson);
    Check(static_cast<bool>(parsed) && parsed.document.has_value(), "parses valid SpellPatch document");
    if (parsed && parsed.document) {
      const auto& doc = *parsed.document;
      Check(static_cast<bool>(Patch::ValidatePatchDocument(doc)), "ValidatePatchDocument accepts valid document");
      Check(doc.spells.size() == 1 && doc.spells[0].effects.size() == 4, "parses spell edit and all 4 effect ops");
      Check(doc.spells[0].costOverride == 35 && doc.spells[0].ignoreResistance == true, "parses spell data overrides");
      Check(doc.magicEffects.size() == 1 && doc.magicEffects[0].explosion.has_value() &&
              !doc.magicEffects[0].explosion->IsValid(),
        "null MGEF explosion parses as explicit clear sentinel");
      Check(doc.projectiles.size() == 1 && Near(*doc.projectiles[0].speed, 1500.0f), "parses projectile data edit");
      Check(doc.explosions.size() == 1 && Near(*doc.explosions[0].radius, 260.0f), "parses explosion data edit");
    }

    // Invalid patch documents rejected
    Check(!Patch::ParsePatchDocumentJson(R"({"spells":[{"target":"bad"}]})"),
      "rejects invalid FormSpec in spell patch");
    Check(!Patch::ParsePatchDocumentJson(R"({"spells":[{"target":"Skyrim.esm|0x1","costOverride":-5}]})"),
      "rejects negative costOverride");
    Check(!Patch::ParsePatchDocumentJson(R"({"projectiles":[{"target":"Skyrim.esm|0x1","speed":-10}]})"),
      "rejects negative projectile speed");
    Check(!Patch::ParsePatchDocumentJson(R"({"spells":[{"target":"Skyrim.esm|0x1","effects":[{"op":"add"}]}]})"),
      "rejects effect add without effect FormSpec");
  }

  void TestGlobalIniParsing()
  {
    constexpr std::string_view kIni =
      "[General]\n"
      "; comment line\n"
      "MaxActiveBirds = 24\n"
      "MaxPlayerPatrols = 5\n"
      "SlotsPerProjectile = 12\n"
      "TotalSlots = 48\n"
      "ClonesPerFrame = 2\n"
      "CloneBudgetMs = 6\n"
      "IdlePoolSeconds = 20\n"
      "VerboseLog = 1\n"
      "UnknownKey = 99\n";

    const auto parsed = Cfg::ParseGlobalIni(kIni);
    Check(parsed.limits.maxActiveBirds == 24u, "MaxActiveBirds parsed");
    Check(parsed.limits.maxPlayerPatrols == 5u, "MaxPlayerPatrols parsed");
    Check(parsed.limits.slotsPerProjectile == 12u, "SlotsPerProjectile parsed");
    Check(parsed.limits.totalSlots == 48u, "TotalSlots parsed");
    Check(parsed.limits.clonesPerFrame == 2u, "ClonesPerFrame parsed");
    Check(Near(parsed.limits.cloneBudgetMs, 6.0f), "CloneBudgetMs parsed");
    Check(Near(parsed.limits.idlePoolSeconds, 20.0f), "IdlePoolSeconds parsed");
    Check(parsed.limits.verboseLog, "VerboseLog parsed");
    Check(parsed.warnings.size() == 1, "unknown key produces exactly one warning");
    const auto legacy = Cfg::ParseGlobalIni("[General]\nMaxActiveBirds = 16\n");
    Check(legacy.limits.maxPlayerPatrols == 6u && legacy.warnings.empty(), "legacy INI uses the default patrol cap");
    const auto invalid = Cfg::ParseGlobalIni("[General]\nMaxPlayerPatrols = 0\n");
    Check(invalid.limits.maxPlayerPatrols == 6u && invalid.warnings.size() == 1, "zero patrol cap is out of range");
  }

  std::filesystem::path FindBundledProfile(std::string_view filename)
  {
    std::filesystem::path probe = std::filesystem::current_path();
    for (int depth = 0; depth < 6; ++depth) {
      const auto candidate = probe / "config" / "Firebird" / filename;
      if (std::filesystem::is_regular_file(candidate)) {
        return candidate;
      }
      if (!probe.has_parent_path() || probe.parent_path() == probe) {
        break;
      }
      probe = probe.parent_path();
    }
    return {};
  }

  void TestProductionFirebirdSpellJson()
  {
    std::ifstream in(FindBundledProfile("FirebirdSpell.json"), std::ios::binary);
    Check(static_cast<bool>(in), "opens production config/Firebird/FirebirdSpell.json");
    if (!in) {
      return;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto parsed = Cfg::ParseProfilesJson(text);
    Check(parsed.has_value(), "production FirebirdSpell.json parses cleanly");
    if (!parsed) {
      std::fprintf(stderr, "  error: %s\n", parsed.error().message.c_str());
      return;
    }
    Check(parsed->size() == 3, "production FirebirdSpell.json defines 3 elemental hawk profiles");
    if (parsed->size() == 3) {
      Check((*parsed)[0].projectile.localFormId == 0x800u &&
              (*parsed)[0].fireTrail.spell.has_value() && (*parsed)[0].fireTrail.spell->localFormId == 0x810u,
        "profile 0 is Firebird (0x800 -> fire trail 0x810)");
      Check((*parsed)[1].projectile.localFormId == 0x860u &&
              (*parsed)[1].fireTrail.spell.has_value() && (*parsed)[1].fireTrail.spell->localFormId == 0x830u,
        "profile 1 is FrostBird (0x860 -> frost trail 0x830)");
      Check((*parsed)[2].projectile.localFormId == 0x870u &&
              (*parsed)[2].fireTrail.spell.has_value() && (*parsed)[2].fireTrail.spell->localFormId == 0x880u,
        "profile 2 is LightningBird (0x870 -> shock trail 0x880)");
      const auto& fire = (*parsed)[0].ghostTrail.gradient;
      Check(fire.startColor.r > fire.startColor.g && fire.startColor.g > fire.startColor.b &&
              fire.endColor.g < fire.startColor.g && fire.endColor.a == 0.0f &&
              fire.startIntensity >= (*parsed)[2].ghostTrail.gradient.startIntensity,
        "Firebird echoes start bright amber and cool to transparent embers");
      for (const auto& prof : *parsed) {
        Check(prof.flight.playerFlightMode == Firebird::Flight::PlayerFlightMode::Patrol,
          "all 3 elemental birds patrol around the player");
        Check(prof.ghostTrail.enabled && prof.ghostTrail.mode == Firebird::Coverage::GhostTrailMode::SmoothPhantom &&
                prof.ghostTrail.phantomCount == 3u,
          "all 3 elemental birds default to SmoothPhantom (3 echoes)");
        Check(Near(prof.flight.launchPitchOffsetDeg, 0.0f) && Near(prof.flight.launchDelay, 0.22f) &&
                Near(prof.flight.turnRateDegPerSec, 125.0f) && Near(prof.flight.meleeTurnMultiplier, 1.60f),
          "all 3 elemental birds launch level like a fireball with smooth homing rates");
        Check(prof.fireTrail.maxDrops == 0u,
          "all 3 elemental birds use continuous full-flight ground trail (maxDrops=0)");
        Check(Near(prof.avoidance.minGroundClearance, 100.0f) && Near(prof.avoidance.avoidanceTurnBoost, 1.45f) &&
                prof.avoidance.verticalVaultEnabled && prof.avoidance.dubinsOvershootEnabled,
          "all 3 elemental birds use 100u ground-skim clearance with smooth avoidance boost");
        Check(prof.nodeAnimations.empty(), "legacy profiles leave node animation disabled");
        Check(prof.wingAnimation.params.enabled && prof.wingAnimation.bodyNode == "BirdOPreyBody01" &&
                prof.wingAnimation.leftInnerNode == "bopWingL05" &&
                prof.wingAnimation.rightOuterNode == "bopWingR06",
          "all 3 elemental birds use hawk wing nodes");
      }
    }
  }

  void TestProductionEmberDrakeJson()
  {
    std::ifstream in(FindBundledProfile("EmberDrake.json"), std::ios::binary);
    Check(static_cast<bool>(in), "opens production config/Firebird/EmberDrake.json");
    if (!in) {
      return;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto parsed = Cfg::ParseProfilesJson(text);
    Check(parsed.has_value() && parsed->size() == 1, "production EmberDrake.json defines one profile");
    if (!parsed || parsed->size() != 1) {
      return;
    }
    const auto saved = Cfg::ParseProfilesJson(Cfg::SerializeProfilesJson(*parsed));
    Check(saved && saved->size() == 1 && !saved->front().nodeAnimations.empty() &&
            !parsed->front().nodeAnimations.empty() &&
            saved->front().nodeAnimations.front().samplesDeg == parsed->front().nodeAnimations.front().samplesDeg,
      "menu round trip preserves baked clip samples");
    const auto& drake = parsed->front();
    Check(drake.projectile == Cfg::FormSpec{ "FirebirdSpell.esp", 0x890u } &&
            drake.targetMode == Cfg::TargetMode::NearestHostile && drake.avoidance.enabled,
      "Ember Drake uses its own homing missile and obstacle avoidance");
    Check(drake.flight.playerFlightMode == Firebird::Flight::PlayerFlightMode::Timed,
      "profiles without a player flight mode use ordinary flight timeouts");
    Check(drake.fireTrail.enabled && drake.fireTrail.spell == Cfg::FormSpec{ "FirebirdSpell.esp", 0x810u } &&
            drake.ghostTrail.enabled,
      "Ember Drake uses the existing Firebird flame trail and silhouette trail");
    Check(!drake.wingAnimation.params.enabled && drake.nodeAnimations.size() == 7,
      "Ember Drake uses its dedicated seven-track clip");
  }

  void TestOrbitAndCollisionConfigRoundTrip()
  {
    constexpr std::string_view kJson = R"json({
  "schemaVersion": 2,
  "projectiles": [
    {
      "projectile": "FirebirdSpell.esp|0x000800",
      "flight": {
        "playerFlightMode": "Patrol",
        "patrolOrbitRadius": 650.0,
        "guardianOrbitRadius": 310.0,
        "patrolOutdoorHeight": 420.0,
        "patrolIndoorHeight": 130.0,
        "patrolReturnDistance": 1450.0,
        "ignoreCollisionUntilImpact": true,
        "collisionEnableDistance": 110.0
      },
      "avoidance": {
        "enabled": true,
        "havokEnabled": false,
        "navmeshEnabled": true
      }
    }
  ],
  "guardians": [
    {
      "enhancementEffect": "FirebirdSpell.esp|0x0008A1",
      "attackSpell": "FirebirdSpell.esp|0x000803",
      "spawnInterval": 2.5,
      "enemyRadius": 1500.0,
      "orbitRadius": 280.0,
      "waitingSpeed": 520.0,
      "outdoorHeight": 390.0,
      "indoorHeight": 120.0
    }
  ]
})json";

    const auto bundle = Cfg::ParseProfileBundleJson(kJson);
    Check(bundle.has_value(), "parses orbit and collision suppression fields in schema v2 bundle");
    if (!bundle) {
      std::fprintf(stderr, "  orbit/collision parse error: %s\n", bundle.error().message.c_str());
      return;
    }
    Check(bundle->projectiles.size() == 1 && bundle->guardians.size() == 1, "bundle has 1 projectile and 1 guardian");
    const auto& f = bundle->projectiles[0].flight;
    Check(Near(f.patrolOrbitRadius, 650.0f) && Near(f.guardianOrbitRadius, 310.0f) &&
            Near(f.patrolOutdoorHeight, 420.0f) && Near(f.patrolIndoorHeight, 130.0f) &&
            Near(f.patrolReturnDistance, 1450.0f) &&
            f.ignoreCollisionUntilImpact && Near(f.collisionEnableDistance, 110.0f),
      "flight orbit and collision fields match JSON values");
    Check(bundle->projectiles[0].avoidance.enabled &&
            !bundle->projectiles[0].avoidance.havokEnabled &&
            bundle->projectiles[0].avoidance.navmeshEnabled,
      "avoidance parses NavMesh-only mode (havokEnabled=false, navmeshEnabled=true)");

    const auto& g = bundle->guardians[0];
    Check(g.orbitRadius && Near(*g.orbitRadius, 280.0f) &&
            g.waitingSpeed && Near(*g.waitingSpeed, 520.0f) &&
            g.outdoorHeight && Near(*g.outdoorHeight, 390.0f) &&
            g.indoorHeight && Near(*g.indoorHeight, 120.0f),
      "guardian optional orbit and altitude overrides parse cleanly");

    const std::string serialized = Cfg::SerializeProfilesJson(bundle->projectiles);
    const auto reparsed = Cfg::ParseProfilesJson(serialized);
    Check(reparsed.has_value() && reparsed->size() == 1, "serialized orbit/collision profile reparses");
    if (reparsed && reparsed->size() == 1) {
      const auto& rf = (*reparsed)[0].flight;
      Check(Near(rf.patrolOrbitRadius, 650.0f) && Near(rf.guardianOrbitRadius, 310.0f) &&
              Near(rf.patrolOutdoorHeight, 420.0f) && Near(rf.patrolIndoorHeight, 130.0f) &&
              Near(rf.patrolReturnDistance, 1450.0f) &&
              rf.ignoreCollisionUntilImpact && Near(rf.collisionEnableDistance, 110.0f),
        "serialization round-trip preserves all orbit and collision suppression settings");
      Check(!(*reparsed)[0].avoidance.havokEnabled && (*reparsed)[0].avoidance.navmeshEnabled,
        "serialization round-trip preserves avoidance.havokEnabled=false");
    }

    // Reject out-of-range values
    Check(!Cfg::ParseSingleProfileJson(R"({"flight":{"patrolOrbitRadius":10.0}})").has_value(),
      "rejects patrolOrbitRadius below 80");
    Check(!Cfg::ParseSingleProfileJson(R"({"flight":{"patrolOutdoorHeight":-5.0}})").has_value(),
      "rejects negative patrolOutdoorHeight");
    Check(!Cfg::ParseSingleProfileJson(R"({"flight":{"patrolReturnDistance":-10.0}})").has_value(),
      "rejects negative patrolReturnDistance");
    Check(!Cfg::ParseSingleProfileJson(R"({"flight":{"collisionEnableDistance":10.0}})").has_value(),
      "rejects collisionEnableDistance below 30");
    Check(!Cfg::ParseSingleProfileJson(R"({"flight":{"ignoreCollisionUntilImpact":"yes"}})").has_value(),
      "rejects non-boolean ignoreCollisionUntilImpact");
  }

  void TestSwarmPerchAndTranslateNodeAnimations()
  {
    constexpr std::string_view kJson = R"json({
  "projectiles": [
    {
      "projectile": "FirebirdSpell.esp|0x0008B0",
      "swarm": {
        "count": 5,
        "spreadYawDeg": 75.0,
        "spreadPitchDeg": 32.0,
        "spawnOffsetRadius": 28.0,
        "speedJitter": 0.22,
        "flutterAmplitude": 105.0,
        "flutterFrequencyHz": 1.45
      },
      "perch": {
        "enabled": true,
        "attachDistance": 64.0,
        "surfaceOffset": 14.0,
        "maxPerchTime": 15.0,
        "detonateCount": 5,
        "detonateDelay": 1.0,
        "detonateRadius": 320.0,
        "detonateSpell": "FirebirdSpell.esp|0x0008B4",
        "detonateExplosion": "FirebirdSpell.esp|0x000801"
      },
      "nodeAnimations": [
        { "node": "ButterflyWingFlap", "channel": "translate", "state": "flight", "axis": "Z", "frequencyHz": 3.745, "samples": [-10.0, 0.0, 10.0] },
        { "node": "ButterflyWingFlap", "channel": "translate", "state": "perched", "axis": "Z", "frequencyHz": 0.45, "samples": [10.0, 7.5] },
        { "node": "ButterflyWingFlap", "channel": "translate", "state": "armed", "axis": "Z", "frequencyHz": 11.0, "samples": [-10.0, 10.0] },
        { "node": "ButterflyBody", "channel": "translate", "state": "flight", "frequencyHz": 0.151, "samplesVec3": [[0.0, -0.45, 1.06], [2.5, -0.5, -2.0]] }
      ]
    }
  ]
})json";

    const auto parsed = Cfg::ParseProfilesJson(kJson);
    Check(parsed.has_value() && parsed->size() == 1, "parses swarm, perch, and state-filtered translate nodeAnimations");
    if (!parsed || parsed->size() != 1) {
      return;
    }
    const auto serialized = Cfg::SerializeProfilesJson(*parsed);
    const auto reparsed = Cfg::ParseProfilesJson(serialized);
    Check(reparsed.has_value() && reparsed->size() == 1, "round-trip serialization of swarm/perch/translate tracks parses");
    if (reparsed && reparsed->size() == 1) {
      const auto& p = reparsed->front();
      Check(p.swarm.count == 5u && Near(p.swarm.spreadYawDeg, 75.0f) && Near(p.swarm.speedJitter, 0.22f) &&
              Near(p.swarm.flutterAmplitude, 105.0f) && Near(p.swarm.flutterFrequencyHz, 1.45f),
        "swarm and chaotic flutter parameters survive round-trip");
      Check(p.perch.params.enabled && p.perch.params.detonateCount == 5u &&
              Near(p.perch.params.detonateDelay, 1.0f) && Near(p.perch.params.detonateRadius, 320.0f) &&
              p.perch.detonateSpell == Cfg::FormSpec{ "FirebirdSpell.esp", 0x8B4u } &&
              p.perch.detonateExplosion == Cfg::FormSpec{ "FirebirdSpell.esp", 0x801u },
        "perch parameters and FormSpecs survive round-trip");
      Check(p.nodeAnimations.size() == 4 &&
              p.nodeAnimations[0].channel == Cfg::NodeAnimationChannel::Translate &&
              p.nodeAnimations[0].state == Cfg::NodeAnimationState::Flight &&
              p.nodeAnimations[1].state == Cfg::NodeAnimationState::Perched &&
              p.nodeAnimations[2].state == Cfg::NodeAnimationState::Armed &&
              p.nodeAnimations[3].samplesVec3.size() == 2,
        "translate nodeAnimations preserve state filters and vec3 samples");
    }

    // 360-degree surround swarm and extended spawnOffsetRadius accepted; out-of-range rejected
    const auto surround = Cfg::ParseSingleProfileJson(R"({"swarm":{"count":12,"spreadYawDeg":360.0,"spawnOffsetRadius":110.0}})");
    Check(surround.has_value() && surround->swarm.count == 12u &&
            Near(surround->swarm.spreadYawDeg, 360.0f) && Near(surround->swarm.spawnOffsetRadius, 110.0f),
      "accepts 360-degree surround swarm and 110u spawnOffsetRadius");

    // Invalid swarm/perch/translate configs rejected
    Check(!Cfg::ParseSingleProfileJson(R"({"swarm":{"count":0}})").has_value(), "rejects swarm.count == 0");
    Check(!Cfg::ParseSingleProfileJson(R"({"swarm":{"count":99}})").has_value(), "rejects swarm.count > 16");
    Check(!Cfg::ParseSingleProfileJson(R"({"swarm":{"spreadYawDeg":361.0}})").has_value(), "rejects spreadYawDeg > 360");
    Check(!Cfg::ParseSingleProfileJson(R"({"swarm":{"spawnOffsetRadius":241.0}})").has_value(), "rejects spawnOffsetRadius > 240");
    Check(!Cfg::ParseSingleProfileJson(R"({"swarm":{"flutterAmplitude":-5.0}})").has_value(), "rejects negative flutterAmplitude");
    Check(!Cfg::ParseSingleProfileJson(R"({"swarm":{"flutterFrequencyHz":9.0}})").has_value(), "rejects flutterFrequencyHz > 6.0");
    Check(!Cfg::ParseSingleProfileJson(R"({"perch":{"detonateCount":0}})").has_value(), "rejects perch.detonateCount == 0");
    Check(!Cfg::ParseSingleProfileJson(R"({"nodeAnimations":[{"node":"B","channel":"translate","samples":[1,2],"amplitude":3}]})").has_value(),
      "rejects translate nodeAnimation specifying multiple value sources");
    Check(!Cfg::ParseSingleProfileJson(R"({"nodeAnimations":[{"node":"B","channel":"translate","state":"flight","samples":[1]},{"node":"B","channel":"translate","state":"flight","samples":[2]}]})").has_value(),
      "rejects duplicate (node, channel, state) in nodeAnimations");
  }

  void TestProductionButterfliesJson()
  {
    std::ifstream in(FindBundledProfile("Butterflies.json"), std::ios::binary);
    Check(static_cast<bool>(in), "opens production config/Firebird/Butterflies.json");
    if (!in) {
      return;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto parsed = Cfg::ParseProfilesJson(text);
    Check(parsed.has_value(), "production Butterflies.json parses cleanly");
    if (!parsed) {
      std::fprintf(stderr, "  error: %s\n", parsed.error().message.c_str());
      return;
    }
    Check(parsed->size() == 3, "production Butterflies.json defines 3 elemental butterfly profiles");
    if (parsed->size() == 3) {
      constexpr std::array<std::uint32_t, 3> expectedProj{ 0x8B0u, 0x8C0u, 0x8D0u };
      constexpr std::array<std::uint32_t, 3> expectedSpell{ 0x8B4u, 0x8C4u, 0x8D4u };
      constexpr std::array<std::uint32_t, 3> expectedExpl{ 0x801u, 0x861u, 0x871u };
      for (std::size_t i = 0; i < 3; ++i) {
        const auto& prof = (*parsed)[i];
        Check(prof.projectile == Cfg::FormSpec{ "FirebirdSpell.esp", expectedProj[i] },
          "butterfly profile projectile FormID matches BuildEsp.py");
        Check(prof.swarm.count == 12u && Near(prof.swarm.spreadYawDeg, 360.0f) &&
                Near(prof.swarm.spawnOffsetRadius, 110.0f) && prof.swarm.flutterAmplitude >= 80.0f,
          "butterfly profile spawns 12 butterflies in a 360-degree cloud with chaotic flutter");
        Check(prof.flight.playerFlightMode == Firebird::Flight::PlayerFlightMode::Patrol &&
                prof.flight.accelerateToSpeed <= 260.0f && !prof.ghostTrail.enabled,
          "butterfly profile orbits slowly in Patrol mode with ghostTrail disabled by default");
        Check(prof.perch.params.enabled && prof.perch.params.detonateCount == 3u &&
                Near(prof.perch.params.detonateDelay, 1.0f),
          "butterfly profile perches and detonates after 1.0s at 3 stacks");
        Check(prof.perch.detonateSpell == Cfg::FormSpec{ "FirebirdSpell.esp", expectedSpell[i] } &&
                prof.perch.detonateExplosion == Cfg::FormSpec{ "FirebirdSpell.esp", expectedExpl[i] },
          "butterfly profile links elemental detonation spell and explosion");
        Check(prof.flight.ignoreCollisionUntilImpact && prof.nodeAnimations.size() == 6,
          "butterfly profile suppresses collisions and defines all 6 baked state tracks");
      }
    }
  }

  void TestUpdateProfilePreservesV2Bundle()
  {
    constexpr std::string_view kV2Bundle = R"json({
  "schemaVersion": 2,
  "_customMeta": "keep-root",
  "presets": {
    "baseSwarm": {
      "flight": {
        "turnRateDegPerSec": 150.0,
        "searchRadius": 2400.0,
        "playerFlightMode": "Patrol"
      },
      "perch": {
        "enabled": true,
        "detonateCount": 3,
        "detonateDelay": 1.0,
        "detonateSpell": "MyMod.esp|0x810"
      }
    }
  },
  "guardians": [
    {
      "enhancementEffect": "MyMod.esp|0x900",
      "attackSpell": "MyMod.esp|0x901",
      "spawnInterval": 2.0,
      "enemyRadius": 1500.0
    }
  ],
  "projectiles": [
    {
      "extends": "baseSwarm",
      "projectile": "MyMod.esp|0x800",
      "_note": "first-entry",
      "flight": {
        "turnRateDegPerSec": 180.0
      }
    },
    {
      "extends": "baseSwarm",
      "projectile": "MyMod.esp|0x801",
      "flight": {
        "turnRateDegPerSec": 210.0
      }
    }
  ]
})json";

    const auto parsed = Cfg::ParseProfileBundleJson(kV2Bundle);
    Check(parsed.has_value() && parsed->projectiles.size() == 2 && parsed->guardians.size() == 1,
      "parses v2 bundle before UpdateProfileJson");
    if (!parsed || parsed->projectiles.size() != 2) {
      return;
    }

    auto edited = parsed->projectiles[0];
    edited.flight.turnRateDegPerSec = 260.0f;
    edited.perch.params.enabled = false;
    edited.perch.detonateSpell.reset();

    const auto savedText = Cfg::UpdateProfileJson(kV2Bundle, edited);
    Check(savedText.has_value(), "UpdateProfileJson succeeds on v2 bundle");
    if (!savedText) {
      std::fprintf(stderr, "  UpdateProfileJson error: %s\n", savedText.error().message.c_str());
      return;
    }

    const auto rawAst = Firebird::Json::Parse(*savedText);
    Check(rawAst && rawAst->IsObject(), "updated v2 bundle parses as valid JSON AST");
    if (rawAst && rawAst->IsObject()) {
      const auto* root = rawAst->AsObject();
      Check(root->contains("schemaVersion") && root->at("schemaVersion").AsNumber() == 2.0,
        "UpdateProfileJson preserves schemaVersion 2");
      Check(root->contains("_customMeta") && root->contains("presets") && root->contains("guardians"),
        "UpdateProfileJson preserves presets, guardians, and custom top-level keys");
      const auto* projs = root->at("projectiles").AsArray();
      Check(projs && projs->size() == 2 &&
              (*projs)[0].AsObject()->contains("extends") &&
              (*projs)[0].AsObject()->contains("_note"),
        "UpdateProfileJson preserves entry extends and custom entry keys");
    }

    const auto reloaded = Cfg::ParseProfileBundleJson(*savedText);
    Check(reloaded.has_value() && reloaded->projectiles.size() == 2 && reloaded->guardians.size() == 1,
      "updated v2 bundle reloads with all projectiles and guardians intact");
    if (reloaded && reloaded->projectiles.size() == 2) {
      Check(Near(reloaded->projectiles[0].flight.turnRateDegPerSec, 260.0f) &&
              Near(reloaded->projectiles[0].flight.searchRadius, 2400.0f) &&
              !reloaded->projectiles[0].perch.params.enabled &&
              !reloaded->projectiles[0].perch.detonateSpell.has_value(),
        "updated v2 entry keeps edited values, inherited preset fields, and explicit preset-section disable");
      Check(Near(reloaded->projectiles[1].flight.turnRateDegPerSec, 210.0f) &&
              reloaded->projectiles[1].perch.params.enabled,
        "neighboring v2 entry remains untouched");
    }
  }

  void TestJsonUtf16Surrogates()
  {
    // Valid surrogate pair: U+1F525 FIRE emoji -> UTF-8 F0 9F 94 A5
    const auto parsed = Firebird::Json::Parse(R"({"emoji":"\uD83D\uDD25"})");
    Check(static_cast<bool>(parsed) && parsed->IsObject(), "parses valid UTF-16 surrogate pair");
    if (parsed && parsed->IsObject()) {
      const auto* s = parsed->AsObject()->at("emoji").AsString();
      const std::string expected{
        static_cast<char>(0xF0), static_cast<char>(0x9F), static_cast<char>(0x94), static_cast<char>(0xA5)
      };
      Check(s != nullptr && *s == expected, "decodes UTF-16 surrogate pair to 4-byte UTF-8");
    }
    Check(!Firebird::Json::Parse(R"({"bad":"\uD83D"})"), "rejects unpaired high surrogate at end of string");
    Check(!Firebird::Json::Parse(R"({"bad":"\uD83Dx"})"), "rejects unpaired high surrogate followed by ASCII");
    Check(!Firebird::Json::Parse(R"({"bad":"\uDC00"})"), "rejects unpaired low surrogate");
  }

  void TestSpellEditorBuilderPatchJsonRoundTrip()
  {
    const std::string json = Firebird::SDK::SpellEditorBuilder(0x0001C789u)
      .Cost(42)
      .ChargeTime(0.25f)
      .IgnoreResistance(true)
      .ModifyEffect(0, 85.0f, 20u, std::nullopt)
      .AddEffect(0x000153D3u, 0.5f, 0u, 3u)
      .RemoveEffect(2)
      .BuildPatchJson();
    const auto parsed = Patch::ParsePatchDocumentJson(json);
    Check(static_cast<bool>(parsed) && parsed.document && parsed.document->spells.size() == 1,
      "SpellEditorBuilder::BuildPatchJson parses cleanly via ParsePatchDocumentJson");
    if (parsed && parsed.document && parsed.document->spells.size() == 1) {
      const auto& s = parsed.document->spells.front();
      Check(s.target.formId == 0x0001C789u && s.costOverride == 42 &&
              s.chargeTime && Near(*s.chargeTime, 0.25f) &&
              s.ignoreResistance == true && s.effects.size() == 3,
        "SpellEditorBuilder::BuildPatchJson preserves all spell fields and 3 effect ops");
    }
  }
}

int main()
{
  TestSpellMenu();
  TestUpdateSingleProfile();
  TestProfileFileReplacement();
  TestFormSpecParsing();
  TestValidSpecJson();
  TestJsonAndIniRoundTripSerialization();
  TestPlayerFlightModeMigration();
  TestInvalidJsonRejected();
  TestNodeAnimations();
  TestPresetsAndExtends();
  TestGuardianBundleParsing();
  TestSingleProfileAndBuilderRoundTrip();
  TestSpellPatchParsingAndValidation();
  TestGlobalIniParsing();
  TestProductionFirebirdSpellJson();
  TestProductionEmberDrakeJson();
  TestOrbitAndCollisionConfigRoundTrip();
  TestSwarmPerchAndTranslateNodeAnimations();
  TestProductionButterfliesJson();
  TestUpdateProfilePreservesV2Bundle();
  TestJsonUtf16Surrogates();
  TestSpellEditorBuilderPatchJsonRoundTrip();

  if (failures != 0) {
    std::fprintf(stderr, "ConfigTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("ConfigTests: all contracts passed");
  return 0;
}
