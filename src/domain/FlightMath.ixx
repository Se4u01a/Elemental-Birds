module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>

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

  // Offsets a fire-trail drop behind the projectile along its horizontal flight direction so it
  // stays clear of the bird's collision phantom without pushing the spawn point below the terrain.
  inline Vec3 ComputeFireTrailOrigin(
    const Vec3& samplePosition,
    const Vec3& unitDirection,
    float       trailingOffset = 32.0f) noexcept
  {
    if (trailingOffset <= 0.0f) {
      return samplePosition;
    }
    const Vec3 horizontal{ unitDirection.x, unitDirection.y, 0.0f };
    if (const auto unitHoriz = horizontal.Normalized()) {
      return samplePosition - (*unitHoriz) * trailingOffset;
    }
    return samplePosition;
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
    Stopped,
    InvalidState
  };

  struct FlightParams
  {
    float gravityScale{ 0.0f };
    float launchDelay{ 0.25f };
    float launchPitchOffsetDeg{ -18.0f };
    float maxFlightTime{ 8.0f };
    float searchRadius{ 3000.0f };
    float turnRateDegPerSec{ 180.0f };
    float accelerateToSpeed{ 1400.0f };
    float accelerationPerSec{ 1800.0f };
    float minSpeedThreshold{ 50.0f };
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
      phase_ = params.launchDelay > 0.0f ? FlightPhase::Launch : FlightPhase::Homing;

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

    FlightStepResult Step(
      float                      deltaSeconds,
      const Vec3&                currentPosition,
      const Vec3&                currentVelocity,
      const std::optional<Vec3>& targetPosition,
      const FlightParams&        params) noexcept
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
      if (params.maxFlightTime > 0.0f && elapsed_ >= params.maxFlightTime) {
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

      Vec3 newDir = *currentDir;
      float newSpeed = speed;

      if (phase_ == FlightPhase::Homing) {
        if (targetPosition) {
          if (const auto toTarget = (*targetPosition - currentPosition).Normalized()) {
            const float maxTurnRad = std::max(0.0f, params.turnRateDegPerSec) * kDegToRad * deltaSeconds;
            newDir = RotateDirectionTowards(*currentDir, *toTarget, maxTurnRad);
          }
        }

        if (params.accelerateToSpeed > 0.0f && deltaSeconds > 0.0f) {
          const float accelRate = params.accelerationPerSec > 0.0f ? params.accelerationPerSec : 1800.0f;
          const float diff = params.accelerateToSpeed - newSpeed;
          const float maxStep = accelRate * deltaSeconds;
          if (std::abs(diff) <= maxStep) {
            newSpeed = params.accelerateToSpeed;
          } else {
            newSpeed += diff > 0.0f ? maxStep : -maxStep;
          }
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

    void MarkFinished() noexcept
    {
      phase_ = FlightPhase::Finished;
    }

  private:
    FlightPhase phase_{ FlightPhase::Launch };
    float       elapsed_{};
    float       lastYaw_{};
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
      lastPosition_ = startPosition;
      accumulatedDistance_ = 0.0f;
      dropsEmitted_ = 0;
      initialized_ = true;
    }

    FireTrailBatch Advance(const Vec3& currentPosition, float stepDistance, std::uint32_t maxDrops) noexcept
    {
      FireTrailBatch batch{};
      if (stepDistance <= kEpsilon || maxDrops == 0 || dropsEmitted_ >= maxDrops) {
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

      while (accumulatedDistance_ >= stepDistance && dropsEmitted_ < maxDrops && batch.count < kMaxDropsPerStep) {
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
}
