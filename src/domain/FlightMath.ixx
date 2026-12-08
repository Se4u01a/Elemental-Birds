module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>

export module Firebird.FlightMath;

export namespace Firebird::Flight
{
  inline constexpr float kPi = std::numbers::pi_v<float>;
  inline constexpr float kTwoPi = 2.0f * kPi;
  inline constexpr float kHalfPi = 0.5f * kPi;
  inline constexpr float kDegToRad = kPi / 180.0f;
  inline constexpr float kRadToDeg = 180.0f / kPi;
  inline constexpr float kPitchClampRad = 88.0f * kDegToRad;
  inline constexpr float kEpsilon = 1.0e-5f;

  struct Vec3
  {
    float x{};
    float y{};
    float z{};

    constexpr Vec3 operator+(const Vec3& rhs) const noexcept
    {
      return { x + rhs.x, y + rhs.y, z + rhs.z };
    }

    constexpr Vec3 operator-(const Vec3& rhs) const noexcept
    {
      return { x - rhs.x, y - rhs.y, z - rhs.z };
    }

    constexpr Vec3 operator*(float scalar) const noexcept
    {
      return { x * scalar, y * scalar, z * scalar };
    }

    constexpr Vec3 operator/(float scalar) const noexcept
    {
      return { x / scalar, y / scalar, z / scalar };
    }

    constexpr Vec3 operator-() const noexcept
    {
      return { -x, -y, -z };
    }

    constexpr float Dot(const Vec3& rhs) const noexcept
    {
      return x * rhs.x + y * rhs.y + z * rhs.z;
    }

    constexpr Vec3 Cross(const Vec3& rhs) const noexcept
    {
      return {
        y * rhs.z - z * rhs.y,
        z * rhs.x - x * rhs.z,
        x * rhs.y - y * rhs.x
      };
    }

    constexpr float LengthSq() const noexcept
    {
      return Dot(*this);
    }

    float Length() const noexcept
    {
      return std::sqrt(LengthSq());
    }

    std::optional<Vec3> Normalized() const noexcept
    {
      const float len = Length();
      if (len <= kEpsilon || !std::isfinite(len)) {
        return std::nullopt;
      }
      return *this / len;
    }
  };

  inline float Distance(const Vec3& a, const Vec3& b) noexcept
  {
    return (b - a).Length();
  }

  // Matches Skyrim reference pitch/yaw angles:
  // pitch = angle.x (positive = nose down, negative = nose up),
  // yaw   = angle.z (0 = +Y north, +pi/2 = +X east).
  struct EulerAngles
  {
    float pitch{};
    float yaw{};
  };

  inline float WrapAngle(float angle) noexcept
  {
    float wrapped = std::fmod(angle + kPi, kTwoPi);
    if (wrapped < 0.0f) {
      wrapped += kTwoPi;
    }
    return wrapped - kPi;
  }

  inline Vec3 DirectionFromAngles(float yaw, float pitch) noexcept
  {
    const float cp = std::cos(pitch);
    return {
      std::sin(yaw) * cp,
      std::cos(yaw) * cp,
      -std::sin(pitch)
    };
  }

  inline EulerAngles AnglesFromDirection(const Vec3& unitDir, float fallbackYaw = 0.0f) noexcept
  {
    const float horizontal = std::sqrt(unitDir.x * unitDir.x + unitDir.y * unitDir.y);
    const float pitch = -std::asin(std::clamp(unitDir.z, -1.0f, 1.0f));
    const float yaw = horizontal > 1.0e-4f ? std::atan2(unitDir.x, unitDir.y) : WrapAngle(fallbackYaw);
    return { pitch, yaw };
  }

  inline EulerAngles StraightDownAngles(float yaw = 0.0f) noexcept
  {
    return { kHalfPi, WrapAngle(yaw) };
  }

  // Keep the drop under the sampled flight path and shorten its fall when ground is found.
  inline Vec3 ComputeFireTrailOrigin(
    const Vec3& samplePosition,
    float       groundDistance,
    float       launchClearance) noexcept
  {
    if (std::isfinite(groundDistance) && groundDistance > launchClearance) {
      return { samplePosition.x, samplePosition.y, samplePosition.z - (groundDistance - launchClearance) };
    }
    return samplePosition;
  }

  inline constexpr float kDefaultPatrolOrbitRadius = 1000.0f;
  inline constexpr float kDefaultGuardianOrbitRadius = 450.0f;
  inline constexpr float kDefaultPatrolOutdoorHeight = 560.0f;
  inline constexpr float kDefaultPatrolIndoorHeight = 160.0f;
  inline constexpr float kDefaultPatrolReturnDistance = 1800.0f;
  inline constexpr float kDefaultCollisionEnableDistance = 140.0f;

  inline Vec3 ComputePlayerPatrolPoint(
    const Vec3&  projectilePosition,
    const Vec3&  playerPosition,
    bool         outdoors,
    float        orbitRadius = kDefaultPatrolOrbitRadius,
    float        outdoorHeight = kDefaultPatrolOutdoorHeight,
    float        indoorHeight = kDefaultPatrolIndoorHeight,
    std::int8_t  orbitDirection = 1) noexcept
  {
    const float safeRadius = std::isfinite(orbitRadius) && orbitRadius > 0.0f ? orbitRadius : kDefaultPatrolOrbitRadius;
    const float safeOutdoor = std::isfinite(outdoorHeight) && outdoorHeight >= 0.0f ? outdoorHeight : kDefaultPatrolOutdoorHeight;
    const float safeIndoor = std::isfinite(indoorHeight) && indoorHeight >= 0.0f ? indoorHeight : kDefaultPatrolIndoorHeight;
    const Vec3 fromPlayer{ projectilePosition.x - playerPosition.x, projectilePosition.y - playerPosition.y, 0.0f };
    const auto radial = fromPlayer.Normalized().value_or(Vec3{ 0.0f, 1.0f, 0.0f });
    // Lead the current bearing by +/-45 degrees so the projectile keeps circling cleanly.
    const float diagonal = safeRadius * std::numbers::sqrt2_v<float> / 2.0f;
    const float height = outdoors ? safeOutdoor : safeIndoor;
    if (orbitDirection < 0) {
      return playerPosition + Vec3{ (radial.x + radial.y) * diagonal, (-radial.x + radial.y) * diagonal, height };
    }
    return playerPosition + Vec3{ (radial.x - radial.y) * diagonal, (radial.x + radial.y) * diagonal, height };
  }

  [[nodiscard]] inline Vec3 ComputePatrolReturnAnchor(
    const Vec3& playerPosition,
    bool        outdoors,
    float       outdoorHeight = kDefaultPatrolOutdoorHeight,
    float       indoorHeight = kDefaultPatrolIndoorHeight) noexcept
  {
    const float safeOutdoor =
      std::isfinite(outdoorHeight) && outdoorHeight >= 0.0f ? outdoorHeight : kDefaultPatrolOutdoorHeight;
    const float safeIndoor =
      std::isfinite(indoorHeight) && indoorHeight >= 0.0f ? indoorHeight : kDefaultPatrolIndoorHeight;
    return { playerPosition.x, playerPosition.y, playerPosition.z + (outdoors ? safeOutdoor : safeIndoor) };
  }

  // Hysteresis leash for patrolling birds: once distance to the return anchor reaches
  // `patrolReturnDistance`, latches direct straight-line return (bypassing avoidance) until
  // the bird comes cleanly back inside its orbit envelope.
  [[nodiscard]] inline bool EvaluatePatrolReturnToPlayer(
    const Vec3& projectilePosition,
    const Vec3& returnAnchor,
    float       orbitRadius,
    float       patrolReturnDistance,
    bool        currentlyReturning) noexcept
  {
    if (!(patrolReturnDistance > 0.0f) || !std::isfinite(patrolReturnDistance)) {
      return false;
    }
    const float dist = Distance(projectilePosition, returnAnchor);
    if (!std::isfinite(dist)) {
      return false;
    }
    if (!currentlyReturning) {
      return dist >= patrolReturnDistance;
    }
    const float safeOrbit =
      (std::isfinite(orbitRadius) && orbitRadius > 0.0f) ? orbitRadius : kDefaultPatrolOrbitRadius;
    const float releaseDist = std::min(patrolReturnDistance * 0.65f, std::max(safeOrbit * 0.85f, 160.0f));
    return dist > releaseDist;
  }

  [[nodiscard]] inline constexpr bool ShouldSuppressCollision(
    bool                 ignoreCollisionUntilImpact,
    bool                 hasLockedTarget,
    std::optional<float> targetDistance,
    float                collisionEnableDistance) noexcept
  {
    if (!ignoreCollisionUntilImpact) {
      return false;
    }
    if (!hasLockedTarget || !targetDistance) {
      return true;
    }
    return !(*targetDistance <= collisionEnableDistance);
  }

  // Rotates unit vector `current` toward unit vector `desired` by at most `maxTurnRad`.
  inline Vec3 RotateDirectionTowards(const Vec3& current, const Vec3& desired, float maxTurnRad) noexcept
  {
    if (maxTurnRad <= 0.0f) {
      return current;
    }

    const float dot = std::clamp(current.Dot(desired), -1.0f, 1.0f);
    const float angle = std::acos(dot);
    if (angle <= maxTurnRad || angle <= kEpsilon) {
      return desired;
    }

    Vec3 axis = current.Cross(desired);
    auto unitAxis = axis.Normalized();
    if (!unitAxis) {
      // Nearly opposite directions: choose a stable perpendicular axis (prefer horizontal turn).
      const Vec3 fallback = std::abs(current.z) < 0.9f ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
      unitAxis = current.Cross(fallback).Normalized();
      if (!unitAxis) {
        return current;
      }
    }

    // Rodrigues' rotation formula for rotating `current` around `*unitAxis` by `maxTurnRad`.
    const float cosA = std::cos(maxTurnRad);
    const float sinA = std::sin(maxTurnRad);
    const Vec3& k = *unitAxis;
    const Vec3 rotated =
      current * cosA +
      k.Cross(current) * sinA +
      k * (k.Dot(current) * (1.0f - cosA));

    return rotated.Normalized().value_or(desired);
  }

  enum class FlightPhase : std::uint8_t
  {
    Launch = 0,
    Homing,
    Finished
  };

  enum class FinishReason : std::uint8_t
  {
    None = 0,
    Expired,
    NoTargetTimeout,
    Stopped,
    InvalidState
  };

  enum class PlayerFlightMode : std::uint8_t
  {
    Timed = 0,
    Combat,
    Patrol
  };

  struct PlayerFlightBehavior
  {
    bool keepFlying{};
    bool huntHostiles{};
  };

  [[nodiscard]] inline constexpr PlayerFlightBehavior EvaluatePlayerFlight(
    PlayerFlightMode mode, bool inCombat) noexcept
  {
    const bool hunt = inCombat && mode != PlayerFlightMode::Timed;
    return { mode == PlayerFlightMode::Patrol || hunt, hunt };
  }

  class BirdSlots
  {
  public:
    void Observe(std::uint32_t key, float age, bool waiting) noexcept
    {
      ++count_;
      const Patrol candidate{ key, age, waiting };
      if (!nextToRetire_ || RetiresBefore(candidate, *nextToRetire_)) {
        nextToRetire_ = candidate;
      }
    }

    [[nodiscard]] bool HasRoom(
      std::size_t maxBirds, std::size_t total, std::size_t maxTotal, std::size_t pending = 0) const noexcept
    {
      return count_ + pending < maxBirds && total + pending < maxTotal;
    }

    [[nodiscard]] std::size_t Count() const noexcept { return count_; }

    [[nodiscard]] std::optional<std::uint32_t> KeyToRetire() const noexcept
    {
      if (nextToRetire_) {
        return nextToRetire_->key;
      }
      return std::nullopt;
    }

  private:
    struct Patrol
    {
      std::uint32_t key{};
      float         age{};
      bool          waiting{};
    };

    static bool RetiresBefore(const Patrol& candidate, const Patrol& current) noexcept
    {
      if (candidate.waiting != current.waiting) {
        return candidate.waiting;
      }
      if (candidate.age != current.age) {
        return candidate.age > current.age;
      }
      return candidate.key < current.key;
    }

    std::size_t           count_{};
    std::optional<Patrol> nextToRetire_{};
  };

  struct FlightParams
  {
    float gravityScale{ 0.0f };
    float launchDelay{ 0.22f };
    float launchPitchOffsetDeg{ 0.0f };
    float maxFlightTime{ 8.0f };
    float noTargetTimeout{ 3.0f };
    float searchRadius{ 3000.0f };
    float turnRateDegPerSec{ 125.0f };
    float accelerateToSpeed{ 1400.0f };
    float accelerationPerSec{ 1800.0f };
    float minSpeedThreshold{ 50.0f };
    float meleeEngageDistance{ 260.0f };
    float meleeTurnMultiplier{ 1.60f };
    float meleeMinSpeed{ 620.0f };
    float patrolOrbitRadius{ kDefaultPatrolOrbitRadius };
    float guardianOrbitRadius{ kDefaultGuardianOrbitRadius };
    float patrolOutdoorHeight{ kDefaultPatrolOutdoorHeight };
    float patrolIndoorHeight{ kDefaultPatrolIndoorHeight };
    float patrolReturnDistance{ kDefaultPatrolReturnDistance };
    bool  ignoreCollisionUntilImpact{ false };
    float collisionEnableDistance{ kDefaultCollisionEnableDistance };
    PlayerFlightMode playerFlightMode{ PlayerFlightMode::Timed };
  };

  struct FlightStepResult
  {
    FlightPhase  phase{ FlightPhase::Launch };
    FinishReason finishReason{ FinishReason::None };
    Vec3         velocity{};
    Vec3         direction{};
    EulerAngles  angles{};
    bool         wantsTarget{ false };

    [[nodiscard]] bool Finished() const noexcept
    {
      return phase == FlightPhase::Finished;
    }
  };

  class FlightController
  {
  public:
    FlightStepResult Initialize(const Vec3& initialVelocity, const FlightParams& params) noexcept
    {
      elapsed_ = 0.0f;
      homingElapsed_ = 0.0f;
      timeWithoutTarget_ = 0.0f;
      launchedWithDelay_ = params.launchDelay > 0.0f;
      phase_ = launchedWithDelay_ ? FlightPhase::Launch : FlightPhase::Homing;

      const float speed = initialVelocity.Length();
      const auto unitDir = initialVelocity.Normalized();
      if (!unitDir || speed < params.minSpeedThreshold) {
        phase_ = FlightPhase::Finished;
        return FlightStepResult{
          .phase = FlightPhase::Finished,
          .finishReason = FinishReason::Stopped,
          .velocity = initialVelocity,
          .direction = { 0.0f, 1.0f, 0.0f },
          .angles = {},
          .wantsTarget = false
        };
      }

      EulerAngles angles = AnglesFromDirection(*unitDir, 0.0f);
      lastYaw_ = angles.yaw;

      if (std::abs(params.launchPitchOffsetDeg) > kEpsilon) {
        angles.pitch = std::clamp(
          angles.pitch + params.launchPitchOffsetDeg * kDegToRad,
          -kPitchClampRad,
          kPitchClampRad);
      }

      const Vec3 launchDir = DirectionFromAngles(angles.yaw, angles.pitch).Normalized().value_or(*unitDir);
      return FlightStepResult{
        .phase = phase_,
        .finishReason = FinishReason::None,
        .velocity = launchDir * speed,
        .direction = launchDir,
        .angles = angles,
        .wantsTarget = phase_ == FlightPhase::Homing
      };
    }

    // Allows close-range melee targets to immediately break out of the Launch phase.
    void EngageHomingEarly() noexcept
    {
      if (phase_ == FlightPhase::Launch) {
        phase_ = FlightPhase::Homing;
        launchedWithDelay_ = false;
      }
    }

    FlightStepResult Step(
      float                      deltaSeconds,
      const Vec3&                currentPosition,
      const Vec3&                currentVelocity,
      const std::optional<Vec3>& targetPosition,
      const FlightParams&        params,
      std::optional<float>       trueTargetDistance = std::nullopt,
      std::optional<bool>        hasLockedTargetOverride = std::nullopt,
      bool                       allowSteerInLaunch = false,
      bool                       urgentAvoidance = false,
      bool                       suspendTimeouts = false) noexcept
    {
      if (phase_ == FlightPhase::Finished) {
        return FlightStepResult{
          .phase = FlightPhase::Finished,
          .finishReason = FinishReason::Expired,
          .velocity = currentVelocity,
          .direction = currentVelocity.Normalized().value_or(Vec3{ 0.0f, 1.0f, 0.0f }),
          .angles = AnglesFromDirection(currentVelocity.Normalized().value_or(Vec3{ 0.0f, 1.0f, 0.0f }), lastYaw_),
          .wantsTarget = false
        };
      }

      if (!std::isfinite(deltaSeconds) || deltaSeconds < 0.0f) {
        phase_ = FlightPhase::Finished;
        return FlightStepResult{
          .phase = FlightPhase::Finished,
          .finishReason = FinishReason::InvalidState,
          .velocity = currentVelocity,
          .direction = currentVelocity.Normalized().value_or(Vec3{ 0.0f, 1.0f, 0.0f }),
          .angles = {},
          .wantsTarget = false
        };
      }

      const float speed = currentVelocity.Length();
      const auto currentDir = currentVelocity.Normalized();
      if (!currentDir || speed < params.minSpeedThreshold) {
        phase_ = FlightPhase::Finished;
        return FlightStepResult{
          .phase = FlightPhase::Finished,
          .finishReason = FinishReason::Stopped,
          .velocity = currentVelocity,
          .direction = { 0.0f, 1.0f, 0.0f },
          .angles = { 0.0f, lastYaw_ },
          .wantsTarget = false
        };
      }

      elapsed_ += deltaSeconds;
      if (!suspendTimeouts && params.maxFlightTime > 0.0f && elapsed_ >= params.maxFlightTime) {
        phase_ = FlightPhase::Finished;
        const auto angles = AnglesFromDirection(*currentDir, lastYaw_);
        return FlightStepResult{
          .phase = FlightPhase::Finished,
          .finishReason = FinishReason::Expired,
          .velocity = currentVelocity,
          .direction = *currentDir,
          .angles = angles,
          .wantsTarget = false
        };
      }

      if (phase_ == FlightPhase::Launch && elapsed_ >= params.launchDelay) {
        phase_ = FlightPhase::Homing;
      }

      const bool hasLockedTarget = hasLockedTargetOverride.value_or(targetPosition.has_value());
      if (hasLockedTarget) {
        timeWithoutTarget_ = 0.0f;
      } else {
        timeWithoutTarget_ += deltaSeconds;
        if (!suspendTimeouts && params.noTargetTimeout > 0.0f && timeWithoutTarget_ >= params.noTargetTimeout) {
          phase_ = FlightPhase::Finished;
          const auto angles = AnglesFromDirection(*currentDir, lastYaw_);
          return FlightStepResult{
            .phase = FlightPhase::Finished,
            .finishReason = FinishReason::NoTargetTimeout,
            .velocity = currentVelocity,
            .direction = *currentDir,
            .angles = angles,
            .wantsTarget = false
          };
        }
      }

      Vec3 newDir = *currentDir;
      float newSpeed = speed;
      float desiredSpeed = params.accelerateToSpeed;
      bool brakingForTightTurn = false;

      if (phase_ == FlightPhase::Homing) {
        homingElapsed_ += deltaSeconds;
        if (targetPosition) {
          const Vec3 toAimRaw = *targetPosition - currentPosition;
          const float aimDist = toAimRaw.Length();
          const float effectiveDist = trueTargetDistance.value_or(aimDist);

          if (const auto toTarget = toAimRaw.Normalized()) {
            float effectiveTurnRate = std::max(0.0f, params.turnRateDegPerSec);
            const float alignment = std::clamp(currentDir->Dot(*toTarget), -1.0f, 1.0f);
            const float angleRad = std::acos(alignment);

            const float meleeDist = std::max(0.0f, params.meleeEngageDistance);
            const float proxOuterDist = meleeDist * 3.0f;
            const bool hasProxScaling = hasLockedTarget && meleeDist > kEpsilon;
            const bool inMelee = hasProxScaling && effectiveDist < meleeDist;

            // Continuous progressive proximity turn authority:
            // - Far away (>= 3 * meleeEngageDistance): gentle base turn rate + smooth entry ramp.
            // - Closing in (meleeEngageDistance .. 3 * meleeEngageDistance): smoothly ramps up to meleeTurnMultiplier
            //   and gently blends in geometric intercept authority so birds curve cleanly without overshooting.
            // - Terminal range (< meleeEngageDistance): ramps strongly up and ensures turning radius
            //   R = v / omega stays strictly smaller than geometric intercept radius d / (2 * sin(theta)).
            if (inMelee) {
              const float closeFactor = std::clamp(1.0f - (effectiveDist / meleeDist), 0.0f, 1.0f);
              const float mult = std::max(1.0f, params.meleeTurnMultiplier);
              const float terminalPeak = std::max(mult, mult * 3.8f);
              const float closeCurve = closeFactor * (0.45f + 0.55f * closeFactor);
              effectiveTurnRate *= (mult + (terminalPeak - mult) * closeCurve);

              // Geometric anti-miss floor: circular arc hitting target at distance d and angle theta
              // requires omega >= 2 * v * sin(theta) / d.
              const float sinAngle = std::sin(std::min(angleRad, kHalfPi));
              const float geomTurnDeg = (2.2f * speed * sinAngle / std::max(effectiveDist, 45.0f)) * kRadToDeg;
              const float maxTerminalDeg = std::max(params.turnRateDegPerSec * 6.5f, 780.0f);
              const float geomBlend = 0.55f + 0.45f * closeFactor;
              effectiveTurnRate = std::max(effectiveTurnRate, std::min(geomTurnDeg * geomBlend, maxTerminalDeg));

              if (desiredSpeed > 0.0f && params.meleeMinSpeed > params.minSpeedThreshold && alignment < 0.90f) {
                const float offAxis = std::clamp((0.90f - alignment) / 1.90f, 0.0f, 1.0f);
                const float terminalFloor =
                  closeFactor > 0.30f ? std::min(params.meleeMinSpeed, 460.0f) : params.meleeMinSpeed;
                const float minMeleeSpd = std::min(desiredSpeed, std::max(params.minSpeedThreshold, terminalFloor));
                desiredSpeed = desiredSpeed - (desiredSpeed - minMeleeSpd) * offAxis * (0.50f + 0.50f * closeFactor);
                brakingForTightTurn = true;
              }
            } else {
              float midProximity = 0.0f;
              if (hasProxScaling && effectiveDist < proxOuterDist) {
                midProximity = std::clamp((proxOuterDist - effectiveDist) / (proxOuterDist - meleeDist), 0.0f, 1.0f);
                const float mult = std::max(1.0f, params.meleeTurnMultiplier);
                const float proxCurve = midProximity * std::sqrt(midProximity);  // midProximity^1.5
                effectiveTurnRate *= (1.0f + (mult - 1.0f) * proxCurve);

                const float sinAngle = std::sin(std::min(angleRad, kHalfPi));
                const float geomTurnDeg = (2.1f * speed * sinAngle / std::max(effectiveDist, 60.0f)) * kRadToDeg;
                const float maxMidDeg = std::max(params.turnRateDegPerSec * 4.0f, 480.0f);
                const float geomBlend = midProximity * midProximity * 0.55f;
                effectiveTurnRate = std::max(effectiveTurnRate, std::min(geomTurnDeg * geomBlend, maxMidDeg));
              }

              if (!urgentAvoidance) {
                const float farBlend = 1.0f - midProximity;
                // Smooth homing ramp after a delayed Launch so birds arc gently out of a fireball-like cast.
                constexpr float kHomingRampSeconds = 0.35f;
                if (launchedWithDelay_ && homingElapsed_ < kHomingRampSeconds && farBlend > kEpsilon) {
                  const float t = std::clamp(homingElapsed_ / kHomingRampSeconds, 0.0f, 1.0f);
                  const float smooth = t * t * (3.0f - 2.0f * t);
                  const float rampFactor = 0.28f + 0.72f * smooth;
                  effectiveTurnRate *= (1.0f - (1.0f - rampFactor) * farBlend);
                }

                // Soft small-angle ease-out (< 20 deg) far away, fading out as proximity closes so
                // final lock-on onto moving targets stays crisp and never lags behind.
                constexpr float kSoftEaseAngleRad = 20.0f * kDegToRad;
                if (angleRad < kSoftEaseAngleRad && farBlend > kEpsilon) {
                  const float ease = std::clamp(angleRad / kSoftEaseAngleRad, 0.38f, 1.0f);
                  effectiveTurnRate *= (1.0f - (1.0f - ease) * farBlend);
                }
              }
            }

            const float maxTurnRad = effectiveTurnRate * kDegToRad * deltaSeconds;
            newDir = RotateDirectionTowards(*currentDir, *toTarget, maxTurnRad);
          }
        }

        if (desiredSpeed > 0.0f && deltaSeconds > 0.0f) {
          const float baseAccel = params.accelerationPerSec > 0.0f ? params.accelerationPerSec : 1800.0f;
          const float diff = desiredSpeed - newSpeed;
          const float accelRate = (diff < 0.0f && brakingForTightTurn) ? (baseAccel * 2.2f) : baseAccel;
          const float maxStep = accelRate * deltaSeconds;
          if (std::abs(diff) <= maxStep) {
            newSpeed = desiredSpeed;
          } else {
            newSpeed += diff > 0.0f ? maxStep : -maxStep;
          }
        }
      } else if (phase_ == FlightPhase::Launch && allowSteerInLaunch && targetPosition) {
        // Ground-skim pull-up safety during Launch: prevents diving straight into terrain when cast downward,
        // without engaging enemy homing early.
        const Vec3 toAimRaw = *targetPosition - currentPosition;
        if (const auto toSafe = toAimRaw.Normalized()) {
          const float baseRate = std::max(0.0f, params.turnRateDegPerSec);
          const float pullUpRate = urgentAvoidance ? std::max(baseRate, 320.0f) : baseRate;
          const float maxTurnRad = pullUpRate * kDegToRad * deltaSeconds;
          newDir = RotateDirectionTowards(*currentDir, *toSafe, maxTurnRad);
        }
      }

      const EulerAngles angles = AnglesFromDirection(newDir, lastYaw_);
      lastYaw_ = angles.yaw;

      return FlightStepResult{
        .phase = phase_,
        .finishReason = FinishReason::None,
        .velocity = newDir * newSpeed,
        .direction = newDir,
        .angles = angles,
        .wantsTarget = phase_ == FlightPhase::Homing
      };
    }

    [[nodiscard]] FlightPhase Phase() const noexcept
    {
      return phase_;
    }

    [[nodiscard]] float Elapsed() const noexcept
    {
      return elapsed_;
    }

    [[nodiscard]] float TimeWithoutTarget() const noexcept
    {
      return timeWithoutTarget_;
    }

    void AdvanceClockOnly(float deltaSeconds) noexcept
    {
      if (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) {
        elapsed_ += deltaSeconds;
      }
    }

    void MarkFinished() noexcept
    {
      phase_ = FlightPhase::Finished;
    }

  private:
    FlightPhase phase_{ FlightPhase::Launch };
    float       elapsed_{};
    float       homingElapsed_{};
    float       timeWithoutTarget_{};
    float       lastYaw_{};
    bool        launchedWithDelay_{ false };
  };

  class ExtendedFlightRange
  {
  public:
    void Maintain(float& range, float distanceMoved) noexcept
    {
      constexpr float kRefreshMargin = 4096.0f;
      constexpr float kRangeReserve = 12000.0f;
      if (!(range > 0.0f) || !std::isfinite(range) || !std::isfinite(distanceMoved) ||
          range - distanceMoved >= kRefreshMargin) {
        return;
      }

      if (!originalRange_ || range != extendedRange_) {
        originalRange_ = range;
      }
      extendedRange_ = distanceMoved + kRangeReserve;
      range = extendedRange_;
    }

    void Restore(float& range) noexcept
    {
      if (originalRange_ && range == extendedRange_) {
        range = *originalRange_;
      }
      originalRange_.reset();
    }

    [[nodiscard]] bool HasExtension() const noexcept { return originalRange_.has_value(); }

  private:
    std::optional<float> originalRange_{};
    float                extendedRange_{};
  };

  enum class RotationAxis : std::uint8_t
  {
    X = 0,
    Y = 1,
    Z = 2
  };

  // Uniform scalar samples of one loop. The closing key is implicit.
  inline float SampleBakedScalar(float elapsed, float frequency, std::span<const float> samples) noexcept
  {
    if (samples.empty()) return 0.0f;
    if (samples.size() == 1u) return samples[0];
    const double cycles = static_cast<double>(elapsed) * frequency;
    const double frame = (cycles - std::floor(cycles)) * static_cast<double>(samples.size());
    const auto index = static_cast<std::size_t>(frame) % samples.size();
    const auto next = (index + 1u) % samples.size();
    return std::lerp(samples[index], samples[next], static_cast<float>(frame - std::floor(frame)));
  }

  // Uniform 3D translation samples of one loop. The closing key is implicit.
  inline Vec3 SampleBakedTranslation(float elapsed, float frequency, std::span<const Vec3> samples) noexcept
  {
    if (samples.empty()) return {};
    if (samples.size() == 1u) return samples[0];
    const double cycles = static_cast<double>(elapsed) * frequency;
    const double frame = (cycles - std::floor(cycles)) * static_cast<double>(samples.size());
    const auto index = static_cast<std::size_t>(frame) % samples.size();
    const auto next = (index + 1u) % samples.size();
    const float t = static_cast<float>(frame - std::floor(frame));
    return {
      std::lerp(samples[index].x, samples[next].x, t),
      std::lerp(samples[index].y, samples[next].y, t),
      std::lerp(samples[index].z, samples[next].z, t)
    };
  }

  // Uniform samples of one loop. The closing key is implicit.
  inline float SampleBakedRotation(float elapsed, float frequency, std::span<const float> degrees) noexcept
  {
    return SampleBakedScalar(elapsed, frequency, degrees) * kDegToRad;
  }

  inline float SampleNodeScalar(float elapsedSeconds, float frequencyHz, float amplitude, float bias = 0.0f) noexcept
  {
    const float phase = std::fmod(elapsedSeconds * frequencyHz, 1.0f) * kTwoPi;
    return bias + amplitude * std::sin(phase);
  }

  inline float SampleNodeRotation(float elapsedSeconds, float frequencyHz, std::optional<float> amplitudeDeg) noexcept
  {
    const float phase = std::fmod(elapsedSeconds * frequencyHz, 1.0f) * kTwoPi;
    return amplitudeDeg ? *amplitudeDeg * kDegToRad * std::sin(phase) : phase;
  }

  struct WingFlapParams
  {
    bool         enabled{ false };
    RotationAxis axis{ RotationAxis::Y };
    float        frequencyHz{ 1.96f };
    float        climbFrequencyBoost{ 1.35f };
    float        innerAmplitudeDeg{ 48.0f };
    float        outerAmplitudeDeg{ 30.0f };
    float        outerBiasDeg{ 10.0f };
    float        outerPhaseLagDeg{ 42.0f };
    float        glideDivePitchDeg{ 38.0f };
    float        bankMaxDeg{ 35.0f };
  };

  struct PreparedWingFlapParams
  {
    explicit PreparedWingFlapParams(const WingFlapParams& params) noexcept :
      enabled(params.enabled),
      frequencyHz(std::max(0.0f, params.frequencyHz)),
      extraFrequencyFactor(std::max(1.0f, params.climbFrequencyBoost) - 1.0f),
      innerAmplitudeRad(std::max(0.0f, params.innerAmplitudeDeg) * kDegToRad),
      outerAmplitudeRad(std::max(0.0f, params.outerAmplitudeDeg) * kDegToRad),
      outerBiasRad(params.outerBiasDeg * kDegToRad),
      outerPhaseLagRad(params.outerPhaseLagDeg * kDegToRad),
      diveEnabled(params.glideDivePitchDeg > 1.0f),
      diveStartDeg(params.glideDivePitchDeg * 0.65f),
      diveSpanDeg(std::max(1.0f, params.glideDivePitchDeg - diveStartDeg)),
      bankMaxRad(std::max(0.0f, params.bankMaxDeg) * kDegToRad)
    {}

    bool  enabled;
    float frequencyHz;
    float extraFrequencyFactor;
    float innerAmplitudeRad;
    float outerAmplitudeRad;
    float outerBiasRad;
    float outerPhaseLagRad;
    bool  diveEnabled;
    float diveStartDeg;
    float diveSpanDeg;
    float bankMaxRad;
  };

  struct WingFlapFrame
  {
    explicit WingFlapFrame(float delta) noexcept :
      deltaSeconds(std::isfinite(delta) && delta > 0.0f ? std::min(delta, 0.25f) : 0.0f),
      amplitudeBlend(deltaSeconds > 0.0f ? (1.0f - std::exp(-deltaSeconds / 0.18f)) : 1.0f),
      bankBlend(deltaSeconds > 0.0f ? (1.0f - std::exp(-deltaSeconds / 0.14f)) : 1.0f)
    {}

    float deltaSeconds;
    float amplitudeBlend;
    float bankBlend;
  };

  // Angles match Skyrim's NiMatrix3 MakeYRotation convention:
  // positive Y rotation raises +X (right wing) and lowers -X (left wing).
  struct WingFlapPose
  {
    float rightInnerRad{};
    float rightOuterRad{};
    float leftInnerRad{};
    float leftOuterRad{};
    float bodyBankRad{};
  };

  class WingFlapController
  {
  public:
    void Reset() noexcept
    {
      phase_ = 0.0f;
      amplitudeScale_ = 1.0f;
      bodyBankRad_ = 0.0f;
    }

    WingFlapPose Step(
      const WingFlapFrame&          frame,
      float                         pitchRad,
      float                         yawRateRadPerSec,
      bool                          isLaunchPhase,
      const PreparedWingFlapParams& params) noexcept
    {
      if (!params.enabled) {
        return {};
      }

      const float safePitch = std::isfinite(pitchRad) ? pitchRad : 0.0f;
      const float safeYawRate = std::isfinite(yawRateRadPerSec) ? yawRateRadPerSec : 0.0f;

      // In Skyrim pitch < 0 is nose-up (climb), pitch > 0 is nose-down (dive).
      const float climbEffort = std::clamp(-safePitch / (30.0f * kDegToRad), 0.0f, 1.0f);
      const float turnEffort = std::clamp(std::abs(safeYawRate) / (180.0f * kDegToRad), 0.0f, 1.0f);
      const float launchEffort = isLaunchPhase ? 1.0f : 0.0f;
      const float effort = std::max(launchEffort, std::max(climbEffort, turnEffort * 0.7f));

      const float effectiveHz = params.frequencyHz * (1.0f + params.extraFrequencyFactor * effort);
      phase_ = std::fmod(phase_ + kTwoPi * effectiveHz * frame.deltaSeconds, kTwoPi);
      if (phase_ < 0.0f) {
        phase_ += kTwoPi;
      }

      float targetAmpScale = 1.0f;
      if (params.diveEnabled) {
        const float pitchDeg = safePitch * kRadToDeg;
        const float t = std::clamp((pitchDeg - params.diveStartDeg) / params.diveSpanDeg, 0.0f, 1.0f);
        const float smooth = t * t * (3.0f - 2.0f * t);
        targetAmpScale = 1.0f - (1.0f - 0.18f) * smooth;
      }

      amplitudeScale_ += (targetAmpScale - amplitudeScale_) * frame.amplitudeBlend;

      // Positive yawRate turns clockwise (right): bank right by lowering +X (negative Y rotation).
      const float targetBank = -std::clamp(safeYawRate / (180.0f * kDegToRad), -1.0f, 1.0f) * params.bankMaxRad;
      bodyBankRad_ += (targetBank - bodyBankRad_) * frame.bankBlend;

      const float innerAmpRad = params.innerAmplitudeRad * amplitudeScale_;
      const float outerAmpRad = params.outerAmplitudeRad * amplitudeScale_;
      const float outerBiasRad = params.outerBiasRad * amplitudeScale_;
      const float rightInner = std::sin(phase_) * innerAmpRad;
      const float rightOuter = std::sin(phase_ - params.outerPhaseLagRad) * outerAmpRad - outerBiasRad;

      return WingFlapPose{
        .rightInnerRad = rightInner,
        .rightOuterRad = rightOuter,
        .leftInnerRad = -rightInner,
        .leftOuterRad = -rightOuter,
        .bodyBankRad = bodyBankRad_
      };
    }

    [[nodiscard]] float Phase() const noexcept
    {
      return phase_;
    }

    [[nodiscard]] float AmplitudeScale() const noexcept
    {
      return amplitudeScale_;
    }

  private:
    float phase_{ 0.0f };
    float amplitudeScale_{ 1.0f };
    float bodyBankRad_{ 0.0f };
  };

  // Fixed-capacity sample batch so hot-path step tracking allocates zero heap memory.
  inline constexpr std::size_t kMaxDropsPerStep = 4;

  struct FireTrailBatch
  {
    std::array<Vec3, kMaxDropsPerStep> positions{};
    std::size_t                        count{};
  };

  class FireTrailTracker
  {
  public:
    void Reset(const Vec3& startPosition) noexcept
    {
      dropsEmitted_ = 0;
      SkipTo(startPosition);
    }

    void SkipTo(const Vec3& position) noexcept
    {
      lastPosition_ = position;
      accumulatedDistance_ = 0.0f;
      initialized_ = true;
    }

    // maxDrops == 0 means unlimited drops for the entire flight while older ground hazards expire naturally.
    FireTrailBatch Advance(const Vec3& currentPosition, float stepDistance, std::uint32_t maxDrops) noexcept
    {
      FireTrailBatch batch{};
      const bool capped = maxDrops > 0u;
      if (stepDistance <= kEpsilon || (capped && dropsEmitted_ >= maxDrops)) {
        lastPosition_ = currentPosition;
        initialized_ = true;
        return batch;
      }

      if (!initialized_) {
        Reset(currentPosition);
        return batch;
      }

      const Vec3 delta = currentPosition - lastPosition_;
      const float segmentLength = delta.Length();
      if (segmentLength <= kEpsilon || !std::isfinite(segmentLength)) {
        return batch;
      }

      const float startAccum = accumulatedDistance_;
      accumulatedDistance_ += segmentLength;

      while (accumulatedDistance_ >= stepDistance &&
             (!capped || dropsEmitted_ < maxDrops) &&
             batch.count < kMaxDropsPerStep) {
        const float distAlongSegment = stepDistance - startAccum + static_cast<float>(batch.count) * stepDistance;
        const float t = std::clamp(distAlongSegment / segmentLength, 0.0f, 1.0f);
        batch.positions[batch.count++] = lastPosition_ + delta * t;
        accumulatedDistance_ -= stepDistance;
        ++dropsEmitted_;
      }

      // Prevent unbounded buildup if a huge single-frame jump occurred.
      if (accumulatedDistance_ >= stepDistance) {
        accumulatedDistance_ = std::fmod(accumulatedDistance_, stepDistance);
      }

      lastPosition_ = currentPosition;
      return batch;
    }

    [[nodiscard]] std::uint32_t DropsEmitted() const noexcept
    {
      return dropsEmitted_;
    }

    [[nodiscard]] float AccumulatedDistance() const noexcept
    {
      return accumulatedDistance_;
    }

  private:
    Vec3          lastPosition_{};
    float         accumulatedDistance_{};
    std::uint32_t dropsEmitted_{};
    bool          initialized_{ false };
  };

  // ---- Pure-Domain Target Priority Scoring ----
  // Prioritizes active combat enemies over non-combat wildlife/neutrals and prefers
  // targets aligned with the bird's forward flight direction over slightly closer off-axis targets.
  struct TargetCandidateInfo
  {
    float distance{ 0.0f };
    float forwardDot{ 1.0f };       // [-1, +1] dot(birdForward, dirToTarget)
    bool  inCombat{ false };
    bool  hostileToCaster{ false };
    bool  targetingCaster{ false };
  };

  struct TargetScore
  {
    std::uint8_t tier{ 2 };              // 0 = active hostile in combat, 1 = hostile or in combat, 2 = non-combat neutral
    float        effectiveDistance{ 1.0e9f };

    [[nodiscard]] constexpr bool IsBetterThan(const TargetScore& other) const noexcept
    {
      if (tier != other.tier) {
        return tier < other.tier;
      }
      return effectiveDistance < other.effectiveDistance;
    }
  };

  inline TargetScore ScoreTargetCandidate(
    const TargetCandidateInfo& info,
    float                      angleWeight = 0.85f) noexcept
  {
    TargetScore out{};
    if (info.inCombat && (info.hostileToCaster || info.targetingCaster)) {
      out.tier = 0;
    } else if (info.inCombat || info.hostileToCaster || info.targetingCaster) {
      out.tier = 1;
    } else {
      out.tier = 2;
    }

    const float safeDist =
      (std::isfinite(info.distance) && info.distance > 0.0f) ? info.distance : 1.0e6f;
    const float align =
      std::isfinite(info.forwardDot) ? std::clamp(info.forwardDot, -1.0f, 1.0f) : 0.0f;
    const float safeWeight =
      (std::isfinite(angleWeight) && angleWeight >= 0.0f) ? angleWeight : 0.85f;

    // Soften angular penalty at point-blank melee range so enemies right beside the caster are not ignored.
    const float meleeBlend = std::clamp(safeDist / 220.0f, 0.25f, 1.0f);
    const float turnMultiplier = 1.0f + (safeWeight * meleeBlend) * (1.0f - align);
    const float aggroBonus = info.targetingCaster ? 0.88f : 1.0f;
    out.effectiveDistance = safeDist * turnMultiplier * aggroBonus;
    return out;
  }
}
