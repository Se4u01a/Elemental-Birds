module;

#include "PCH.h"

export module Firebird.ProjectileAnimation;
import Firebird.Config;
import Firebird.FlightMath;
import Firebird.Settings;

export namespace Firebird
{
  struct AnimationState
  {
    bool  perched{ false };
    bool  armed{ false };
    float phaseOffset{ 0.0f };
    float speedScale{ 1.0f };
  };

  class ProjectileAnimator
  {
  public:
    ProjectileAnimator() = default;

    explicit ProjectileAnimator(const std::vector<Config::NodeAnimationConfig>& nodes) : nodes_(nodes) {}

    [[nodiscard]] bool IsEnabled(const Config::WingAnimationConfig& wings) const noexcept
    {
      return wings.params.enabled || !nodes_.empty();
    }

    // Main thread only. Resolve the 3D and its nodes each frame because the engine can recreate them.
    void Update(
      RE::Projectile& projectile,
      const ResolvedProfile& profile,
      const Flight::FlightController& flight,
      const Flight::WingFlapFrame* wingFrame,
      float pitch,
      float yawRate,
      const AnimationState& animState = {})
    {
      auto* root3d = projectile.Get3D(false);
      auto* root = root3d ? root3d->AsNode() : nullptr;
      if (!root) {
        return;
      }

      bool touched = false;
      const auto findNode = [&](const std::string& name, bool allowRoot) -> RE::NiAVObject* {
        if (name.empty()) {
          return nullptr;
        }
        auto* node = root->GetObjectByName(RE::BSFixedString(name));
        if (!node || (!allowRoot && node == root)) {
          return nullptr;
        }
        return node;
      };

      const auto applyRotation = [&](const std::string& name, Flight::RotationAxis axis, float angle, bool allowRoot) {
        auto* node = findNode(name, allowRoot);
        if (!node) {
          return;
        }
        switch (axis) {
          case Flight::RotationAxis::X: node->local.rotate.MakeXRotation(angle); break;
          case Flight::RotationAxis::Y: node->local.rotate.MakeYRotation(angle); break;
          case Flight::RotationAxis::Z: node->local.rotate.MakeZRotation(angle); break;
        }
        touched = true;
      };

      const auto stateMatches = [&](Config::NodeAnimationState state) noexcept {
        switch (state) {
          case Config::NodeAnimationState::All: return true;
          case Config::NodeAnimationState::Flight: return !animState.perched;
          case Config::NodeAnimationState::Perched: return animState.perched && !animState.armed;
          case Config::NodeAnimationState::Armed: return animState.perched && animState.armed;
          default: return false;
        }
      };

      const float speedScale =
        (std::isfinite(animState.speedScale) && animState.speedScale > 0.1f) ? animState.speedScale : 1.0f;

      for (const auto& animation : nodes_) {
        if (!stateMatches(animation.state)) {
          continue;
        }
        const float freq = (animation.frequencyHz > 0.0f ? animation.frequencyHz : 1.0f) * speedScale;
        const float effectiveElapsed = flight.Elapsed() + (animState.phaseOffset / freq);

        if (animation.channel == Config::NodeAnimationChannel::Translate) {
          auto* node = findNode(animation.node, false);
          if (!node) {
            continue;
          }
          if (!animation.samplesVec3.empty()) {
            const auto pos = Flight::SampleBakedTranslation(effectiveElapsed, freq, animation.samplesVec3);
            node->local.translate.x = pos.x;
            node->local.translate.y = pos.y;
            node->local.translate.z = pos.z;
          } else {
            const float value = !animation.samples.empty() ?
              (animation.bias + Flight::SampleBakedScalar(effectiveElapsed, freq, animation.samples)) :
              Flight::SampleNodeScalar(effectiveElapsed, freq, animation.amplitude.value_or(0.0f), animation.bias);
            switch (animation.axis) {
              case Flight::RotationAxis::X: node->local.translate.x = value; break;
              case Flight::RotationAxis::Y: node->local.translate.y = value; break;
              case Flight::RotationAxis::Z: node->local.translate.z = value; break;
            }
          }
          touched = true;
        } else {
          const auto angle = animation.samplesDeg.empty() ?
            Flight::SampleNodeRotation(effectiveElapsed, freq, animation.amplitudeDeg) :
            Flight::SampleBakedRotation(effectiveElapsed, freq, animation.samplesDeg);
          applyRotation(animation.node, animation.axis, angle, false);
        }
      }

      if (wingFrame) {
        const auto& wings = profile.config.wingAnimation;
        const bool launch = flight.Phase() == Flight::FlightPhase::Launch;
        const auto pose = wingFlap_.Step(*wingFrame, pitch, yawRate, launch, profile.WingFlap());
        const auto axis = wings.params.axis;
        if (wings.params.bankMaxDeg > 0.0f) {
          applyRotation(wings.bodyNode, axis, pose.bodyBankRad, true);
        }
        applyRotation(wings.rightInnerNode, axis, pose.rightInnerRad, true);
        applyRotation(wings.rightOuterNode, axis, pose.rightOuterRad, true);
        applyRotation(wings.leftInnerNode, axis, pose.leftInnerRad, true);
        applyRotation(wings.leftOuterNode, axis, pose.leftOuterRad, true);
      }

      if (touched) {
        RE::NiUpdateData updateData{ 0.0f, RE::NiUpdateData::Flag::kNone };
        root->Update(updateData);
      }
    }

  private:
    std::vector<Config::NodeAnimationConfig> nodes_;
    Flight::WingFlapController wingFlap_;
  };
}
