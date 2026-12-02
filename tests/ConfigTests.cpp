#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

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
        "targetMode": "NearestHostile",
        "searchRadius": 3000.0,
        "turnRateDegPerSec": 240.0,
        "accelerateToSpeed": 1400.0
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
        "frequencyHz": 2.8,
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
        "probeInterval": 0.06,
        "avoidanceTurnBoost": 1.6,
        "navmeshEnabled": true,
        "navmeshFlightHeight": 105.0,
        "navmeshRepathInterval": 0.35,
        "navmeshMaxNodes": 512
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

    Check(parsed->size() == 1, "produces one projectile profile");
    const auto& p = (*parsed)[0];
    Check(p.projectile.plugin == "FirebirdSpell.esp" && p.projectile.localFormId == 0x800u, "projectile FormSpec matches");
    Check(p.casterFilter == Cfg::CasterFilter::Both, "casterFilter matches");
    Check(p.targetMode == Cfg::TargetMode::NearestHostile, "targetMode matches");
    Check(Near(p.flight.gravityScale, 0.0f) && Near(p.flight.launchDelay, 0.25f) && Near(p.flight.launchPitchOffsetDeg, -18.0f),
      "flight launch settings match");
    Check(Near(p.flight.maxFlightTime, 8.0f) && Near(p.flight.searchRadius, 3000.0f) && Near(p.flight.turnRateDegPerSec, 240.0f),
      "flight homing settings match");
    Check(Near(p.flight.accelerateToSpeed, 1400.0f), "accelerateToSpeed matches");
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
            Near(p.wingAnimation.params.frequencyHz, 2.8f) && Near(p.wingAnimation.params.bankMaxDeg, 35.0f),
      "wingAnimation params match");
    Check(p.wingAnimation.leftInnerNode == "bopWingL05" && p.wingAnimation.rightOuterNode == "bopWingR06",
      "wingAnimation node names match");
    Check(p.avoidance.enabled && Near(p.avoidance.probeDistance, 420.0f) && Near(p.avoidance.clearanceRadius, 52.0f) &&
            Near(p.avoidance.avoidanceTurnBoost, 1.6f) && p.avoidance.navmeshEnabled &&
            Near(p.avoidance.navmeshFlightHeight, 105.0f) && p.avoidance.navmeshMaxNodes == 512u,
      "avoidance params match");
  }

  void TestInvalidJsonRejected()
  {
    Check(!Cfg::ParseProfilesJson("{ bad json").has_value(), "rejects malformed JSON");
    Check(!Cfg::ParseProfilesJson("{}").has_value(), "rejects missing projectiles array");

    // Out-of-range searchRadius
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","flight":{"searchRadius":1.0}}]})").has_value(),
      "rejects out-of-range searchRadius");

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

    // Out-of-range avoidance probeDistance and navmeshMaxNodes
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","avoidance":{"probeDistance":5.0}}]})").has_value(),
      "rejects out-of-range avoidance probeDistance");
    Check(!Cfg::ParseProfilesJson(R"({"projectiles":[{"projectile":"A.esp|0x800","avoidance":{"navmeshMaxNodes":99999}}]})").has_value(),
      "rejects out-of-range avoidance navmeshMaxNodes");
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
}

int main()
{
  TestFormSpecParsing();
  TestValidSpecJson();
  TestInvalidJsonRejected();
  TestGlobalIniParsing();

  if (failures != 0) {
    std::fprintf(stderr, "ConfigTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("ConfigTests: all contracts passed");
  return 0;
}
