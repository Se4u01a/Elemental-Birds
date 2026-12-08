module;

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

export module Firebird.Swarm;
import Firebird.FlightMath;

export namespace Firebird::Swarm
{
  inline constexpr std::uint32_t kMinSwarmCount = 1u;
  inline constexpr std::uint32_t kMaxSwarmCount = 16u;
  inline constexpr float         kDefaultSpreadYawDeg = 38.0f;
  inline constexpr float         kDefaultSpreadPitchDeg = 14.0f;
  inline constexpr float         kDefaultSpawnOffsetRadius = 18.0f;
  inline constexpr float         kDefaultSpeedJitter = 0.10f;

  inline constexpr float         kDefaultAttachDistance = 64.0f;
  inline constexpr float         kDefaultSurfaceOffset = 14.0f;
  inline constexpr float         kDefaultMaxPerchTime = 15.0f;
  inline constexpr std::uint32_t kDefaultDetonateCount = 5u;
  inline constexpr float         kDefaultDetonateDelay = 1.0f;
  inline constexpr float         kDefaultDetonateRadius = 320.0f;

  struct SwarmParams
  {
    std::uint32_t count{ 1u };
    float         spreadYawDeg{ kDefaultSpreadYawDeg };
    float         spreadPitchDeg{ kDefaultSpreadPitchDeg };
    float         spawnOffsetRadius{ kDefaultSpawnOffsetRadius };
    float         speedJitter{ kDefaultSpeedJitter };
  };

  struct PerchParams
  {
    bool          enabled{ false };
    float         attachDistance{ kDefaultAttachDistance };
    float         surfaceOffset{ kDefaultSurfaceOffset };
    float         maxPerchTime{ kDefaultMaxPerchTime };
    std::uint32_t detonateCount{ kDefaultDetonateCount };
    float         detonateDelay{ kDefaultDetonateDelay };
    float         detonateRadius{ kDefaultDetonateRadius };
  };

  struct SiblingLaunchPlan
  {
    Flight::Vec3        origin{};
    Flight::EulerAngles angles{};
    float               speedMultiplier{ 1.0f };
    float               animationPhaseOffset{ 0.0f };
  };

  // Computes deterministic fan launch pose for siblingIndex in [1 .. totalCount - 1].
  // Sibling 0 is the engine-spawned primary projectile at baseAngles.
  [[nodiscard]] inline SiblingLaunchPlan ComputeSiblingLaunch(
    std::uint32_t              siblingIndex,
    std::uint32_t              totalCount,
    const Flight::Vec3&        baseOrigin,
    const Flight::EulerAngles& baseAngles,
    const SwarmParams&         params) noexcept
  {
    const std::uint32_t count = std::clamp(totalCount, kMinSwarmCount, kMaxSwarmCount);
    const std::uint32_t idx = std::min(siblingIndex, count - 1u);

    // Map sibling indices 1..N-1 symmetrically around 0 (primary stays centered at 0).
    // Example for count = 5: primary=0, siblings -> -1.0, -0.5, +0.5, +1.0.
    float signedSlot = 0.0f;
    if (count > 1u && idx > 0u) {
      const std::uint32_t pairRank = (idx + 1u) / 2u;  // 1, 1, 2, 2, ...
      const float sign = (idx % 2u == 1u) ? -1.0f : 1.0f;
      const float maxPairs = static_cast<float>(count / 2u);
      signedSlot = sign * (static_cast<float>(pairRank) / std::max(maxPairs, 1.0f));
    }

    const float halfYawRad = 0.5f * std::clamp(params.spreadYawDeg, 0.0f, 180.0f) * Flight::kDegToRad;
    const float yawOffset = signedSlot * halfYawRad;

    // Gentle upward arc on outer siblings (Skyrim pitch: negative pitches UP).
    const float pitchSpreadRad = std::clamp(params.spreadPitchDeg, 0.0f, 90.0f) * Flight::kDegToRad;
    const float arcLift = -pitchSpreadRad * (0.25f + 0.65f * std::abs(signedSlot));

    const float yaw = Flight::WrapAngle(baseAngles.yaw + yawOffset);
    const float pitch = std::clamp(baseAngles.pitch + arcLift, -Flight::kHalfPi + 0.08f, Flight::kHalfPi - 0.08f);

    // Offset sideways and slightly up in the cast plane so butterflies never overlap at t=0.
    const float rightX = std::cos(baseAngles.yaw);
    const float rightY = -std::sin(baseAngles.yaw);
    const float radius = std::clamp(params.spawnOffsetRadius, 0.0f, 120.0f);
    const float lateral = signedSlot * radius;
    const float vertical = (0.35f + 0.45f * (1.0f - std::abs(signedSlot))) * radius * 0.65f;

    const float jitterAmp = std::clamp(params.speedJitter, 0.0f, 0.4f);
    const float jitterSign = (idx % 2u == 0u) ? 1.0f : -1.0f;
    const float jitterScale = 0.45f + 0.55f * std::abs(signedSlot);
    const float speedMult = std::clamp(1.0f + jitterSign * jitterAmp * jitterScale, 0.6f, 1.4f);

    const float phaseOffset = count > 0u ? static_cast<float>(idx) / static_cast<float>(count) : 0.0f;

    return SiblingLaunchPlan{
      .origin = {
        baseOrigin.x + rightX * lateral,
        baseOrigin.y + rightY * lateral,
        baseOrigin.z + vertical
      },
      .angles = { pitch, yaw },
      .speedMultiplier = speedMult,
      .animationPhaseOffset = phaseOffset
    };
  }

  struct PerchPose
  {
    Flight::Vec3        position{};
    Flight::EulerAngles angles{};
  };

  // Golden-angle surface distribution around an actor's upper body when no humanoid bone is resolved.
  [[nodiscard]] inline PerchPose ComputeFallbackPerchPose(
    std::uint32_t       slotIndex,
    const Flight::Vec3& targetPos,
    float               targetYaw,
    float               targetHeight,
    float               targetRadius,
    float               surfaceOffset) noexcept
  {
    constexpr float kGoldenAngle = 2.39996323f;  // ~137.5 deg
    const float h = std::isfinite(targetHeight) && targetHeight > 10.0f ? targetHeight : 120.0f;
    const float r = std::isfinite(targetRadius) && targetRadius > 4.0f ? targetRadius : 22.0f;
    const float offset = std::clamp(surfaceOffset, 0.0f, 80.0f);

    const float angle = Flight::WrapAngle(targetYaw + static_cast<float>(slotIndex) * kGoldenAngle + 0.45f);
    const std::uint32_t tier = slotIndex % 5u;
    constexpr float kHeightFractions[5] = { 0.72f, 0.64f, 0.78f, 0.56f, 0.85f };
    const float z = targetPos.z + h * kHeightFractions[tier];

    const float radial = r + offset;
    const float outX = std::sin(angle);
    const float outY = std::cos(angle);

    // Orient butterfly facing outward & slightly upward from the enemy's surface.
    return PerchPose{
      .position = { targetPos.x + outX * radial, targetPos.y + outY * radial, z },
      .angles = { -0.35f, angle }
    };
  }

  // Offsets a resolved 3D bone world position outward onto the actor's armor/skin surface.
  [[nodiscard]] inline PerchPose ComputeBonePerchPose(
    std::uint32_t       slotIndex,
    const Flight::Vec3& boneWorldPos,
    const Flight::Vec3& actorCenterPos,
    float               actorYaw,
    float               surfaceOffset) noexcept
  {
    constexpr float kSlotYawOffsets[8] = {
      0.35f,   // front-right chest
      1.35f,   // right shoulder
      -1.35f,  // left shoulder
      0.0f,    // head / crown
      2.65f,   // back-right
      -2.65f,  // back-left
      0.95f,   // right ribs
      -0.95f   // left ribs
    };
    const float offset = std::clamp(surfaceOffset, 0.0f, 80.0f);
    const float localYaw = kSlotYawOffsets[slotIndex % 8u];
    const float fallbackAngle = Flight::WrapAngle(actorYaw + localYaw);

    Flight::Vec3 radial{ boneWorldPos.x - actorCenterPos.x, boneWorldPos.y - actorCenterPos.y, 0.0f };
    Flight::Vec3 outDir{};
    if (const auto unit = radial.Normalized(); unit && radial.Length() > 4.0f) {
      outDir = *unit;
    } else {
      outDir = { std::sin(fallbackAngle), std::cos(fallbackAngle), 0.0f };
    }

    const float facingYaw = std::atan2(outDir.x, outDir.y);
    const float zLift = (slotIndex % 8u == 3u) ? (offset * 0.70f) : 0.0f;

    return PerchPose{
      .position = {
        boneWorldPos.x + outDir.x * offset,
        boneWorldPos.y + outDir.y * offset,
        boneWorldPos.z + zLift
      },
      .angles = { -0.30f, facingYaw }
    };
  }

  struct PerchGroupState
  {
    bool  armed{ false };
    float countdown{ 0.0f };

    void Reset() noexcept
    {
      armed = false;
      countdown = 0.0f;
    }
  };

  struct PerchGroupStep
  {
    bool  armed{ false };
    bool  detonateNow{ false };
    float countdown{ 0.0f };
  };

  // Advances a single (target, projectileProfile) perch stack by deltaSeconds.
  // Once perchedCount reaches detonateCount, arms a countdown of detonateDelay seconds;
  // when countdown >= detonateDelay, signals detonateNow and resets the group.
  [[nodiscard]] inline PerchGroupStep StepPerchGroup(
    PerchGroupState& state,
    std::uint32_t    perchedCount,
    std::uint32_t    detonateCount,
    float            detonateDelay,
    float            deltaSeconds) noexcept
  {
    const std::uint32_t threshold = std::max(1u, detonateCount);
    const float delay = std::isfinite(detonateDelay) ? std::max(0.0f, detonateDelay) : kDefaultDetonateDelay;
    const float dt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;

    if (perchedCount == 0u) {
      state.Reset();
      return {};
    }

    if (!state.armed && perchedCount >= threshold) {
      state.armed = true;
      state.countdown = 0.0f;
    }

    if (!state.armed) {
      return PerchGroupStep{ .armed = false, .detonateNow = false, .countdown = 0.0f };
    }

    state.countdown += dt;
    if (state.countdown >= delay) {
      state.Reset();
      return PerchGroupStep{ .armed = false, .detonateNow = true, .countdown = delay };
    }

    return PerchGroupStep{ .armed = true, .detonateNow = false, .countdown = state.countdown };
  }
}
