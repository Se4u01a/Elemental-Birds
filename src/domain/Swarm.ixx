module;

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>

export module Firebird.Swarm;
import Firebird.FlightMath;

export namespace Firebird::Swarm
{
  inline constexpr std::uint32_t kMinSwarmCount = 1u;
  inline constexpr std::uint32_t kMaxSwarmCount = 16u;
  inline constexpr float         kMaxSpreadYawDeg = 360.0f;
  inline constexpr float         kMaxSpawnOffsetRadius = 240.0f;
  inline constexpr float         kSurroundSpreadThresholdDeg = 300.0f;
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

  struct AmbientOrbitEnvelope
  {
    float       orbitRadius{ 170.0f };
    float       outdoorHeight{ 125.0f };
    float       indoorHeight{ 110.0f };
    std::int8_t orbitDirection{ 1 };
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

  // Computes deterministic launch pose for siblingIndex in [1 .. totalCount - 1].
  // Sibling 0 is the engine-spawned primary projectile at baseAngles.
  // When spreadYawDeg >= 300 deg, spawns a 360-degree ambient surround cloud around baseOrigin.
  // Otherwise, spawns a forward fan (symmetric when seed == 0, organically scattered when seed != 0).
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

    const std::uint32_t siblingSeed = seed != 0u ? HashMix(seed ^ (idx * 0x9E3779B9u + 0x27D4EB2Du)) : 0u;
    const bool chaotic = siblingSeed != 0u;

    const float clampedSpreadYaw = std::clamp(params.spreadYawDeg, 0.0f, kMaxSpreadYawDeg);
    const float pitchSpreadRad = std::clamp(params.spreadPitchDeg, 0.0f, 90.0f) * Flight::kDegToRad;
    const float radius = std::clamp(params.spawnOffsetRadius, 0.0f, kMaxSpawnOffsetRadius);
    const float jitterAmp = std::clamp(params.speedJitter, 0.0f, 0.4f);

    const float phaseOffset = chaotic
      ? HashUnitFloat(siblingSeed, 7u)
      : (count > 0u ? static_cast<float>(idx) / static_cast<float>(count) : 0.0f);
    const float animSpeedScale = chaotic ? (0.86f + 0.30f * HashUnitFloat(siblingSeed, 8u)) : 1.0f;
    const float launchDelayOffset = chaotic ? (0.04f + 0.28f * HashUnitFloat(siblingSeed, 9u)) : 0.0f;

    if (clampedSpreadYaw >= kSurroundSpreadThresholdDeg) {
      const float angleStep = Flight::kTwoPi / static_cast<float>(count);
      float azimuth = baseAngles.yaw + angleStep * static_cast<float>(idx);
      if (chaotic) {
        azimuth += HashSignedFloat(siblingSeed, 1u) * angleStep * 0.42f;
      }
      azimuth = Flight::WrapAngle(azimuth);

      const float radialDist = chaotic
        ? radius * (0.55f + 0.70f * HashUnitFloat(siblingSeed, 3u))
        : radius;
      const float zOffset = chaotic
        ? (-15.0f + 100.0f * HashUnitFloat(siblingSeed, 4u))
        : (15.0f + 22.0f * static_cast<float>(idx % 3u));

      const float tangentSign = (chaotic ? (HashSignedFloat(siblingSeed, 5u) >= 0.0f) : (idx % 2u == 0u)) ? 1.0f : -1.0f;
      const float headingJitter = chaotic ? (HashSignedFloat(siblingSeed, 2u) * 0.35f) : 0.0f;
      const float yaw = Flight::WrapAngle(azimuth + tangentSign * 0.85f + headingJitter);

      const float pitchLift = chaotic
        ? (-pitchSpreadRad * 0.25f + HashSignedFloat(siblingSeed, 10u) * pitchSpreadRad * 0.75f)
        : (-pitchSpreadRad * 0.20f);
      const float pitch = std::clamp(pitchLift, -Flight::kHalfPi + 0.08f, Flight::kHalfPi - 0.08f);

      const float speedMult = chaotic
        ? std::clamp(1.0f + HashSignedFloat(siblingSeed, 6u) * jitterAmp, 0.6f, 1.4f)
        : std::clamp(1.0f + ((idx % 2u == 0u) ? 1.0f : -1.0f) * jitterAmp * 0.6f, 0.6f, 1.4f);

      return SiblingLaunchPlan{
        .origin = {
          baseOrigin.x + std::sin(azimuth) * radialDist,
          baseOrigin.y + std::cos(azimuth) * radialDist,
          baseOrigin.z + zOffset
        },
        .angles = { pitch, yaw },
        .speedMultiplier = speedMult,
        .animationPhaseOffset = phaseOffset,
        .animationSpeedScale = animSpeedScale,
        .launchDelayOffset = launchDelayOffset,
        .flightSeed = siblingSeed
      };
    }

    // Map sibling indices 1..N-1 symmetrically around 0 (primary stays centered at 0).
    // Example for count = 5: primary=0, siblings -> -1.0, -0.5, +0.5, +1.0.
    float signedSlot = 0.0f;
    if (count > 1u && idx > 0u) {
      const std::uint32_t pairRank = (idx + 1u) / 2u;  // 1, 1, 2, 2, ...
      const float sign = (idx % 2u == 1u) ? -1.0f : 1.0f;
      const float maxPairs = static_cast<float>(count / 2u);
      signedSlot = sign * (static_cast<float>(pairRank) / std::max(maxPairs, 1.0f));
    }

    const float halfYawRad = 0.5f * std::clamp(clampedSpreadYaw, 0.0f, 180.0f) * Flight::kDegToRad;
    float yawOffset = signedSlot * halfYawRad;
    if (chaotic) {
      yawOffset += HashSignedFloat(siblingSeed, 1u) * halfYawRad * 0.38f;
    }

    // Gentle upward arc on outer siblings (Skyrim pitch: negative pitches UP), with vertical scatter when seeded.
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
    float lateral = signedSlot * radius;
    float vertical = (0.35f + 0.45f * (1.0f - std::abs(signedSlot))) * radius * 0.65f;
    float forward = 0.0f;
    if (chaotic) {
      lateral += HashSignedFloat(siblingSeed, 3u) * radius * 0.45f;
      vertical += HashSignedFloat(siblingSeed, 4u) * radius * 0.55f;
      forward = HashSignedFloat(siblingSeed, 5u) * radius * 0.50f;
    }

    float speedMult = 1.0f;
    if (chaotic) {
      speedMult = std::clamp(1.0f + HashSignedFloat(siblingSeed, 6u) * jitterAmp, 0.6f, 1.4f);
    } else {
      const float jitterSign = (idx % 2u == 0u) ? 1.0f : -1.0f;
      const float jitterScale = 0.45f + 0.55f * std::abs(signedSlot);
      speedMult = std::clamp(1.0f + jitterSign * jitterAmp * jitterScale, 0.6f, 1.4f);
    }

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

  // Per-butterfly ambient patrol orbit around the caster: independent CW/CCW direction,
  // varied orbit radius with gentle breathing, and varied height drift.
  [[nodiscard]] inline AmbientOrbitEnvelope ComputeSwarmAmbientOrbit(
    std::uint32_t seed,
    float         elapsedSec,
    float         baseOrbitRadius,
    float         baseOutdoorHeight,
    float         baseIndoorHeight) noexcept
  {
    const std::uint32_t s = seed != 0u ? seed : 0x51A7BEEFu;
    const float t = std::isfinite(elapsedSec) ? std::max(0.0f, elapsedSec) : 0.0f;

    const std::int8_t dir = (HashMix(s ^ 0xA53C9E21u) & 1u) == 0u ? 1 : -1;
    const float radiusScale = 0.62f + 0.76f * HashUnitFloat(s, 31u);
    const float breathHz = 0.14f + 0.18f * HashUnitFloat(s, 32u);
    const float breathPhase = HashUnitFloat(s, 33u) * Flight::kTwoPi;
    const float breathScale = 1.0f + 0.18f * std::sin(t * Flight::kTwoPi * breathHz + breathPhase);

    const float heightBias = HashSignedFloat(s, 34u) * 42.0f;
    const float heightHz = 0.18f + 0.22f * HashUnitFloat(s, 35u);
    const float heightPhase = HashUnitFloat(s, 36u) * Flight::kTwoPi;
    const float heightDrift = 24.0f * std::sin(t * Flight::kTwoPi * heightHz + heightPhase);

    return AmbientOrbitEnvelope{
      .orbitRadius = std::clamp(baseOrbitRadius * radiusScale * breathScale, 60.0f, 5000.0f),
      .outdoorHeight = std::clamp(baseOutdoorHeight + heightBias + heightDrift, 45.0f, 3000.0f),
      .indoorHeight = std::clamp(baseIndoorHeight + heightBias * 0.65f + heightDrift * 0.65f, 40.0f, 1500.0f),
      .orbitDirection = dir
    };
  }

  // Initial staggered engagement cooldown so swarm butterflies peel off periodically in waves
  // of detonateCount rather than diving onto enemies all at once.
  [[nodiscard]] inline float ComputeSwarmEngageCooldown(
    std::uint32_t siblingIndex,
    std::uint32_t totalCount,
    std::uint32_t detonateCount,
    std::uint32_t seed) noexcept
  {
    const std::uint32_t groupSize = std::max(1u, detonateCount);
    const std::uint32_t idx = std::min(siblingIndex, std::max(1u, totalCount) - 1u);
    const std::uint32_t wave = idx / groupSize;
    const std::uint32_t slotInWave = idx % groupSize;
    const std::uint32_t s = seed != 0u ? seed : HashMix(idx + 0x1B873593u);
    const float jitter = 0.28f * HashUnitFloat(s, 40u);
    return 0.55f + static_cast<float>(wave) * 1.80f + static_cast<float>(slotInWave) * 0.35f + jitter;
  }

  // Cooldown before an unperched butterfly seeks another enemy after its previous target died/invalidated.
  [[nodiscard]] inline float ComputeSwarmReengageCooldown(std::uint32_t seed, std::uint32_t attempt) noexcept
  {
    const std::uint32_t s = seed != 0u ? seed : 0x51A7BEEFu;
    return 1.10f + 1.50f * HashUnitFloat(s, 41u + attempt);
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

  struct PerchMemberAttribution
  {
    std::uint32_t casterFormId{ 0u };
    std::uint32_t handleKey{ 0u };
    float         castPower{ 0.0f };
    float         perchElapsed{ 0.0f };
  };

  struct PerchDetonationAttribution
  {
    std::uint32_t casterFormId{ 0u };
    float         castPower{ 0.0f };
  };

  // Deterministically selects the detonation caster and effective castPower from the perched group.
  // Chooses the caster with the highest perched count, breaking ties by oldest perchElapsed,
  // then lowest casterFormId, then lowest handleKey; castPower is taken exclusively from that caster's
  // perched members without forcing an artificial 1.0 floor.
  [[nodiscard]] inline PerchDetonationAttribution SelectPerchDetonationAttribution(
    std::span<const PerchMemberAttribution> members) noexcept
  {
    std::uint32_t bestCaster = 0u;
    std::uint32_t bestCount = 0u;
    float bestElapsed = -1.0f;
    std::uint32_t bestMinHandle = 0xFFFFFFFFu;
    float bestPower = 0.0f;

    for (std::size_t i = 0; i < members.size(); ++i) {
      const std::uint32_t cid = members[i].casterFormId;
      if (cid == 0u) {
        continue;
      }
      bool seenEarlier = false;
      for (std::size_t prev = 0; prev < i; ++prev) {
        if (members[prev].casterFormId == cid) {
          seenEarlier = true;
          break;
        }
      }
      if (seenEarlier) {
        continue;
      }

      std::uint32_t count = 0u;
      float maxElapsed = 0.0f;
      std::uint32_t minHandle = 0xFFFFFFFFu;
      float maxPower = 0.0f;
      for (const auto& m : members) {
        if (m.casterFormId != cid) {
          continue;
        }
        ++count;
        const float el = (std::isfinite(m.perchElapsed) && m.perchElapsed > 0.0f) ? m.perchElapsed : 0.0f;
        if (el > maxElapsed) {
          maxElapsed = el;
        }
        if (m.handleKey < minHandle) {
          minHandle = m.handleKey;
        }
        if (std::isfinite(m.castPower) && m.castPower > maxPower) {
          maxPower = m.castPower;
        }
      }

      const bool better =
        bestCaster == 0u ||
        count > bestCount ||
        (count == bestCount && maxElapsed > bestElapsed + 1.0e-4f) ||
        (count == bestCount && std::abs(maxElapsed - bestElapsed) <= 1.0e-4f && cid < bestCaster) ||
        (count == bestCount && std::abs(maxElapsed - bestElapsed) <= 1.0e-4f && cid == bestCaster && minHandle < bestMinHandle);
      if (better) {
        bestCaster = cid;
        bestCount = count;
        bestElapsed = maxElapsed;
        bestMinHandle = minHandle;
        bestPower = maxPower;
      }
    }

    if (bestCaster == 0u) {
      float fallbackPower = 0.0f;
      for (const auto& m : members) {
        if (std::isfinite(m.castPower) && m.castPower > fallbackPower) {
          fallbackPower = m.castPower;
        }
      }
      return PerchDetonationAttribution{ .casterFormId = 0u, .castPower = fallbackPower };
    }

    return PerchDetonationAttribution{ .casterFormId = bestCaster, .castPower = bestPower };
  }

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

    if (!state.armed) {
      if (perchedCount < threshold) {
        return {};
      }
      state.armed = true;
      state.countdown = 0.0f;
    } else {
      state.countdown += dt;
    }

    if (state.countdown >= delay) {
      state.Reset();
      return PerchGroupStep{ .armed = false, .detonateNow = true, .countdown = delay };
    }

    return PerchGroupStep{ .armed = true, .detonateNow = false, .countdown = state.countdown };
  }
}
