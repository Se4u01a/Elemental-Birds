module;

#include "PCH.h"

export module Firebird.ProjectileAnimation;
import Firebird.Config;
import Firebird.FlightMath;
import Firebird.Settings;

export namespace Firebird
{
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
      float yawRate)
    {
      auto* root3d = projectile.Get3D(false);
      auto* root = root3d ? root3d->AsNode() : nullptr;
      if (!root) {
        return;
      }

      bool touched = false;
      const auto applyRotation = [&](const std::string& name, Flight::RotationAxis axis, float angle, bool allowRoot) {
        if (name.empty()) {
          return;
        }
        auto* node = root->GetObjectByName(RE::BSFixedString(name));
        if (!node || (!allowRoot && node == root)) {
          return;
        }
        switch (axis) {
          case Flight::RotationAxis::X: node->local.rotate.MakeXRotation(angle); break;
          case Flight::RotationAxis::Y: node->local.rotate.MakeYRotation(angle); break;
          case Flight::RotationAxis::Z: node->local.rotate.MakeZRotation(angle); break;
        }
        touched = true;
      };

      for (const auto& animation : nodes_) {
        const auto angle = animation.samplesDeg.empty() ?
          Flight::SampleNodeRotation(flight.Elapsed(), animation.frequencyHz, animation.amplitudeDeg) :
          Flight::SampleBakedRotation(flight.Elapsed(), animation.frequencyHz, animation.samplesDeg);
        applyRotation(animation.node, animation.axis, angle, false);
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
