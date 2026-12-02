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
import Firebird.Navigation;

namespace
{
  namespace Cfg = Firebird::Config;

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
        "launchDelay": 0.25,
        "launchPitchOffsetDeg": -18.0,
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
        "maxDrops": 24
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
        "minGroundClearance": 70.0,
        "diveDistance": 260.0,
        "navmeshEnabled": true,
        "navmeshFlightHeight": 105.0,
        "navmeshRepathInterval": 0.30,
        "navmeshMaxNodes": 1536
      }
    },
    {
      "projectile": "FirebirdSpell.esp|0x000820",
      "casterFilter": "Both",
      "fireTrail": {
        "enabled": true,
        "spell": "FirebirdSpell.esp|0x000830",
        "stepDistance": 140.0,
        "maxDrops": 24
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
        "bodyNode": "OwlBody",
        "leftInnerNode": "OwlWingLInner",
        "leftOuterNode": "OwlWingLOuter",
        "rightInnerNode": "OwlWingRInner",
        "rightOuterNode": "OwlWingROuter"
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

    Check(parsed->size() == 2, "produces two projectile profiles (Firebird + Frost Owl)");
    const auto& p = (*parsed)[0];
    Check(p.projectile.plugin == "FirebirdSpell.esp" && p.projectile.localFormId == 0x800u, "projectile FormSpec matches");
    Check(p.casterFilter == Cfg::CasterFilter::Both, "casterFilter matches");
    Check(p.targetMode == Cfg::TargetMode::NearestHostile, "targetMode matches");
    Check(Near(p.flight.gravityScale, 0.0f) && Near(p.flight.launchDelay, 0.25f) && Near(p.flight.launchPitchOffsetDeg, -18.0f),
      "flight launch settings match");
    Check(Near(p.flight.maxFlightTime, 8.0f) && Near(p.flight.noTargetTimeout, 3.0f) &&
            Near(p.flight.searchRadius, 3000.0f) && Near(p.flight.turnRateDegPerSec, 240.0f),
      "flight homing settings match");
    Check(Near(p.flight.accelerateToSpeed, 1400.0f) && Near(p.flight.meleeEngageDistance, 360.0f) &&
            Near(p.flight.meleeTurnMultiplier, 2.5f) && Near(p.flight.meleeMinSpeed, 650.0f),
      "flight speed and melee settings match");
    Check(p.fireTrail.enabled && p.fireTrail.spell.has_value() && p.fireTrail.spell->localFormId == 0x810u,
      "fireTrail spell matches");
    Check(Near(p.fireTrail.stepDistance, 140.0f) && p.fireTrail.maxDrops == 24u, "fireTrail cadence matches");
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
            Near(p.avoidance.avoidanceTurnBoost, 1.85f) && Near(p.avoidance.minGroundClearance, 70.0f) &&
            Near(p.avoidance.diveDistance, 260.0f) && p.avoidance.navmeshEnabled &&
            Near(p.avoidance.navmeshFlightHeight, 105.0f) && p.avoidance.navmeshMaxNodes == 1536u,
      "avoidance params match");

    const auto& owl = (*parsed)[1];
    Check(owl.projectile.plugin == "FirebirdSpell.esp" && owl.projectile.localFormId == 0x820u, "frost owl projectile FormSpec matches");
    Check(owl.fireTrail.enabled && owl.fireTrail.spell.has_value() && owl.fireTrail.spell->localFormId == 0x830u,
      "frost owl trail spell matches");
    Check(Near(owl.ghostTrail.gradient.startColor.b, 1.0f) && Near(owl.ghostTrail.gradient.endColor.b, 0.95f) &&
            Near(owl.ghostTrail.gradient.rimPower, 2.2f),
      "frost owl icy ghost gradient matches");
    Check(owl.wingAnimation.bodyNode == "OwlBody" && owl.wingAnimation.leftInnerNode == "OwlWingLInner" &&
            owl.wingAnimation.rightOuterNode == "OwlWingROuter",
      "frost owl wing node names match");
  }

  void TestJsonAndIniRoundTripSerialization()
  {
    Cfg::ProjectileProfile orig{};
    orig.projectile = { "FirebirdSpell.esp", 0x000800u };
    orig.casterFilter = Cfg::CasterFilter::Player;
    orig.targetMode = Cfg::TargetMode::Nearest;
    orig.flight.noTargetTimeout = 2.75f;
    orig.flight.meleeEngageDistance = 400.0f;
    orig.flight.meleeTurnMultiplier = 3.1f;
    orig.flight.meleeMinSpeed = 580.0f;
    orig.fireTrail.enabled = true;
    orig.fireTrail.spell = Cfg::FormSpec{ "FirebirdSpell.esp", 0x000810u };
    orig.fireTrail.stepDistance = 125.0f;
    orig.fireTrail.maxDrops = 18u;
    orig.ghostTrail.enabled = true;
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
    orig.avoidance.minGroundClearance = 85.0f;
    orig.avoidance.diveDistance = 240.0f;
    orig.avoidance.navmeshMaxNodes = 1536u;
    orig.avoidance.verticalVaultEnabled = false;
    orig.avoidance.vaultMinCeiling = 210.0f;
    orig.avoidance.dubinsOvershootEnabled = true;
    orig.avoidance.dubinsTurnMargin = 1.15f;

    Cfg::ProjectileProfile owl{};
    owl.projectile = { "FirebirdSpell.esp", 0x000820u };
    owl.fireTrail.enabled = true;
    owl.fireTrail.spell = Cfg::FormSpec{ "FirebirdSpell.esp", 0x000830u };
    owl.wingAnimation.params.enabled = true;
    owl.wingAnimation.bodyNode = "OwlBody";
    owl.wingAnimation.leftInnerNode = "OwlWingLInner";
    owl.wingAnimation.leftOuterNode = "OwlWingLOuter";
    owl.wingAnimation.rightInnerNode = "OwlWingRInner";
    owl.wingAnimation.rightOuterNode = "OwlWingROuter";

    const std::vector<Cfg::ProjectileProfile> pair{ orig, owl };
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
      Check(p.fireTrail.enabled && p.fireTrail.spell == orig.fireTrail.spell && p.fireTrail.maxDrops == 18u,
        "round-trip preserves fireTrail");
      Check(p.ghostTrail.enabled &&
              p.ghostTrail.mode == Firebird::Coverage::GhostTrailMode::SmoothPhantom &&
              Near(p.ghostTrail.interval, 0.055f) && p.ghostTrail.poolSlots == 12u &&
              p.ghostTrail.phantomCount == 3u && Near(p.ghostTrail.phantomBaseDelay, 0.04f) &&
              Near(p.ghostTrail.phantomDelayStep, 0.06f) && Near(p.ghostTrail.phantomFadeOut, 0.35f),
        "round-trip preserves ghostTrail and SmoothPhantom params");
      Check(p.wingAnimation.params.enabled && Near(p.wingAnimation.params.frequencyHz, 1.96f),
        "round-trip preserves wingAnimation");
      Check(Near(p.avoidance.minGroundClearance, 85.0f) && Near(p.avoidance.diveDistance, 240.0f) &&
              p.avoidance.navmeshMaxNodes == 1536u && !p.avoidance.verticalVaultEnabled &&
              Near(p.avoidance.vaultMinCeiling, 210.0f) && p.avoidance.dubinsOvershootEnabled &&
              Near(p.avoidance.dubinsTurnMargin, 1.15f),
        "round-trip preserves avoidance including VerticalVault and Dubins params");

      const auto& p2 = (*reparsed)[1];
      Check(p2.projectile == owl.projectile && p2.fireTrail.spell == owl.fireTrail.spell &&
              p2.wingAnimation.bodyNode == "OwlBody" && p2.wingAnimation.leftOuterNode == "OwlWingLOuter",
        "round-trip preserves second profile (Frost Owl)");
    }

    Cfg::GlobalLimits lim{};
    lim.maxActiveBirds = 20u;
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
    Check(parsedIni.limits.maxActiveBirds == 20u && parsedIni.limits.slotsPerProjectile == 14u &&
            parsedIni.limits.totalSlots == 80u && parsedIni.limits.clonesPerFrame == 3u &&
            Near(parsedIni.limits.cloneBudgetMs, 6.0f) && Near(parsedIni.limits.idlePoolSeconds, 25.0f) &&
            parsedIni.limits.verboseLog,
      "serialized INI round-trips all global limits");
  }

  void TestInvalidJsonRejected()
  {
    Check(!Cfg::ParseProfilesJson("{ bad json").has_value(), "rejects malformed JSON");
    Check(!Cfg::ParseProfilesJson("{}").has_value(), "rejects missing projectiles array");

    // Out-of-range searchRadius
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","flight":{"searchRadius":1.0}}]})").has_value(),
      "rejects out-of-range searchRadius");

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

  void TestGlobalIniParsing()
  {
    constexpr std::string_view kIni =
      "[General]\n"
      "; comment line\n"
      "MaxActiveBirds = 24\n"
      "SlotsPerProjectile = 12\n"
      "TotalSlots = 48\n"
      "ClonesPerFrame = 2\n"
      "CloneBudgetMs = 6\n"
      "IdlePoolSeconds = 20\n"
      "VerboseLog = 1\n"
      "UnknownKey = 99\n";

    const auto parsed = Cfg::ParseGlobalIni(kIni);
    Check(parsed.limits.maxActiveBirds == 24u, "MaxActiveBirds parsed");
    Check(parsed.limits.slotsPerProjectile == 12u, "SlotsPerProjectile parsed");
    Check(parsed.limits.totalSlots == 48u, "TotalSlots parsed");
    Check(parsed.limits.clonesPerFrame == 2u, "ClonesPerFrame parsed");
    Check(Near(parsed.limits.cloneBudgetMs, 6.0f), "CloneBudgetMs parsed");
    Check(Near(parsed.limits.idlePoolSeconds, 20.0f), "IdlePoolSeconds parsed");
    Check(parsed.limits.verboseLog, "VerboseLog parsed");
    Check(parsed.warnings.size() == 1, "unknown key produces exactly one warning");
  }
  void TestProductionFirebirdSpellJson()
  {
    std::filesystem::path probe = std::filesystem::current_path();
    std::filesystem::path jsonPath;
    for (int depth = 0; depth < 6; ++depth) {
      const auto candidate = probe / "config" / "Firebird" / "FirebirdSpell.json";
      if (std::filesystem::is_regular_file(candidate)) {
        jsonPath = candidate;
        break;
      }
      if (!probe.has_parent_path() || probe.parent_path() == probe) {
        break;
      }
      probe = probe.parent_path();
    }
    std::ifstream in(jsonPath, std::ios::binary);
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
    Check(parsed->size() == 4, "production FirebirdSpell.json defines all 4 bird profiles");
    if (parsed->size() == 4) {
      Check((*parsed)[0].projectile.localFormId == 0x800u &&
              (*parsed)[0].ghostTrail.mode == Firebird::Coverage::GhostTrailMode::Stepped,
        "profile 0 is Firebird (Stepped)");
      Check((*parsed)[1].projectile.localFormId == 0x820u &&
              (*parsed)[1].ghostTrail.mode == Firebird::Coverage::GhostTrailMode::Stepped,
        "profile 1 is Frost Owl (Stepped)");
      Check((*parsed)[2].projectile.localFormId == 0x840u &&
              (*parsed)[2].ghostTrail.mode == Firebird::Coverage::GhostTrailMode::SmoothPhantom &&
              (*parsed)[2].ghostTrail.phantomCount == 3u,
        "profile 2 is Firebird (SmoothPhantom)");
      Check((*parsed)[3].projectile.localFormId == 0x850u &&
              (*parsed)[3].ghostTrail.mode == Firebird::Coverage::GhostTrailMode::SmoothPhantom &&
              (*parsed)[3].ghostTrail.phantomCount == 3u,
        "profile 3 is Frost Owl (SmoothPhantom)");
      for (const auto& prof : *parsed) {
        Check(prof.avoidance.verticalVaultEnabled && prof.avoidance.dubinsOvershootEnabled,
          "all 4 profiles enable VerticalVault and DubinsOvershoot");
      }
    }
  }
}

int main()
{
  TestFormSpecParsing();
  TestValidSpecJson();
  TestJsonAndIniRoundTripSerialization();
  TestInvalidJsonRejected();
  TestGlobalIniParsing();
  TestProductionFirebirdSpellJson();

  if (failures != 0) {
    std::fprintf(stderr, "ConfigTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("ConfigTests: all contracts passed");
  return 0;
}
