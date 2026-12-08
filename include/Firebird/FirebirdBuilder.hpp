#pragma once

#include "FirebirdAPI.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Firebird::SDK
{
  struct CallResult
  {
    FirebirdResult code{ FirebirdResult_Ok };
    std::string    error{};

    [[nodiscard]] bool Ok() const noexcept { return code == FirebirdResult_Ok; }
    [[nodiscard]] explicit operator bool() const noexcept { return Ok(); }
  };

  namespace detail
  {
    inline std::string EscapeJson(std::string_view text)
    {
      std::string out;
      out.reserve(text.size() + 2);
      out.push_back('"');
      for (const char ch : text) {
        switch (ch) {
          case '"': out += "\\\""; break;
          case '\\': out += "\\\\"; break;
          case '\n': out += "\\n"; break;
          case '\r': out += "\\r"; break;
          case '\t': out += "\\t"; break;
          default: out.push_back(ch); break;
        }
      }
      out.push_back('"');
      return out;
    }

    inline std::string FormatNum(float value)
    {
      if (!std::isfinite(value)) {
        return "0.0";
      }
      char buf[64]{};
      std::snprintf(buf, sizeof(buf), "%.4f", static_cast<double>(value));
      std::string out(buf);
      if (const auto dot = out.find('.'); dot != std::string::npos) {
        while (out.size() > dot + 2 && out.back() == '0') {
          out.pop_back();
        }
      }
      return out;
    }

    inline std::string FormatColor(const std::array<float, 4>& rgba)
    {
      return "[" + FormatNum(rgba[0]) + ", " + FormatNum(rgba[1]) + ", " +
             FormatNum(rgba[2]) + ", " + FormatNum(rgba[3]) + "]";
    }

    inline void AppendField(std::string& obj, bool& first, std::string_view key, std::string_view valueJson)
    {
      if (!first) {
        obj += ", ";
      }
      first = false;
      obj += EscapeJson(key);
      obj += ": ";
      obj += valueJson;
    }
  }  // namespace detail

  // Fluent builder for Firebird projectile behavior profiles.
  // Builds validated JSON compatible with FirebirdApiV1::RegisterProfileJson and PatchProfileJson.
  class ProfileBuilder
  {
  public:
    ProfileBuilder& CasterFilter(std::string_view filter)
    {
      casterFilter_ = std::string(filter);
      return *this;
    }

    ProfileBuilder& TargetMode(std::string_view mode)
    {
      targetMode_ = std::string(mode);
      return *this;
    }

    ProfileBuilder& GravityScale(float v) { gravityScale_ = v; return *this; }
    ProfileBuilder& LaunchDelay(float sec) { launchDelay_ = sec; return *this; }
    ProfileBuilder& LaunchPitchOffsetDeg(float deg) { launchPitchOffsetDeg_ = deg; return *this; }
    ProfileBuilder& MaxFlightTime(float sec) { maxFlightTime_ = sec; return *this; }
    ProfileBuilder& NoTargetTimeout(float sec) { noTargetTimeout_ = sec; return *this; }
    ProfileBuilder& SearchRadius(float units) { searchRadius_ = units; return *this; }
    ProfileBuilder& TurnRate(float degPerSec) { turnRateDegPerSec_ = degPerSec; return *this; }
    ProfileBuilder& Speed(float unitsPerSec) { accelerateToSpeed_ = unitsPerSec; return *this; }
    ProfileBuilder& MeleeEngageDistance(float units) { meleeEngageDistance_ = units; return *this; }
    ProfileBuilder& MeleeTurnMultiplier(float mult) { meleeTurnMultiplier_ = mult; return *this; }
    ProfileBuilder& MeleeMinSpeed(float unitsPerSec) { meleeMinSpeed_ = unitsPerSec; return *this; }
    ProfileBuilder& PatrolOrbitRadius(float units) { patrolOrbitRadius_ = units; return *this; }
    ProfileBuilder& GuardianOrbitRadius(float units) { guardianOrbitRadius_ = units; return *this; }
    ProfileBuilder& PatrolOutdoorHeight(float units) { patrolOutdoorHeight_ = units; return *this; }
    ProfileBuilder& PatrolIndoorHeight(float units) { patrolIndoorHeight_ = units; return *this; }
    ProfileBuilder& PatrolReturnDistance(float units) { patrolReturnDistance_ = units; return *this; }
    ProfileBuilder& IgnoreCollisionUntilImpact(bool enabled, float enableDistance = 140.0f)
    {
      ignoreCollisionUntilImpact_ = enabled;
      collisionEnableDistance_ = enableDistance;
      return *this;
    }

    ProfileBuilder& Swarm(
      std::uint32_t count,
      float         spreadYawDeg = 38.0f,
      float         spreadPitchDeg = 14.0f,
      float         spawnOffsetRadius = 18.0f,
      float         speedJitter = 0.10f,
      float         flutterAmplitude = 0.0f,
      float         flutterFrequencyHz = 1.35f)
    {
      swarmCount_ = count;
      swarmSpreadYawDeg_ = spreadYawDeg;
      swarmSpreadPitchDeg_ = spreadPitchDeg;
      swarmSpawnOffsetRadius_ = spawnOffsetRadius;
      swarmSpeedJitter_ = speedJitter;
      swarmFlutterAmplitude_ = flutterAmplitude;
      swarmFlutterFrequencyHz_ = flutterFrequencyHz;
      return *this;
    }

    ProfileBuilder& Perch(
      bool             enabled,
      std::uint32_t    detonateCount = 5u,
      float            detonateDelay = 1.0f,
      std::string_view detonateSpell = {},
      std::string_view detonateExplosion = {},
      float            attachDistance = 64.0f,
      float            detonateRadius = 320.0f)
    {
      perchEnabled_ = enabled;
      perchDetonateCount_ = detonateCount;
      perchDetonateDelay_ = detonateDelay;
      perchAttachDistance_ = attachDistance;
      perchDetonateRadius_ = detonateRadius;
      if (!detonateSpell.empty()) {
        perchDetonateSpell_ = std::string(detonateSpell);
      }
      if (!detonateExplosion.empty()) {
        perchDetonateExplosion_ = std::string(detonateExplosion);
      }
      return *this;
    }

    ProfileBuilder& PlayerFlightMode(FirebirdPlayerFlightMode mode)
    {
      switch (mode) {
        case FirebirdPlayerFlightMode_Combat: playerFlightMode_ = "Combat"; break;
        case FirebirdPlayerFlightMode_Patrol: playerFlightMode_ = "Patrol"; break;
        default: playerFlightMode_ = "Timed"; break;
      }
      return *this;
    }

    ProfileBuilder& Avoidance(bool enabled, bool navmeshEnabled = true, bool havokEnabled = true)
    {
      avoidanceEnabled_ = enabled;
      navmeshEnabled_ = navmeshEnabled;
      havokEnabled_ = havokEnabled;
      return *this;
    }

    ProfileBuilder& HavokAvoidance(bool enabled)
    {
      havokEnabled_ = enabled;
      return *this;
    }

    ProfileBuilder& GroundSkim(float minClearance, float diveDistance = 260.0f)
    {
      minGroundClearance_ = minClearance;
      diveDistance_ = diveDistance;
      return *this;
    }

    ProfileBuilder& FireTrail(std::string_view spellFormSpec, float stepDistance = 140.0f, std::uint32_t maxDrops = 0)
    {
      fireTrailEnabled_ = true;
      fireTrailSpell_ = std::string(spellFormSpec);
      fireTrailStep_ = stepDistance;
      fireTrailMaxDrops_ = maxDrops;
      return *this;
    }

    ProfileBuilder& DisableFireTrail()
    {
      fireTrailEnabled_ = false;
      return *this;
    }

    ProfileBuilder& GhostTrail(
      bool             enabled,
      std::string_view mode = "SmoothPhantom",
      std::uint32_t    phantomCount = 3,
      bool             hideBaseMesh = false)
    {
      ghostEnabled_ = enabled;
      ghostMode_ = std::string(mode);
      ghostPhantomCount_ = phantomCount;
      ghostHideBaseMesh_ = hideBaseMesh;
      return *this;
    }

    ProfileBuilder& GhostColors(
      std::array<float, 4> startRgba,
      std::array<float, 4> endRgba,
      float                startIntensity = 3.5f,
      float                endIntensity = 0.8f,
      float                rimPower = 2.0f)
    {
      ghostStartColor_ = startRgba;
      ghostEndColor_ = endRgba;
      ghostStartIntensity_ = startIntensity;
      ghostEndIntensity_ = endIntensity;
      ghostRimPower_ = rimPower;
      return *this;
    }

    ProfileBuilder& WingAnimation(bool enabled, float frequencyHz = 1.96f, float innerAmpDeg = 50.0f, float outerAmpDeg = 32.0f)
    {
      wingEnabled_ = enabled;
      wingFreq_ = frequencyHz;
      wingInnerAmp_ = innerAmpDeg;
      wingOuterAmp_ = outerAmpDeg;
      return *this;
    }

    ProfileBuilder& AddNodeRotation(std::string_view nodeName, std::string_view axis, float frequencyHz)
    {
      nodeAnimations_.push_back(NodeAnim{ std::string(nodeName), std::string(axis), frequencyHz, std::nullopt, {} });
      return *this;
    }

    ProfileBuilder& AddNodeSwing(std::string_view nodeName, std::string_view axis, float frequencyHz, float amplitudeDeg)
    {
      nodeAnimations_.push_back(NodeAnim{ std::string(nodeName), std::string(axis), frequencyHz, amplitudeDeg, {} });
      return *this;
    }

    ProfileBuilder& AddNodeSamples(
      std::string_view nodeName, std::string_view axis, float frequencyHz, std::vector<float> samplesDeg)
    {
      nodeAnimations_.push_back(
        NodeAnim{ std::string(nodeName), std::string(axis), frequencyHz, std::nullopt, std::move(samplesDeg) });
      return *this;
    }

    [[nodiscard]] std::string BuildJson() const
    {
      std::string out = "{";
      bool rootFirst = true;

      if (casterFilter_) {
        detail::AppendField(out, rootFirst, "casterFilter", detail::EscapeJson(*casterFilter_));
      }

      std::string flight = "{";
      bool flightFirst = true;
      if (gravityScale_) detail::AppendField(flight, flightFirst, "gravityScale", detail::FormatNum(*gravityScale_));
      if (launchDelay_) detail::AppendField(flight, flightFirst, "launchDelay", detail::FormatNum(*launchDelay_));
      if (launchPitchOffsetDeg_) detail::AppendField(flight, flightFirst, "launchPitchOffsetDeg", detail::FormatNum(*launchPitchOffsetDeg_));
      if (maxFlightTime_) detail::AppendField(flight, flightFirst, "maxFlightTime", detail::FormatNum(*maxFlightTime_));
      if (noTargetTimeout_) detail::AppendField(flight, flightFirst, "noTargetTimeout", detail::FormatNum(*noTargetTimeout_));
      if (playerFlightMode_) detail::AppendField(flight, flightFirst, "playerFlightMode", detail::EscapeJson(*playerFlightMode_));
      if (targetMode_) detail::AppendField(flight, flightFirst, "targetMode", detail::EscapeJson(*targetMode_));
      if (searchRadius_) detail::AppendField(flight, flightFirst, "searchRadius", detail::FormatNum(*searchRadius_));
      if (turnRateDegPerSec_) detail::AppendField(flight, flightFirst, "turnRateDegPerSec", detail::FormatNum(*turnRateDegPerSec_));
      if (accelerateToSpeed_) detail::AppendField(flight, flightFirst, "accelerateToSpeed", detail::FormatNum(*accelerateToSpeed_));
      if (meleeEngageDistance_) detail::AppendField(flight, flightFirst, "meleeEngageDistance", detail::FormatNum(*meleeEngageDistance_));
      if (meleeTurnMultiplier_) detail::AppendField(flight, flightFirst, "meleeTurnMultiplier", detail::FormatNum(*meleeTurnMultiplier_));
      if (meleeMinSpeed_) detail::AppendField(flight, flightFirst, "meleeMinSpeed", detail::FormatNum(*meleeMinSpeed_));
      if (patrolOrbitRadius_) detail::AppendField(flight, flightFirst, "patrolOrbitRadius", detail::FormatNum(*patrolOrbitRadius_));
      if (guardianOrbitRadius_) detail::AppendField(flight, flightFirst, "guardianOrbitRadius", detail::FormatNum(*guardianOrbitRadius_));
      if (patrolOutdoorHeight_) detail::AppendField(flight, flightFirst, "patrolOutdoorHeight", detail::FormatNum(*patrolOutdoorHeight_));
      if (patrolIndoorHeight_) detail::AppendField(flight, flightFirst, "patrolIndoorHeight", detail::FormatNum(*patrolIndoorHeight_));
      if (patrolReturnDistance_) detail::AppendField(flight, flightFirst, "patrolReturnDistance", detail::FormatNum(*patrolReturnDistance_));
      if (ignoreCollisionUntilImpact_) detail::AppendField(flight, flightFirst, "ignoreCollisionUntilImpact", *ignoreCollisionUntilImpact_ ? "true" : "false");
      if (collisionEnableDistance_) detail::AppendField(flight, flightFirst, "collisionEnableDistance", detail::FormatNum(*collisionEnableDistance_));
      flight += "}";
      if (!flightFirst) {
        detail::AppendField(out, rootFirst, "flight", flight);
      }

      if (fireTrailEnabled_) {
        std::string ft = "{";
        bool ftFirst = true;
        detail::AppendField(ft, ftFirst, "enabled", *fireTrailEnabled_ ? "true" : "false");
        if (fireTrailSpell_) detail::AppendField(ft, ftFirst, "spell", detail::EscapeJson(*fireTrailSpell_));
        if (fireTrailStep_) detail::AppendField(ft, ftFirst, "stepDistance", detail::FormatNum(*fireTrailStep_));
        if (fireTrailMaxDrops_) detail::AppendField(ft, ftFirst, "maxDrops", std::to_string(*fireTrailMaxDrops_));
        ft += "}";
        detail::AppendField(out, rootFirst, "fireTrail", ft);
      }

      if (ghostEnabled_ || ghostStartColor_) {
        std::string gt = "{";
        bool gtFirst = true;
        if (ghostEnabled_) detail::AppendField(gt, gtFirst, "enabled", *ghostEnabled_ ? "true" : "false");
        if (ghostHideBaseMesh_) detail::AppendField(gt, gtFirst, "hideBaseMesh", *ghostHideBaseMesh_ ? "true" : "false");
        if (ghostMode_) detail::AppendField(gt, gtFirst, "mode", detail::EscapeJson(*ghostMode_));
        if (ghostPhantomCount_) detail::AppendField(gt, gtFirst, "phantomCount", std::to_string(*ghostPhantomCount_));
        if (ghostStartColor_) detail::AppendField(gt, gtFirst, "startColor", detail::FormatColor(*ghostStartColor_));
        if (ghostEndColor_) detail::AppendField(gt, gtFirst, "endColor", detail::FormatColor(*ghostEndColor_));
        if (ghostStartIntensity_) detail::AppendField(gt, gtFirst, "startIntensity", detail::FormatNum(*ghostStartIntensity_));
        if (ghostEndIntensity_) detail::AppendField(gt, gtFirst, "endIntensity", detail::FormatNum(*ghostEndIntensity_));
        if (ghostRimPower_) detail::AppendField(gt, gtFirst, "rimPower", detail::FormatNum(*ghostRimPower_));
        gt += "}";
        detail::AppendField(out, rootFirst, "ghostTrail", gt);
      }

      if (wingEnabled_) {
        std::string wa = "{";
        bool waFirst = true;
        detail::AppendField(wa, waFirst, "enabled", *wingEnabled_ ? "true" : "false");
        if (wingFreq_) detail::AppendField(wa, waFirst, "frequencyHz", detail::FormatNum(*wingFreq_));
        if (wingInnerAmp_) detail::AppendField(wa, waFirst, "innerAmplitudeDeg", detail::FormatNum(*wingInnerAmp_));
        if (wingOuterAmp_) detail::AppendField(wa, waFirst, "outerAmplitudeDeg", detail::FormatNum(*wingOuterAmp_));
        wa += "}";
        detail::AppendField(out, rootFirst, "wingAnimation", wa);
      }

      if (!nodeAnimations_.empty()) {
        std::string arr = "[";
        for (std::size_t i = 0; i < nodeAnimations_.size(); ++i) {
          if (i > 0) arr += ", ";
          const auto& n = nodeAnimations_[i];
          arr += "{";
          bool nf = true;
          detail::AppendField(arr, nf, "node", detail::EscapeJson(n.node));
          detail::AppendField(arr, nf, "axis", detail::EscapeJson(n.axis));
          detail::AppendField(arr, nf, "frequencyHz", detail::FormatNum(n.frequencyHz));
          if (n.amplitudeDeg) {
            detail::AppendField(arr, nf, "amplitudeDeg", detail::FormatNum(*n.amplitudeDeg));
          }
          if (!n.samplesDeg.empty()) {
            std::string s = "[";
            for (std::size_t j = 0; j < n.samplesDeg.size(); ++j) {
              if (j > 0) s += ", ";
              s += detail::FormatNum(n.samplesDeg[j]);
            }
            s += "]";
            detail::AppendField(arr, nf, "samplesDeg", s);
          }
          arr += "}";
        }
        arr += "]";
        detail::AppendField(out, rootFirst, "nodeAnimations", arr);
      }

      if (swarmCount_) {
        std::string sw = "{";
        bool swFirst = true;
        detail::AppendField(sw, swFirst, "count", std::to_string(*swarmCount_));
        if (swarmSpreadYawDeg_) detail::AppendField(sw, swFirst, "spreadYawDeg", detail::FormatNum(*swarmSpreadYawDeg_));
        if (swarmSpreadPitchDeg_) detail::AppendField(sw, swFirst, "spreadPitchDeg", detail::FormatNum(*swarmSpreadPitchDeg_));
        if (swarmSpawnOffsetRadius_) detail::AppendField(sw, swFirst, "spawnOffsetRadius", detail::FormatNum(*swarmSpawnOffsetRadius_));
        if (swarmSpeedJitter_) detail::AppendField(sw, swFirst, "speedJitter", detail::FormatNum(*swarmSpeedJitter_));
        if (swarmFlutterAmplitude_) detail::AppendField(sw, swFirst, "flutterAmplitude", detail::FormatNum(*swarmFlutterAmplitude_));
        if (swarmFlutterFrequencyHz_) detail::AppendField(sw, swFirst, "flutterFrequencyHz", detail::FormatNum(*swarmFlutterFrequencyHz_));
        sw += "}";
        detail::AppendField(out, rootFirst, "swarm", sw);
      }

      if (perchEnabled_) {
        std::string pe = "{";
        bool peFirst = true;
        detail::AppendField(pe, peFirst, "enabled", *perchEnabled_ ? "true" : "false");
        if (perchAttachDistance_) detail::AppendField(pe, peFirst, "attachDistance", detail::FormatNum(*perchAttachDistance_));
        if (perchDetonateCount_) detail::AppendField(pe, peFirst, "detonateCount", std::to_string(*perchDetonateCount_));
        if (perchDetonateDelay_) detail::AppendField(pe, peFirst, "detonateDelay", detail::FormatNum(*perchDetonateDelay_));
        if (perchDetonateRadius_) detail::AppendField(pe, peFirst, "detonateRadius", detail::FormatNum(*perchDetonateRadius_));
        if (perchDetonateSpell_) detail::AppendField(pe, peFirst, "detonateSpell", detail::EscapeJson(*perchDetonateSpell_));
        if (perchDetonateExplosion_) detail::AppendField(pe, peFirst, "detonateExplosion", detail::EscapeJson(*perchDetonateExplosion_));
        pe += "}";
        detail::AppendField(out, rootFirst, "perch", pe);
      }

      if (avoidanceEnabled_ || havokEnabled_ || navmeshEnabled_ || minGroundClearance_ || diveDistance_) {
        std::string av = "{";
        bool avFirst = true;
        if (avoidanceEnabled_) detail::AppendField(av, avFirst, "enabled", *avoidanceEnabled_ ? "true" : "false");
        if (havokEnabled_) detail::AppendField(av, avFirst, "havokEnabled", *havokEnabled_ ? "true" : "false");
        if (navmeshEnabled_) detail::AppendField(av, avFirst, "navmeshEnabled", *navmeshEnabled_ ? "true" : "false");
        if (minGroundClearance_) detail::AppendField(av, avFirst, "minGroundClearance", detail::FormatNum(*minGroundClearance_));
        if (diveDistance_) detail::AppendField(av, avFirst, "diveDistance", detail::FormatNum(*diveDistance_));
        av += "}";
        detail::AppendField(out, rootFirst, "avoidance", av);
      }

      out += "}";
      return out;
    }

    CallResult Register(const FirebirdApiV1* api, std::uint32_t projFormId) const
    {
      if (!api || !api->RegisterProfileJson) {
        return { FirebirdResult_NotReady, "Firebird API unavailable" };
      }
      const std::string json = BuildJson();
      char errBuf[512]{};
      const auto res = api->RegisterProfileJson(projFormId, json.c_str(), errBuf, sizeof(errBuf));
      return { res, errBuf };
    }

    CallResult Patch(const FirebirdApiV1* api, std::uint32_t projFormId) const
    {
      if (!api || !api->PatchProfileJson) {
        return { FirebirdResult_NotReady, "Firebird API unavailable" };
      }
      const std::string json = BuildJson();
      char errBuf[512]{};
      const auto res = api->PatchProfileJson(projFormId, json.c_str(), errBuf, sizeof(errBuf));
      return { res, errBuf };
    }

  private:
    struct NodeAnim
    {
      std::string          node;
      std::string          axis;
      float                frequencyHz;
      std::optional<float> amplitudeDeg;
      std::vector<float>   samplesDeg;
    };

    std::optional<std::string>          casterFilter_;
    std::optional<std::string>          targetMode_;
    std::optional<float>                gravityScale_;
    std::optional<float>                launchDelay_;
    std::optional<float>                launchPitchOffsetDeg_;
    std::optional<float>                maxFlightTime_;
    std::optional<float>                noTargetTimeout_;
    std::optional<std::string>          playerFlightMode_;
    std::optional<float>                searchRadius_;
    std::optional<float>                turnRateDegPerSec_;
    std::optional<float>                accelerateToSpeed_;
    std::optional<float>                meleeEngageDistance_;
    std::optional<float>                meleeTurnMultiplier_;
    std::optional<float>                meleeMinSpeed_;
    std::optional<float>                patrolOrbitRadius_;
    std::optional<float>                guardianOrbitRadius_;
    std::optional<float>                patrolOutdoorHeight_;
    std::optional<float>                patrolIndoorHeight_;
    std::optional<float>                patrolReturnDistance_;
    std::optional<bool>                 ignoreCollisionUntilImpact_;
    std::optional<float>                collisionEnableDistance_;
    std::optional<std::uint32_t>        swarmCount_;
    std::optional<float>                swarmSpreadYawDeg_;
    std::optional<float>                swarmSpreadPitchDeg_;
    std::optional<float>                swarmSpawnOffsetRadius_;
    std::optional<float>                swarmSpeedJitter_;
    std::optional<float>                swarmFlutterAmplitude_;
    std::optional<float>                swarmFlutterFrequencyHz_;
    std::optional<bool>                 perchEnabled_;
    std::optional<float>                perchAttachDistance_;
    std::optional<std::uint32_t>        perchDetonateCount_;
    std::optional<float>                perchDetonateDelay_;
    std::optional<float>                perchDetonateRadius_;
    std::optional<std::string>          perchDetonateSpell_;
    std::optional<std::string>          perchDetonateExplosion_;
    std::optional<bool>                 fireTrailEnabled_;
    std::optional<std::string>          fireTrailSpell_;
    std::optional<float>                fireTrailStep_;
    std::optional<std::uint32_t>        fireTrailMaxDrops_;
    std::optional<bool>                 ghostEnabled_;
    std::optional<bool>                 ghostHideBaseMesh_;
    std::optional<std::string>          ghostMode_;
    std::optional<std::uint32_t>        ghostPhantomCount_;
    std::optional<std::array<float, 4>> ghostStartColor_;
    std::optional<std::array<float, 4>> ghostEndColor_;
    std::optional<float>                ghostStartIntensity_;
    std::optional<float>                ghostEndIntensity_;
    std::optional<float>                ghostRimPower_;
    std::optional<bool>                 wingEnabled_;
    std::optional<float>                wingFreq_;
    std::optional<float>                wingInnerAmp_;
    std::optional<float>                wingOuterAmp_;
    std::optional<bool>                 avoidanceEnabled_;
    std::optional<bool>                 havokEnabled_;
    std::optional<bool>                 navmeshEnabled_;
    std::optional<float>                minGroundClearance_;
    std::optional<float>                diveDistance_;
    std::vector<NodeAnim>               nodeAnimations_;
  };

  // Fluent builder for reversible live editing of loaded Skyrim SpellItems and their effects.
  class SpellEditorBuilder
  {
  public:
    explicit SpellEditorBuilder(std::uint32_t spellFormId) noexcept
    {
      spellEdit_.structSize = sizeof(FirebirdSpellEdit);
      spellEdit_.spellFormId = spellFormId;
    }

    SpellEditorBuilder& Cost(std::int32_t cost) noexcept
    {
      spellEdit_.flags |= FirebirdSpellEdit_CostOverride;
      spellEdit_.costOverride = cost;
      return *this;
    }

    SpellEditorBuilder& ChargeTime(float seconds) noexcept
    {
      spellEdit_.flags |= FirebirdSpellEdit_ChargeTime;
      spellEdit_.chargeTime = seconds;
      return *this;
    }

    SpellEditorBuilder& CastDuration(float seconds) noexcept
    {
      spellEdit_.flags |= FirebirdSpellEdit_CastDuration;
      spellEdit_.castDuration = seconds;
      return *this;
    }

    SpellEditorBuilder& Range(float units) noexcept
    {
      spellEdit_.flags |= FirebirdSpellEdit_Range;
      spellEdit_.range = units;
      return *this;
    }

    SpellEditorBuilder& IgnoreResistance(bool value) noexcept
    {
      spellEdit_.flags |= FirebirdSpellEdit_IgnoreResistance;
      spellEdit_.ignoreResistance = value ? 1u : 0u;
      return *this;
    }

    SpellEditorBuilder& NoAbsorb(bool value) noexcept
    {
      spellEdit_.flags |= FirebirdSpellEdit_NoAbsorb;
      spellEdit_.noAbsorb = value ? 1u : 0u;
      return *this;
    }

    SpellEditorBuilder& NoDualCastMods(bool value) noexcept
    {
      spellEdit_.flags |= FirebirdSpellEdit_NoDualCastMods;
      spellEdit_.noDualCastMods = value ? 1u : 0u;
      return *this;
    }

    SpellEditorBuilder& ModifyEffect(
      std::uint32_t               index,
      std::optional<float>        magnitude,
      std::optional<std::uint32_t> area = std::nullopt,
      std::optional<std::uint32_t> duration = std::nullopt,
      std::optional<float>        cost = std::nullopt)
    {
      EffectOp op{};
      op.kind = EffectOp::Kind::Modify;
      op.index = index;
      op.values = MakeEffectValues(magnitude, area, duration, cost);
      ops_.push_back(op);
      return *this;
    }

    SpellEditorBuilder& AddEffect(
      std::uint32_t mgefFormId,
      float         magnitude,
      std::uint32_t area = 0,
      std::uint32_t duration = 0,
      float         cost = 0.0f)
    {
      EffectOp op{};
      op.kind = EffectOp::Kind::Add;
      op.mgefFormId = mgefFormId;
      op.values = MakeEffectValues(magnitude, area, duration, cost);
      ops_.push_back(op);
      return *this;
    }

    SpellEditorBuilder& RemoveEffect(std::uint32_t index)
    {
      EffectOp op{};
      op.kind = EffectOp::Kind::Remove;
      op.index = index;
      ops_.push_back(op);
      return *this;
    }

    [[nodiscard]] FirebirdResult Apply(const FirebirdApiV1* api) const noexcept
    {
      if (!api || !api->EditSpell || !api->SetSpellEffect || !api->AddSpellEffect || !api->RemoveSpellEffect) {
        return FirebirdResult_NotReady;
      }
      if (spellEdit_.flags != 0) {
        if (const auto res = api->EditSpell(&spellEdit_); res != FirebirdResult_Ok) {
          return res;
        }
      }
      for (const auto& op : ops_) {
        FirebirdResult res = FirebirdResult_Ok;
        switch (op.kind) {
          case EffectOp::Kind::Modify:
            res = api->SetSpellEffect(spellEdit_.spellFormId, op.index, &op.values);
            break;
          case EffectOp::Kind::Add:
            res = api->AddSpellEffect(spellEdit_.spellFormId, op.mgefFormId, &op.values, nullptr);
            break;
          case EffectOp::Kind::Remove:
            res = api->RemoveSpellEffect(spellEdit_.spellFormId, op.index);
            break;
        }
        if (res != FirebirdResult_Ok) {
          return res;
        }
      }
      return FirebirdResult_Ok;
    }

  private:
    struct EffectOp
    {
      enum class Kind : std::uint8_t { Modify, Add, Remove };
      Kind                 kind{ Kind::Modify };
      std::uint32_t        index{};
      std::uint32_t        mgefFormId{};
      FirebirdEffectValues values{};
    };

    static FirebirdEffectValues MakeEffectValues(
      std::optional<float>         magnitude,
      std::optional<std::uint32_t> area,
      std::optional<std::uint32_t> duration,
      std::optional<float>         cost) noexcept
    {
      FirebirdEffectValues v{};
      v.structSize = sizeof(FirebirdEffectValues);
      if (magnitude) { v.flags |= FirebirdEffectValue_Magnitude; v.magnitude = *magnitude; }
      if (area) { v.flags |= FirebirdEffectValue_Area; v.area = *area; }
      if (duration) { v.flags |= FirebirdEffectValue_Duration; v.duration = *duration; }
      if (cost) { v.flags |= FirebirdEffectValue_Cost; v.cost = *cost; }
      return v;
    }

    FirebirdSpellEdit     spellEdit_{};
    std::vector<EffectOp> ops_{};
  };

  class GuardianBuilder
  {
  public:
    GuardianBuilder(std::uint32_t enhancementEffectId, std::uint32_t attackSpellId) noexcept
    {
      desc_.structSize = sizeof(FirebirdGuardianDesc);
      desc_.enhancementEffectId = enhancementEffectId;
      desc_.attackSpellId = attackSpellId;
      desc_.spawnIntervalSec = 3.0f;
      desc_.enemyRadius = 1200.0f;
    }

    GuardianBuilder& EnhancementSpell(std::uint32_t spellId) noexcept { desc_.enhancementSpellId = spellId; return *this; }
    GuardianBuilder& GuardianProjectile(std::uint32_t projId) noexcept { desc_.guardianProjectileId = projId; return *this; }
    GuardianBuilder& QuotaGlobal(std::uint32_t globId) noexcept { desc_.quotaGlobalId = globId; return *this; }
    GuardianBuilder& SpawnInterval(float seconds) noexcept { desc_.spawnIntervalSec = seconds; return *this; }
    GuardianBuilder& EnemyRadius(float units) noexcept { desc_.enemyRadius = units; return *this; }

    [[nodiscard]] const FirebirdGuardianDesc& Desc() const noexcept { return desc_; }

    [[nodiscard]] FirebirdResult Register(const FirebirdApiV1* api) const noexcept
    {
      if (!api || !api->RegisterGuardian) {
        return FirebirdResult_NotReady;
      }
      return api->RegisterGuardian(&desc_);
    }

  private:
    FirebirdGuardianDesc desc_{};
  };

  class LaunchBuilder
  {
  public:
    LaunchBuilder(std::uint32_t casterFormId, std::uint32_t spellFormId) noexcept
    {
      req_.structSize = sizeof(FirebirdLaunchRequest);
      req_.casterFormId = casterFormId;
      req_.spellFormId = spellFormId;
    }

    LaunchBuilder& Target(std::uint32_t targetFormId) noexcept { req_.forcedTargetFormId = targetFormId; return *this; }
    LaunchBuilder& Origin(float x, float y, float z) noexcept
    {
      req_.flags |= FirebirdLaunch_Origin;
      req_.originX = x;
      req_.originY = y;
      req_.originZ = z;
      return *this;
    }
    LaunchBuilder& Angles(float pitchRad, float yawRad) noexcept
    {
      req_.flags |= FirebirdLaunch_Angles;
      req_.pitchRad = pitchRad;
      req_.yawRad = yawRad;
      return *this;
    }
    LaunchBuilder& OverrideTurnRate(float degPerSec) noexcept
    {
      req_.flags |= FirebirdLaunch_TurnRate;
      req_.overrideTurnRateDegPerSec = degPerSec;
      return *this;
    }
    LaunchBuilder& OverrideSpeed(float unitsPerSec) noexcept
    {
      req_.flags |= FirebirdLaunch_Speed;
      req_.overrideSpeed = unitsPerSec;
      return *this;
    }
    LaunchBuilder& OverrideFlightMode(FirebirdPlayerFlightMode mode) noexcept
    {
      req_.flags |= FirebirdLaunch_FlightMode;
      req_.overrideFlightMode = static_cast<std::uint32_t>(mode);
      return *this;
    }

    [[nodiscard]] const FirebirdLaunchRequest& Request() const noexcept { return req_; }

    [[nodiscard]] FirebirdResult Launch(const FirebirdApiV1* api, std::uint32_t* outHandle = nullptr) const noexcept
    {
      if (!api || !api->LaunchGuidedSpell) {
        return FirebirdResult_NotReady;
      }
      return api->LaunchGuidedSpell(&req_, outHandle);
    }

  private:
    FirebirdLaunchRequest req_{};
  };

  // Convenience helper for SKSE MessagingInterface handshake (works with any CommonLibSSE / NG MessagingInterface).
  template <class MessagingInterfaceT>
  [[nodiscard]] inline const FirebirdApiV1* RequestViaMessaging(
    const MessagingInterfaceT* messaging,
    std::uint32_t              requestedVersion = FIREBIRD_API_VERSION) noexcept
  {
    if (!messaging) {
      return nullptr;
    }
    FirebirdApiRequest req{};
    req.structSize = sizeof(FirebirdApiRequest);
    req.requestedVersion = requestedVersion;
    req.api = nullptr;
    if (!messaging->Dispatch(FIREBIRD_MSG_REQUEST_API, &req, sizeof(req), FIREBIRD_PLUGIN_NAME)) {
      return nullptr;
    }
    if (!req.api || req.api->apiVersion < requestedVersion || req.api->structSize < sizeof(FirebirdApiV1)) {
      return nullptr;
    }
    return req.api;
  }
}
