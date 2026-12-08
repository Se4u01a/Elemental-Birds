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
  inline constexpr float         kDefaultFlutterAmplitude = 0.0f;
  inline constexpr float         kDefaultFlutterFrequencyHz = 1.35f;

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
    float         flutterAmplitude{ kDefaultFlutterAmplitude };
    float         flutterFrequencyHz{ kDefaultFlutterFrequencyHz };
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
    float               animationSpeedScale{ 1.0f };
    float               launchDelayOffset{ 0.0f };
    std::uint32_t       flightSeed{ 0u };
  };

  [[nodiscard]] inline std::uint32_t HashMix(std::uint32_t x) noexcept
  {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
  }

  // Deterministic pseudo-random float in [0.0, 1.0).
  [[nodiscard]] inline float HashUnitFloat(std::uint32_t seed, std::uint32_t salt) noexcept
  {
    const std::uint32_t h = HashMix(seed ^ (salt * 0x9E3779B9u + 0x85EBCA6Bu));
    return static_cast<float>(h & 0x00FFFFFFu) / 16777216.0f;
  }

  // Deterministic pseudo-random float in [-1.0, +1.0].
  [[nodiscard]] inline float HashSignedFloat(std::uint32_t seed, std::uint32_t salt) noexcept
  {
    return HashUnitFloat(seed, salt) * 2.0f - 1.0f;
  }

  // Computes deterministic fan launch pose for siblingIndex in [1 .. totalCount - 1].
  // Sibling 0 is the engine-spawned primary projectile at baseAngles.
  // When seed == 0, produces a clean symmetric fan; when seed != 0, adds organic chaotic scatter.
  [[nodiscard]] inline SiblingLaunchPlan ComputeSiblingLaunch(
    std::uint32_t              siblingIndex,
    std::uint32_t              totalCount,
    const Flight::Vec3&        baseOrigin,
    const Flight::EulerAngles& baseAngles,
    const SwarmParams&         params,
    std::uint32_t              seed = 0u) noexcept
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

    const std::uint32_t siblingSeed = seed != 0u ? HashMix(seed ^ (idx * 0x9E3779B9u + 0x27D4EB2Du)) : 0u;
    const bool chaotic = siblingSeed != 0u;

    const float halfYawRad = 0.5f * std::clamp(params.spreadYawDeg, 0.0f, 180.0f) * Flight::kDegToRad;
    float yawOffset = signedSlot * halfYawRad;
    if (chaotic) {
      yawOffset += HashSignedFloat(siblingSeed, 1u) * halfYawRad * 0.38f;
    }

    // Gentle upward arc on outer siblings (Skyrim pitch: negative pitches UP), with vertical scatter when seeded.
    const float pitchSpreadRad = std::clamp(params.spreadPitchDeg, 0.0f, 90.0f) * Flight::kDegToRad;
    float arcLift = -pitchSpreadRad * (0.25f + 0.65f * std::abs(signedSlot));
    if (chaotic) {
      arcLift += HashSignedFloat(siblingSeed, 2u) * pitchSpreadRad * 0.65f;
    }

    const float yaw = Flight::WrapAngle(baseAngles.yaw + yawOffset);
    const float pitch = std::clamp(baseAngles.pitch + arcLift, -Flight::kHalfPi + 0.08f, Flight::kHalfPi - 0.08f);

    // Offset sideways, vertically, and slightly forward/back in the cast plane so butterflies never overlap at t=0.
    const float fwdX = std::sin(baseAngles.yaw);
    const float fwdY = std::cos(baseAngles.yaw);
    const float rightX = std::cos(baseAngles.yaw);
    const float rightY = -std::sin(baseAngles.yaw);
    const float radius = std::clamp(params.spawnOffsetRadius, 0.0f, 120.0f);
    float lateral = signedSlot * radius;
    float vertical = (0.35f + 0.45f * (1.0f - std::abs(signedSlot))) * radius * 0.65f;
    float forward = 0.0f;
    if (chaotic) {
      lateral += HashSignedFloat(siblingSeed, 3u) * radius * 0.45f;
      vertical += HashSignedFloat(siblingSeed, 4u) * radius * 0.55f;
      forward = HashSignedFloat(siblingSeed, 5u) * radius * 0.50f;
    }

    const float jitterAmp = std::clamp(params.speedJitter, 0.0f, 0.4f);
    float speedMult = 1.0f;
    if (chaotic) {
      speedMult = std::clamp(1.0f + HashSignedFloat(siblingSeed, 6u) * jitterAmp, 0.6f, 1.4f);
    } else {
      const float jitterSign = (idx % 2u == 0u) ? 1.0f : -1.0f;
      const float jitterScale = 0.45f + 0.55f * std::abs(signedSlot);
      speedMult = std::clamp(1.0f + jitterSign * jitterAmp * jitterScale, 0.6f, 1.4f);
    }

    const float phaseOffset = chaotic
      ? HashUnitFloat(siblingSeed, 7u)
      : (count > 0u ? static_cast<float>(idx) / static_cast<float>(count) : 0.0f);
    const float animSpeedScale = chaotic ? (0.86f + 0.30f * HashUnitFloat(siblingSeed, 8u)) : 1.0f;
    const float launchDelayOffset = chaotic ? (0.04f + 0.28f * HashUnitFloat(siblingSeed, 9u)) : 0.0f;

    return SiblingLaunchPlan{
      .origin = {
        baseOrigin.x + rightX * lateral + fwdX * forward,
        baseOrigin.y + rightY * lateral + fwdY * forward,
        baseOrigin.z + vertical
      },
      .angles = { pitch, yaw },
      .speedMultiplier = speedMult,
      .animationPhaseOffset = phaseOffset,
      .animationSpeedScale = animSpeedScale,
      .launchDelayOffset = launchDelayOffset,
      .flightSeed = siblingSeed
    };
  }

  // Smooth multi-frequency 3D butterfly weave perpendicular to the flight direction + vertical bob.
  // Tapers smoothly to zero as the butterfly closes within attachDistance of its target so landing stays crisp.
  [[nodiscard]] inline Flight::Vec3 ComputeSwarmFlutterOffset(
    float               elapsedSec,
    std::uint32_t       seed,
    const Flight::Vec3& flightDir,
    float               targetDistance,
    float               attachDistance,
    const SwarmParams&  params) noexcept
  {
    const float amp = std::clamp(params.flutterAmplitude, 0.0f, 300.0f);
    if (amp <= 0.01f || !std::isfinite(elapsedSec)) {
      return {};
    }

    // Distance taper: full weave beyond attachDistance + 240 u, zero inside attachDistance + 25 u.
    float taper = 1.0f;
    if (std::isfinite(targetDistance) && targetDistance >= 0.0f) {
      const float inner = std::max(24.0f, attachDistance + 25.0f);
      const float outer = inner + 215.0f;
      const float t = std::clamp((targetDistance - inner) / (outer - inner), 0.0f, 1.0f);
      taper = t * t * (3.0f - 2.0f * t);  // smoothstep
      if (taper <= 1.0e-4f) {
        return {};
      }
    }

    const std::uint32_t s = seed != 0u ? seed : 0x51A7BEEFu;
    const float baseFreq = std::clamp(params.flutterFrequencyHz, 0.2f, 6.0f);
    const float freqDrift = 0.78f + 0.44f * HashUnitFloat(s, 11u);
    const float w1 = Flight::kTwoPi * baseFreq * freqDrift;
    const float w2 = w1 * 1.6180339f;  // golden ratio avoids periodic lockstep
    const float w3 = w1 * 0.673f;

    const float p1 = HashUnitFloat(s, 12u) * Flight::kTwoPi;
    const float p2 = HashUnitFloat(s, 13u) * Flight::kTwoPi;
    const float p3 = HashUnitFloat(s, 14u) * Flight::kTwoPi;
    const float p4 = HashUnitFloat(s, 15u) * Flight::kTwoPi;

    // Lateral weave (right axis) and vertical flutter (world Z) plus persistent approach arc bias.
    const float sideBias = HashSignedFloat(s, 16u) * 0.35f;
    const float vertBias = HashSignedFloat(s, 17u) * 0.25f;

    const float lateralWave =
      0.62f * std::sin(elapsedSec * w1 + p1) +
      0.38f * std::sin(elapsedSec * w2 + p2) +
      sideBias;
    const float verticalWave =
      0.58f * std::sin(elapsedSec * (w1 * 1.23f) + p3) +
      0.42f * std::cos(elapsedSec * w3 + p4) +
      vertBias;

    Flight::Vec3 horizRight{ flightDir.y, -flightDir.x, 0.0f };
    if (const auto unitRight = horizRight.Normalized()) {
      horizRight = *unitRight;
    } else {
      horizRight = { 1.0f, 0.0f, 0.0f };
    }

    const float latDist = amp * taper * lateralWave;
    const float verDist = amp * 0.62f * taper * verticalWave;
    return {
      horizRight.x * latDist,
      horizRight.y * latDist,
      verDist
    };
  }

  // Asynchronous speed surge modulation so swarm members dart and hover-slow independently.
  [[nodiscard]] inline float ComputeSwarmSpeedWave(
    float              elapsedSec,
    std::uint32_t      seed,
    const SwarmParams& params) noexcept
  {
    const float amp = std::clamp(params.flutterAmplitude, 0.0f, 300.0f);
    if (amp <= 0.01f || !std::isfinite(elapsedSec)) {
      return 1.0f;
    }
    const std::uint32_t s = seed != 0u ? seed : 0x51A7BEEFu;
    const float freq = std::clamp(params.flutterFrequencyHz, 0.2f, 6.0f) * (0.65f + 0.50f * HashUnitFloat(s, 21u));
    const float phase = HashUnitFloat(s, 22u) * Flight::kTwoPi;
    const float depth = std::clamp(amp / 100.0f, 0.0f, 1.0f) * 0.16f;
    return 1.0f + depth * std::sin(elapsedSec * Flight::kTwoPi * freq + phase);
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
