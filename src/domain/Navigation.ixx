module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <queue>
#include <span>
#include <unordered_map>
#include <vector>

export module Firebird.Navigation;
import Firebird.FlightMath;

export namespace Firebird::Navigation
{
  inline constexpr std::size_t kProbeCount = 15;
  // Minimum upward launch Z component (~21.7 deg) to classify a cast as intentionally aimed into the sky.
  inline constexpr float kSkywardCastMinZ = 0.37f;

  inline bool IsSkywardCast(const Flight::Vec3& unitDirection) noexcept
  {
    return std::isfinite(unitDirection.z) && unitDirection.z >= kSkywardCastMinZ;
  }

  struct AvoidanceParams
  {
    bool          enabled{ true };
    bool          havokEnabled{ true };
    float         probeDistance{ 420.0f };
    float         clearanceRadius{ 52.0f };
    float         probeInterval{ 0.05f };
    float         avoidanceTurnBoost{ 1.45f };
    float         minGroundClearance{ 100.0f }; // ground-skim floor clearance above terrain (~1.4 m in Skyrim units)
    float         diveDistance{ 260.0f };       // terminal strike distance allowed to dive below minGroundClearance
    bool          navmeshEnabled{ true };
    float         navmeshFlightHeight{ 105.0f };
    float         navmeshRepathInterval{ 0.30f };
    std::uint32_t navmeshMaxNodes{ 1536 };
    bool          verticalVaultEnabled{ true };
    float         vaultMinCeiling{ 170.0f };
    bool          dubinsOvershootEnabled{ true };
    float         dubinsTurnMargin{ 1.05f };
  };

  enum class AvoidanceManeuver : std::uint8_t
  {
    None = 0,
    VerticalVault,
    DubinsExtend,
    ContextSteer
  };

  struct VerticalVaultProbe
  {
    float ceilingClearance{ std::numeric_limits<float>::infinity() };
    float vaultArcHitFraction{ 1.0f };
    float overTopHitFraction{ 1.0f };
    bool  hasVaultSample{ false };
  };

  struct ProbeSample
  {
    Flight::Vec3 direction{};
    float        hitFraction{ 1.0f };
    Flight::Vec3 hitNormal{};
    bool         hit{ false };
  };

  struct AvoidanceState
  {
    std::vector<Flight::Vec3> navWaypoints{};
    std::size_t               navWaypointIndex{ 0 };
    Flight::Vec3              cachedSteerDir{};
    float                     probeCooldown{ 0.0f };
    float                     repathCooldown{ 0.0f };
    float                     commitTimer{ 0.0f };
    std::int8_t               committedSide{ 0 };  // -1 = left, +1 = right, 0 = none
    float                     vaultTimer{ 0.0f };
    float                     dubinsExtendTimer{ 0.0f };
    Flight::Vec3              dubinsExtendDir{};
    AvoidanceManeuver         activeManeuver{ AvoidanceManeuver::None };
    bool                        hasCachedSteer{ false };
    bool                        activelyAvoiding{ false };
    bool                        cachedUrgentGround{ false };
    bool                        hasAttemptedPath{ false };
    std::int8_t                 orbitDirection{ 1 };
    float                       orbitReverseCooldown{ 0.0f };
    float                       patrolRefreshCooldown{ 0.0f };
    std::optional<Flight::Vec3> cachedSafePatrolPoint{};
    Flight::Vec3                cachedPatrolPlayerPos{};

    void Reset(bool preserveOrbitDirection = false) noexcept
    {
      navWaypoints.clear();
      navWaypointIndex = 0;
      cachedSteerDir = {};
      probeCooldown = 0.0f;
      repathCooldown = 0.0f;
      commitTimer = 0.0f;
      committedSide = 0;
      vaultTimer = 0.0f;
      dubinsExtendTimer = 0.0f;
      dubinsExtendDir = {};
      activeManeuver = AvoidanceManeuver::None;
      hasCachedSteer = false;
      activelyAvoiding = false;
      cachedUrgentGround = false;
      hasAttemptedPath = false;
      if (!preserveOrbitDirection) {
        orbitDirection = 1;
      }
      orbitReverseCooldown = 0.0f;
      patrolRefreshCooldown = 0.0f;
      cachedSafePatrolPoint.reset();
      cachedPatrolPlayerPos = {};
    }

    void ClearPath() noexcept
    {
      navWaypoints.clear();
      navWaypointIndex = 0;
    }
  };

  struct SteeringBasis
  {
    Flight::Vec3 right{};
    Flight::Vec3 forward{};
    Flight::Vec3 up{};
  };

  inline SteeringBasis BuildSteeringBasis(const Flight::Vec3& forwardUnit) noexcept
  {
    const Flight::Vec3 fwd = forwardUnit.Normalized().value_or(Flight::Vec3{ 0.0f, 1.0f, 0.0f });
    const Flight::Vec3 worldUp =
      std::abs(fwd.z) < 0.92f ? Flight::Vec3{ 0.0f, 0.0f, 1.0f } : Flight::Vec3{ 0.0f, 1.0f, 0.0f };
    // Right-handed Skyrim frame: forward = +Y, right = +X = forward x worldUp, up = +Z = right x forward.
    const Flight::Vec3 right = fwd.Cross(worldUp).Normalized().value_or(Flight::Vec3{ 1.0f, 0.0f, 0.0f });
    const Flight::Vec3 up = right.Cross(fwd).Normalized().value_or(Flight::Vec3{ 0.0f, 0.0f, 1.0f });
    return { right, fwd, up };
  }

  inline Flight::Vec3 MakeOffsetDirection(
    const SteeringBasis& basis,
    float                yawDeg,
    float                pitchDeg) noexcept
  {
    const float yaw = yawDeg * Flight::kDegToRad;
    const float pitch = pitchDeg * Flight::kDegToRad;
    const float cp = std::cos(pitch);
    const Flight::Vec3 dir =
      basis.forward * (std::cos(yaw) * cp) +
      basis.right * (std::sin(yaw) * cp) +
      basis.up * std::sin(pitch);
    return dir.Normalized().value_or(basis.forward);
  }

  // Builds a 15-ray 3D feeler fan around `forward` plus the direct goal direction.
  // Index 0 is straight forward; indices 1..8 probe left/right corridors, doorways, and wide wall escapes;
  // indices 9..11 probe vertical clearance; indices 12..13 probe upper diagonals; index 14 probes direct goal.
  inline std::array<Flight::Vec3, kProbeCount> BuildProbeDirections(
    const Flight::Vec3& forwardUnit,
    const Flight::Vec3& goalDirUnit) noexcept
  {
    const auto basis = BuildSteeringBasis(forwardUnit);
    const Flight::Vec3 safeGoal = goalDirUnit.Normalized().value_or(basis.forward);

    return {
      basis.forward,                               // 0: straight ahead
      MakeOffsetDirection(basis,  -22.0f,  0.0f),  // 1: narrow left
      MakeOffsetDirection(basis,   22.0f,  0.0f),  // 2: narrow right
      MakeOffsetDirection(basis,  -48.0f,  0.0f),  // 3: mid left (doorway/corner)
      MakeOffsetDirection(basis,   48.0f,  0.0f),  // 4: mid right (doorway/corner)
      MakeOffsetDirection(basis,  -78.0f,  0.0f),  // 5: sharp left
      MakeOffsetDirection(basis,   78.0f,  0.0f),  // 6: sharp right
      MakeOffsetDirection(basis, -108.0f,  0.0f),  // 7: wide escape left (flat wall peel-off)
      MakeOffsetDirection(basis,  108.0f,  0.0f),  // 8: wide escape right (flat wall peel-off)
      MakeOffsetDirection(basis,    0.0f, 24.0f),  // 9: gentle climb
      MakeOffsetDirection(basis,    0.0f, 52.0f),  // 10: steep climb (over fence/wall)
      MakeOffsetDirection(basis,    0.0f, -20.0f), // 11: duck under archway/lintel
      MakeOffsetDirection(basis,  -38.0f, 24.0f),  // 12: upper-left diagonal
      MakeOffsetDirection(basis,   38.0f, 24.0f),  // 13: upper-right diagonal
      safeGoal                                     // 14: direct goal/waypoint ray
    };
  }

  // Two-phase fireball + latched ground-skim terrain following:
  // - Phase 1 (before leveling cushion engages, `*ioGroundSkimLatched == false`):
  //   Flies freely like a normal fireball projectile with ZERO top-down ground magnet.
  // - Cushion transition: when descending into the dynamic leveling cushion or dropping below
  //   `minGroundClearance` (outside direct-LOS `diveDistance`), smoothly levels out to `minGroundClearance`
  //   instead of exploding into the floor and latches `*ioGroundSkimLatched = true` (unless `skyCast`).
  // - Phase 2 (after leveling cushion engages, `*ioGroundSkimLatched == true`):
  //   Hugs terrain contours smoothly at `minGroundClearance`: climbs over rising slopes and gently
  //   pulls downward over hills/downhill slopes (yielding cleanly to terminal dive, `skyCast`/`VerticalVault`,
  //   or climbing toward an elevated locked target).
  inline Flight::Vec3 ApplyGroundClearance(
    const Flight::Vec3&    desiredDirUnit,
    float                  groundAltitude,
    float                  distToTarget,
    bool                   hasDirectLosToTarget,
    const AvoidanceParams& params,
    bool&                  outEnforced,
    bool                   skyCast = false,
    bool                   hasLockedTarget = false,
    bool*                  outUrgentPullUp = nullptr,
    bool*                  ioGroundSkimLatched = nullptr) noexcept
  {
    outEnforced = false;
    if (outUrgentPullUp) {
      *outUrgentPullUp = false;
    }
    if (params.minGroundClearance <= 0.0f || !std::isfinite(groundAltitude)) {
      return desiredDirUnit;
    }

    // Permit diving freely when close enough to strike the visible target.
    if (hasDirectLosToTarget && std::isfinite(distToTarget) && distToTarget <= params.diveDistance) {
      return desiredDirUnit;
    }

    const auto setDirZ = [&](float targetZ) noexcept -> Flight::Vec3 {
      const float clampedZ = std::clamp(targetZ, -0.85f, 0.85f);
      const float horizScale = std::sqrt(std::max(0.0f, 1.0f - clampedZ * clampedZ));
      const Flight::Vec3 horiz{ desiredDirUnit.x, desiredDirUnit.y, 0.0f };
      const Flight::Vec3 unitHoriz = horiz.Normalized().value_or(Flight::Vec3{ 0.0f, 1.0f, 0.0f });
      return Flight::Vec3{
        unitHoriz.x * horizScale,
        unitHoriz.y * horizScale,
        clampedZ
      }.Normalized().value_or(desiredDirUnit);
    };

    const float floorAlt = params.minGroundClearance;

    // 1. Below ground-skim floor: lift smoothly back up to floorAlt and latch terrain-hugging skim mode.
    if (groundAltitude < floorAlt) {
      if (ioGroundSkimLatched && !skyCast) {
        *ioGroundSkimLatched = true;
      }
      const float deficit = std::clamp((floorAlt - groundAltitude) / std::max(24.0f, floorAlt), 0.0f, 1.0f);
      const float minAllowedZ = 0.05f + 0.50f * deficit;
      if (desiredDirUnit.z < minAllowedZ) {
        outEnforced = true;
        if (outUrgentPullUp) {
          *outUrgentPullUp = (groundAltitude < floorAlt * 0.85f) || (desiredDirUnit.z < -0.15f);
        }
        return setDirZ(minAllowedZ);
      }
      return desiredDirUnit;
    }

    // 2. Descending toward terrain: engage smooth pull-up cushion once close enough to level out,
    //    and latch ground-skim mode so terrain-hugging activates after the cushion levels the bird.
    if (desiredDirUnit.z < -0.005f) {
      const float descentSin = std::clamp(-desiredDirUnit.z, 0.0f, 1.0f);
      const float baseBuffer = std::clamp(floorAlt * 0.45f, 35.0f, 65.0f);
      const float pullUpMargin = descentSin * descentSin * 190.0f;
      const float cushionWidth = baseBuffer + pullUpMargin;
      const float cushionTop = floorAlt + cushionWidth;

      if (groundAltitude < cushionTop) {
        if (ioGroundSkimLatched && !skyCast) {
          *ioGroundSkimLatched = true;
        }
        const float ratio = std::clamp((groundAltitude - floorAlt) / std::max(16.0f, cushionWidth), 0.0f, 1.0f);
        const float minAllowedZ = desiredDirUnit.z * (ratio * ratio);
        if (desiredDirUnit.z < minAllowedZ - 0.005f) {
          outEnforced = true;
          if (outUrgentPullUp) {
            *outUrgentPullUp = (descentSin >= 0.30f && ratio < 0.70f);
          }
          return setDirZ(minAllowedZ);
        }
        return desiredDirUnit;
      }
    }

    // 3. Post-cushion terrain hugging: once latched in ground-skim mode, gently pull downward over
    //    downhill slopes / hill crests to stay hugged to `floorAlt`, unless climbing to an elevated target or vaulting.
    const bool skimLatched = ioGroundSkimLatched != nullptr && *ioGroundSkimLatched;
    if (!skimLatched || skyCast) {
      return desiredDirUnit;
    }
    if (hasLockedTarget && desiredDirUnit.z > 0.08f) {
      return desiredDirUnit;
    }

    constexpr float kHugDeadband = 10.0f;
    const float excess = groundAltitude - floorAlt;
    if (excess <= kHugDeadband) {
      return desiredDirUnit;
    }

    const float pullSpan = std::max(90.0f, floorAlt * 1.4f);
    const float pullFrac = std::clamp((excess - kHugDeadband) / pullSpan, 0.0f, 1.0f);
    const float desiredHugZ = -0.42f * pullFrac;
    if (desiredDirUnit.z > desiredHugZ + 0.005f) {
      outEnforced = true;
      return setDirZ(desiredHugZ);
    }
    return desiredDirUnit;
  }

  // Advances through NavMesh waypoints as the bird approaches or passes them.
  // Returns the active navigation waypoint if one remains, or std::nullopt when path is complete.
  inline std::optional<Flight::Vec3> AdvanceWaypoint(
    const Flight::Vec3& currentPos,
    AvoidanceState&     state,
    float               reachRadius = 115.0f) noexcept
  {
    if (state.navWaypoints.empty() || state.navWaypointIndex >= state.navWaypoints.size()) {
      return std::nullopt;
    }

    const float reachSq = std::max(16.0f, reachRadius) * std::max(16.0f, reachRadius);
    while (state.navWaypointIndex < state.navWaypoints.size()) {
      const auto& wp = state.navWaypoints[state.navWaypointIndex];
      const Flight::Vec3 diff = wp - currentPos;
      // Use horizontal-weighted distance so flying slightly above/below a waypoint still advances cleanly.
      const float horizSq = diff.x * diff.x + diff.y * diff.y;
      const float vertSq = diff.z * diff.z * 0.35f;
      if (horizSq + vertSq <= reachSq) {
        ++state.navWaypointIndex;
        continue;
      }

      // If already closer to the next waypoint than the current one, skip ahead cleanly.
      if (state.navWaypointIndex + 1 < state.navWaypoints.size()) {
        const Flight::Vec3 nextDiff = state.navWaypoints[state.navWaypointIndex + 1] - currentPos;
        if (nextDiff.LengthSq() < diff.LengthSq() * 0.85f) {
          ++state.navWaypointIndex;
          continue;
        }
      }
      break;
    }

    if (state.navWaypointIndex < state.navWaypoints.size()) {
      return state.navWaypoints[state.navWaypointIndex];
    }
    return std::nullopt;
  }

  struct SteeringOutput
  {
    Flight::Vec3      direction{};
    bool              avoiding{ false };
    AvoidanceManeuver maneuver{ AvoidanceManeuver::None };
    bool              urgentGroundPullUp{ false };
  };

  // Physical minimum turning radius R_min = v / omega_max for horizontal Dubins kinematics.
  inline float ComputeTurnRadius(float speed, float turnRateDegPerSec) noexcept
  {
    const float safeSpeed = std::isfinite(speed) ? std::clamp(speed, 250.0f, 3000.0f) : 900.0f;
    const float safeTurnDeg = std::isfinite(turnRateDegPerSec) ? std::clamp(turnRateDegPerSec, 15.0f, 1440.0f) : 240.0f;
    return safeSpeed / (safeTurnDeg * Flight::kDegToRad);
  }

  // Dubins kinematic reachability test in XY: returns true if `goalPoint` lies strictly inside
  // the minimum turning circle of radius `turnRadius` tangent to `currentDirUnit` on its side.
  inline bool IsInsideTurningCircle(
    const Flight::Vec3& currentPos,
    const Flight::Vec3& currentDirUnit,
    const Flight::Vec3& goalPoint,
    float               turnRadius) noexcept
  {
    if (!std::isfinite(turnRadius) || turnRadius <= 8.0f) {
      return false;
    }
    const Flight::Vec3 fwdXY{ currentDirUnit.x, currentDirUnit.y, 0.0f };
    const float fwdLen = fwdXY.Length();
    if (fwdLen < 0.15f) {
      return false;
    }
    const Flight::Vec3 f = fwdXY / fwdLen;
    // Right-handed Skyrim XY frame: forward x +Z = (f.y, -f.x, 0).
    const Flight::Vec3 r{ f.y, -f.x, 0.0f };
    const Flight::Vec3 delta{ goalPoint.x - currentPos.x, goalPoint.y - currentPos.y, 0.0f };
    if (delta.LengthSq() < 16.0f * 16.0f) {
      return false;
    }
    const float side = delta.Dot(r) >= 0.0f ? 1.0f : -1.0f;
    const Flight::Vec3 center{
      currentPos.x + r.x * (side * turnRadius),
      currentPos.y + r.y * (side * turnRadius),
      0.0f
    };
    const float dx = goalPoint.x - center.x;
    const float dy = goalPoint.y - center.y;
    const float distToCenter = std::sqrt(dx * dx + dy * dy);
    return distToCenter < turnRadius * 0.96f;
  }

  // Evaluates whether the bird should gracefully soar upward over an obstacle when overhead ceiling permits.
  inline std::optional<Flight::Vec3> EvaluateVerticalVault(
    const Flight::Vec3&                         currentPos,
    const Flight::Vec3&                         currentDirUnit,
    const Flight::Vec3&                         goalPoint,
    bool                                        hasLosToGoal,
    float                                       probeDistance,
    const std::array<ProbeSample, kProbeCount>& samples,
    const VerticalVaultProbe&                   vaultProbe,
    float                                       turnRadius,
    const AvoidanceParams&                      params,
    AvoidanceState&                             state,
    bool                                        allowDive) noexcept
  {
    if (!params.verticalVaultEnabled || !vaultProbe.hasVaultSample || allowDive) {
      return std::nullopt;
    }
    if (!std::isfinite(params.vaultMinCeiling) || vaultProbe.ceilingClearance < params.vaultMinCeiling) {
      return std::nullopt;
    }

    const ProbeSample& fwdSample = samples[0];
    const float safeProbeDist = std::max(64.0f, probeDistance);
    const float fwdClearDist = fwdSample.hit ? (fwdSample.hitFraction * safeProbeDist) : safeProbeDist;
    const float safeMargin = std::max(24.0f, params.clearanceRadius);
    const float vaultTriggerDist = std::min(safeProbeDist, std::max(safeMargin * 3.0f, turnRadius * 0.85f));
    const bool obstacleAhead = !hasLosToGoal || (fwdSample.hit && fwdClearDist < vaultTriggerDist);
    if (!obstacleAhead) {
      return std::nullopt;
    }

    const bool upperCorridorOpen =
      vaultProbe.vaultArcHitFraction >= 0.65f &&
      vaultProbe.overTopHitFraction >= 0.55f;
    const bool canContinueVault =
      state.vaultTimer > 0.0f &&
      !hasLosToGoal &&
      vaultProbe.vaultArcHitFraction >= 0.55f;

    if (!upperCorridorOpen && !canContinueVault) {
      return std::nullopt;
    }

    const Flight::Vec3 toGoal = (goalPoint - currentPos).Normalized().value_or(currentDirUnit);
    Flight::Vec3 horiz{ toGoal.x, toGoal.y, 0.0f };
    if (horiz.LengthSq() < 1.0e-4f) {
      horiz = Flight::Vec3{ currentDirUnit.x, currentDirUnit.y, 0.0f };
    }
    const Flight::Vec3 unitHoriz = horiz.Normalized().value_or(Flight::Vec3{ 0.0f, 1.0f, 0.0f });

    const float urgency = fwdSample.hit
      ? std::clamp(1.0f - (fwdClearDist / std::max(64.0f, vaultTriggerDist)), 0.0f, 1.0f)
      : 0.45f;
    const float headroomFactor = std::isfinite(vaultProbe.ceilingClearance)
      ? std::clamp((vaultProbe.ceilingClearance - params.vaultMinCeiling) / 220.0f, 0.25f, 1.0f)
      : 1.0f;
    const float pitchDeg = std::clamp(28.0f + 22.0f * urgency * headroomFactor, 26.0f, 50.0f);
    const float pitchRad = pitchDeg * Flight::kDegToRad;
    const float cp = std::cos(pitchRad);

    state.vaultTimer = 0.45f;
    state.dubinsExtendTimer = 0.0f;
    return Flight::Vec3{
      unitHoriz.x * cp,
      unitHoriz.y * cp,
      std::sin(pitchRad)
    }.Normalized().value_or(currentDirUnit);
  }

  // Evaluates Dubins Overshoot / Extension: when the goal is off-axis inside the bird's minimum turning circle,
  // extends along the clearest forward tangent until the goal exits the turning circle so the bird can execute
  // a single wide, obstacle-free re-entry turn onto the target.
  inline std::optional<Flight::Vec3> EvaluateDubinsOvershoot(
    const Flight::Vec3&                         currentPos,
    const Flight::Vec3&                         currentDirUnit,
    const Flight::Vec3&                         goalPoint,
    bool                                        hasLosToGoal,
    float                                       probeDistance,
    const std::array<ProbeSample, kProbeCount>& samples,
    float                                       turnRadius,
    const AvoidanceParams&                      params,
    AvoidanceState&                             state,
    bool                                        allowDive) noexcept
  {
    if (!params.dubinsOvershootEnabled || allowDive || !(turnRadius > 32.0f)) {
      return std::nullopt;
    }

    const float effectiveRadius = turnRadius * std::clamp(params.dubinsTurnMargin, 0.7f, 2.0f);
    const bool insideDeadCircle = IsInsideTurningCircle(currentPos, currentDirUnit, goalPoint, effectiveRadius);
    const Flight::Vec3 toGoal = (goalPoint - currentPos).Normalized().value_or(currentDirUnit);
    const float goalAlign = currentDirUnit.Dot(toGoal);
    const float distToGoal = Flight::Distance(currentPos, goalPoint);

    const ProbeSample& fwdSample = samples[0];
    const float safeProbeDist = std::max(64.0f, probeDistance);
    const float fwdClearDist = fwdSample.hit ? (fwdSample.hitFraction * safeProbeDist) : safeProbeDist;
    const float safeMargin = std::max(24.0f, params.clearanceRadius);

    if (!insideDeadCircle && hasLosToGoal) {
      state.dubinsExtendTimer = 0.0f;
      return std::nullopt;
    }

    const bool forwardBlocked = fwdSample.hit && fwdClearDist < safeMargin * 2.5f;
    const bool shouldStartExtend =
      insideDeadCircle &&
      goalAlign < 0.35f &&
      (!hasLosToGoal || forwardBlocked || distToGoal > params.diveDistance * 0.85f);
    const bool shouldContinueExtend =
      state.dubinsExtendTimer > 0.0f &&
      insideDeadCircle;

    if (!shouldStartExtend && !shouldContinueExtend) {
      return std::nullopt;
    }

    static constexpr std::array<std::size_t, 5> kExtendIndices{ 0, 1, 2, 3, 4 };
    float bestScore = -std::numeric_limits<float>::infinity();
    std::optional<Flight::Vec3> bestDir;

    for (const std::size_t idx : kExtendIndices) {
      const auto& s = samples[idx];
      const float clearance = s.hit ? std::clamp(s.hitFraction, 0.0f, 1.0f) : 1.0f;
      const float clearDist = clearance * safeProbeDist;
      if (s.hit && clearDist < std::max(safeMargin * 2.4f, 110.0f)) {
        continue;
      }
      const Flight::Vec3 dir = s.direction.Normalized().value_or(currentDirUnit);
      float score = clearance * 1.6f + dir.Dot(currentDirUnit) * 0.55f;
      if (state.dubinsExtendTimer > 0.0f && state.dubinsExtendDir.LengthSq() > 0.5f) {
        score += dir.Dot(state.dubinsExtendDir) * 0.45f;
      }
      if (score > bestScore) {
        bestScore = score;
        bestDir = dir;
      }
    }

    if (!bestDir) {
      state.dubinsExtendTimer = 0.0f;
      return std::nullopt;
    }

    state.dubinsExtendDir = *bestDir;
    if (shouldStartExtend && state.dubinsExtendTimer <= 0.0f) {
      state.dubinsExtendTimer = 0.55f;
    }
    return *bestDir;
  }

  // Evaluates hybrid mathematical obstacle avoidance:
  //   1. Ceiling-Aware Vertical Vault (soar over obstacles when sky/ceiling permits)
  //   2. Dubins Turning-Circle Overshoot & Re-entry (extend cleanly past tight corners/dead-circles)
  //   3. 15-ray 3D Context Steering with turn-radius corner padding, wall-slide repulsion,
  //      cruise-altitude holding, and side-commitment hysteresis.
  inline SteeringOutput EvaluateContextSteering(
    const Flight::Vec3&                         currentPos,
    const Flight::Vec3&                         currentDirUnit,
    const Flight::Vec3&                         goalPoint,
    bool                                        hasLosToGoal,
    float                                       probeDistance,
    const std::array<ProbeSample, kProbeCount>& samples,
    const AvoidanceParams&                      params,
    AvoidanceState&                             state,
    float                                       deltaSeconds,
    float                                       groundAltitude = std::numeric_limits<float>::infinity(),
    float                                       distToTarget = std::numeric_limits<float>::infinity(),
    bool                                        hasDirectLosToTarget = false,
    float                                       birdSpeed = 900.0f,
    float                                       turnRateDegPerSec = 125.0f,
    const VerticalVaultProbe&                   vaultProbe = {},
    bool                                        skyCast = false,
    bool*                                       ioGroundSkimLatched = nullptr) noexcept
  {
    const auto basis = BuildSteeringBasis(currentDirUnit);
    const Flight::Vec3 toGoalRaw = goalPoint - currentPos;
    const float distToGoal = toGoalRaw.Length();
    const Flight::Vec3 toGoal = toGoalRaw.Normalized().value_or(basis.forward);
    const float safeProbeDist = std::max(64.0f, probeDistance);
    const bool allowDive = hasDirectLosToTarget && std::isfinite(distToTarget) && distToTarget <= params.diveDistance;

    if (deltaSeconds > 0.0f) {
      if (state.commitTimer > 0.0f) {
        state.commitTimer = std::max(0.0f, state.commitTimer - deltaSeconds);
        if (state.commitTimer <= 0.0f) {
          state.committedSide = 0;
        }
      }
      if (state.vaultTimer > 0.0f) {
        state.vaultTimer = std::max(0.0f, state.vaultTimer - deltaSeconds);
      }
      if (state.dubinsExtendTimer > 0.0f) {
        state.dubinsExtendTimer = std::max(0.0f, state.dubinsExtendTimer - deltaSeconds);
      }
    }

    const float baseTurnRadius = ComputeTurnRadius(birdSpeed, turnRateDegPerSec);
    const float avoidTurnRadius = ComputeTurnRadius(birdSpeed, turnRateDegPerSec * std::max(1.0f, params.avoidanceTurnBoost));

    const ProbeSample& fwdSample = samples[0];
    const ProbeSample& goalSample = samples[kProbeCount - 1];
    const float fwdClearDist = fwdSample.hit ? (fwdSample.hitFraction * safeProbeDist) : safeProbeDist;
    const float goalClearDist = goalSample.hit ? (goalSample.hitFraction * safeProbeDist) : safeProbeDist;
    const float safeMargin = std::max(24.0f, params.clearanceRadius);

    const float neededClearance = std::min(std::max(0.0f, distToGoal - 32.0f), safeMargin * 2.5f);
    const bool forwardSafe = !fwdSample.hit || fwdClearDist >= neededClearance;
    const bool goalRaySafe = !goalSample.hit || goalClearDist >= std::min(distToGoal, safeMargin * 2.2f);
    const bool dubinsNeedsExtend =
      params.dubinsOvershootEnabled &&
      !allowDive &&
      distToGoal > params.diveDistance * 0.85f &&
      basis.forward.Dot(toGoal) < 0.35f &&
      IsInsideTurningCircle(currentPos, basis.forward, goalPoint, baseTurnRadius * params.dubinsTurnMargin);

    if (hasLosToGoal && forwardSafe && goalRaySafe && !dubinsNeedsExtend) {
      bool floorEnforced = false;
      bool urgentGround = false;
      const Flight::Vec3 safeDir = ApplyGroundClearance(
        toGoal, groundAltitude, distToTarget, hasDirectLosToTarget, params, floorEnforced, skyCast, true, &urgentGround, ioGroundSkimLatched);
      state.vaultTimer = 0.0f;
      state.dubinsExtendTimer = 0.0f;
      state.activeManeuver = AvoidanceManeuver::None;
      state.activelyAvoiding = floorEnforced;
      state.cachedSteerDir = safeDir;
      state.hasCachedSteer = true;
      return { safeDir, floorEnforced, AvoidanceManeuver::None, urgentGround };
    }

    // Layer A: Ceiling-Aware Vertical Vault (soar over obstacle when overhead space permits).
    // Pass skyCast=true so cruise-altitude holding never pulls a bird down mid-vault.
    if (const auto vaultDir = EvaluateVerticalVault(
          currentPos,
          basis.forward,
          goalPoint,
          hasLosToGoal,
          safeProbeDist,
          samples,
          vaultProbe,
          avoidTurnRadius,
          params,
          state,
          allowDive)) {
      bool floorEnforced = false;
      const Flight::Vec3 safeVault = ApplyGroundClearance(
        *vaultDir, groundAltitude, distToTarget, hasDirectLosToTarget, params, floorEnforced, true, true);
      state.activeManeuver = AvoidanceManeuver::VerticalVault;
      state.activelyAvoiding = true;
      state.cachedSteerDir = safeVault;
      state.hasCachedSteer = true;
      return { safeVault, true, AvoidanceManeuver::VerticalVault };
    }

    // Layer B: Dubins Turning-Circle Overshoot & Re-entry (extend past tight turn/corner before banking in).
    if (const auto extendDir = EvaluateDubinsOvershoot(
          currentPos,
          basis.forward,
          goalPoint,
          hasLosToGoal,
          safeProbeDist,
          samples,
          baseTurnRadius,
          params,
          state,
          allowDive)) {
      bool floorEnforced = false;
      const Flight::Vec3 safeExtend = ApplyGroundClearance(
        *extendDir, groundAltitude, distToTarget, hasDirectLosToTarget, params, floorEnforced, skyCast, true, nullptr, ioGroundSkimLatched);
      state.activeManeuver = AvoidanceManeuver::DubinsExtend;
      state.activelyAvoiding = true;
      state.cachedSteerDir = safeExtend;
      state.hasCachedSteer = true;
      return { safeExtend, true, AvoidanceManeuver::DubinsExtend };
    }

    // Layer C: 15-ray 3D Context Steering with turn-radius corner padding and side commitment.
    const bool forwardBlocked = fwdSample.hit && fwdSample.hitFraction < 0.80f;
    const bool lowToGround = !allowDive && std::isfinite(groundAltitude) &&
                             params.minGroundClearance > 0.0f &&
                             groundAltitude < params.minGroundClearance * 1.8f;
    const float cornerDangerBand = safeMargin * 2.3f + std::clamp(avoidTurnRadius * 0.16f, 0.0f, 64.0f);

    float bestScore = -std::numeric_limits<float>::infinity();
    std::size_t bestIndex = 0;

    for (std::size_t i = 0; i < kProbeCount; ++i) {
      const auto& s = samples[i];
      const Flight::Vec3 dir = s.direction.Normalized().value_or(basis.forward);
      const float clearance = s.hit ? std::clamp(s.hitFraction, 0.0f, 1.0f) : 1.0f;
      const float clearDist = clearance * safeProbeDist;

      const float goalAlign = dir.Dot(toGoal);
      const float fwdAlign = dir.Dot(basis.forward);

      float openingBonus = 0.0f;
      if (forwardBlocked && clearance > 0.85f) {
        openingBonus = 0.55f;
      }

      float dangerPenalty = 0.0f;
      if (s.hit && clearDist < cornerDangerBand) {
        const float closeness = 1.0f - (clearDist / cornerDangerBand);
        dangerPenalty = 2.6f * closeness;
      }

      float verticalPenalty = std::abs(dir.Dot(basis.up)) * 0.14f;
      if (lowToGround && dir.z < -0.05f) {
        verticalPenalty += 1.25f * (-dir.z);
      }

      float sideBonus = 0.0f;
      const float sideProj = dir.Dot(basis.right);
      if (state.commitTimer > 0.0f && state.committedSide != 0) {
        const std::int8_t dirSide = sideProj > 0.12f ? 1 : (sideProj < -0.12f ? -1 : 0);
        if (dirSide == state.committedSide) {
          sideBonus = 0.30f;
        }
      }

      const float score =
        clearance * 1.45f +
        goalAlign * 0.95f +
        fwdAlign * 0.20f +
        openingBonus +
        sideBonus -
        dangerPenalty -
        verticalPenalty;

      if (score > bestScore) {
        bestScore = score;
        bestIndex = i;
      }
    }

    Flight::Vec3 chosenDir = samples[bestIndex].direction.Normalized().value_or(toGoal);

    if (fwdSample.hit && fwdClearDist < safeMargin * 2.5f) {
      if (const auto normal = fwdSample.hitNormal.Normalized()) {
        const float urgency = std::clamp(1.0f - (fwdClearDist / (safeMargin * 2.5f)), 0.0f, 1.0f);
        const Flight::Vec3 pushed = chosenDir + (*normal) * (0.70f * urgency);
        chosenDir = pushed.Normalized().value_or(chosenDir);
      }
    }

    bool floorEnforced = false;
    bool urgentGround = false;
    chosenDir = ApplyGroundClearance(
      chosenDir, groundAltitude, distToTarget, hasDirectLosToTarget, params, floorEnforced, skyCast, true, &urgentGround, ioGroundSkimLatched);

    const float chosenSideProj = chosenDir.Dot(basis.right);
    if (std::abs(chosenSideProj) > 0.22f) {
      state.committedSide = chosenSideProj > 0.0f ? 1 : -1;
      state.commitTimer = 0.60f;
    }

    state.activeManeuver = AvoidanceManeuver::ContextSteer;
    state.activelyAvoiding = true;
    state.cachedSteerDir = chosenDir;
    state.hasCachedSteer = true;
    return { chosenDir, true, AvoidanceManeuver::ContextSteer, urgentGround };
  }

  // ---- Pure-Domain NavMesh A* Pathfinder ----

  struct NavNodeId
  {
    std::uint32_t meshId{};
    std::uint16_t triIndex{};

    bool operator==(const NavNodeId&) const = default;
  };

  inline constexpr std::uint64_t PackNavNodeKey(NavNodeId id) noexcept
  {
    return (static_cast<std::uint64_t>(id.meshId) << 16) | static_cast<std::uint64_t>(id.triIndex);
  }

  struct NavPortal
  {
    Flight::Vec3 left{};
    Flight::Vec3 right{};
  };

  struct NavTriangleInfo
  {
    Flight::Vec3                centroid{};
    std::array<NavNodeId, 3>    neighbors{};
    std::array<Flight::Vec3, 3> edgeMidpoints{};
    std::array<Flight::Vec3, 3> portalLeft{};
    std::array<Flight::Vec3, 3> portalRight{};
    std::uint8_t                neighborCount{ 0 };
    bool                        hasPortals{ false };
    bool                        preferred{ false };
  };

  namespace detail
  {
    inline float TriArea2XY(const Flight::Vec3& a, const Flight::Vec3& b, const Flight::Vec3& c) noexcept
    {
      return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    }

    inline bool SamePointXY(const Flight::Vec3& a, const Flight::Vec3& b) noexcept
    {
      const float dx = a.x - b.x;
      const float dy = a.y - b.y;
      return (dx * dx + dy * dy) <= 1.0e-2f;
    }
  }

  // Clairvoyance / Recast-style Simple Stupid Funnel Algorithm over a sequence of 3D NavMesh portal edges.
  // Pulls the corridor tight into the shortest smooth path while shrinking each portal inward by `wallMargin`
  // so wings never clip dungeon walls or doorway jambs.
  inline std::vector<Flight::Vec3> FunnelSmoothCorridor(
    const Flight::Vec3&           startPos,
    const Flight::Vec3&           goalPos,
    const std::vector<NavPortal>& rawPortals,
    float                         wallMargin = 28.0f)
  {
    if (rawPortals.empty()) {
      return { goalPos };
    }

    std::vector<NavPortal> portals;
    portals.reserve(rawPortals.size() + 2u);
    portals.push_back(NavPortal{ startPos, startPos });

    Flight::Vec3 prevAnchor = startPos;
    const float safeMargin = std::max(0.0f, wallMargin);
    for (const auto& raw : rawPortals) {
      Flight::Vec3 l = raw.left;
      Flight::Vec3 r = raw.right;
      const Flight::Vec3 mid = (l + r) * 0.5f;

      // Guarantee consistent XY left/right winding relative to corridor traversal direction.
      if (detail::TriArea2XY(prevAnchor, mid, l) < detail::TriArea2XY(prevAnchor, mid, r)) {
        std::swap(l, r);
      }

      // Pull portal endpoints inward so the bird keeps wing clearance from wall corners and lintels.
      const Flight::Vec3 edge = r - l;
      const float edgeLen = edge.Length();
      if (edgeLen > 4.0f && safeMargin > 0.0f) {
        const float shrink = std::min(safeMargin, edgeLen * 0.35f);
        const Flight::Vec3 unitEdge = edge / edgeLen;
        l = l + unitEdge * shrink;
        r = r - unitEdge * shrink;
      }

      portals.push_back(NavPortal{ l, r });
      prevAnchor = mid;
    }
    portals.push_back(NavPortal{ goalPos, goalPos });

    std::vector<Flight::Vec3> out;
    out.reserve(portals.size());

    Flight::Vec3 apex = startPos;
    Flight::Vec3 funnelLeft = startPos;
    Flight::Vec3 funnelRight = startPos;
    std::size_t apexIndex = 0;
    std::size_t leftIndex = 0;
    std::size_t rightIndex = 0;

    std::size_t safety = 0;
    const std::size_t maxSteps = portals.size() * 4u + 16u;

    for (std::size_t i = 1; i < portals.size() && safety < maxSteps; ++i, ++safety) {
      const Flight::Vec3& left = portals[i].left;
      const Flight::Vec3& right = portals[i].right;

      // Update right vertex
      if (detail::TriArea2XY(apex, funnelRight, right) >= 0.0f) {
        if (detail::SamePointXY(apex, funnelRight) || detail::TriArea2XY(apex, funnelLeft, right) < 0.0f) {
          funnelRight = right;
          rightIndex = i;
        } else {
          // Right crossed over left: emit left corner and restart funnel from it.
          if (out.empty() || Flight::Distance(out.back(), funnelLeft) > 8.0f) {
            out.push_back(funnelLeft);
          }
          apex = funnelLeft;
          apexIndex = leftIndex;
          funnelLeft = apex;
          funnelRight = apex;
          leftIndex = apexIndex;
          rightIndex = apexIndex;
          i = apexIndex;
          continue;
        }
      }

      // Update left vertex
      if (detail::TriArea2XY(apex, funnelLeft, left) <= 0.0f) {
        if (detail::SamePointXY(apex, funnelLeft) || detail::TriArea2XY(apex, funnelRight, left) > 0.0f) {
          funnelLeft = left;
          leftIndex = i;
        } else {
          // Left crossed over right: emit right corner and restart funnel from it.
          if (out.empty() || Flight::Distance(out.back(), funnelRight) > 8.0f) {
            out.push_back(funnelRight);
          }
          apex = funnelRight;
          apexIndex = rightIndex;
          funnelLeft = apex;
          funnelRight = apex;
          leftIndex = apexIndex;
          rightIndex = apexIndex;
          i = apexIndex;
          continue;
        }
      }
    }

    if (out.empty() || Flight::Distance(out.back(), goalPos) > 4.0f) {
      out.push_back(goalPos);
    }
    return out;
  }

  // Simplifies a raw waypoint sequence by removing redundant nearly-collinear or closely spaced points.
  inline std::vector<Flight::Vec3> SimplifyWaypoints(
    const std::vector<Flight::Vec3>& rawPoints,
    float                            minSpacing = 70.0f,
    std::size_t                      maxWaypoints = 24)
  {
    if (rawPoints.size() <= 2) {
      return rawPoints;
    }

    std::vector<Flight::Vec3> result;
    result.reserve(std::min(rawPoints.size(), maxWaypoints));
    result.push_back(rawPoints.front());

    for (std::size_t i = 1; i + 1 < rawPoints.size(); ++i) {
      const auto& prev = result.back();
      const auto& curr = rawPoints[i];
      const auto& next = rawPoints[i + 1];

      if (Flight::Distance(prev, curr) < minSpacing) {
        continue;
      }

      const auto d1 = (curr - prev).Normalized();
      const auto d2 = (next - curr).Normalized();
      if (d1 && d2 && d1->Dot(*d2) > 0.965f) {  // < ~15 deg bend -> skip redundant intermediate node
        continue;
      }

      if (result.size() + 1 < maxWaypoints) {
        result.push_back(curr);
      }
    }

    result.push_back(rawPoints.back());
    return result;
  }

  // Bounded A* over a Skyrim-like triangle/portal NavMesh graph.
  // `lookupFn(NavNodeId) -> std::optional<NavTriangleInfo>` is invoked lazily on visited nodes.
  // Outputs portal/shared-edge midpoints so the bird flies dead-center through doorways and corridors.
  // If the exact goal node is unreachable or exceeds `maxExpandedNodes`, falls back to the closest
  // reachable node when it achieves substantial progress (< 80% of initial distance).
  template <class LookupFn>
  inline std::vector<Flight::Vec3> FindNavPath(
    NavNodeId           startNode,
    const Flight::Vec3& startPos,
    NavNodeId           goalNode,
    const Flight::Vec3& goalPos,
    std::uint32_t       maxExpandedNodes,
    LookupFn&&          lookupFn,
    float               funnelWallMargin = 28.0f)
  {
    if (startNode.meshId == 0 || goalNode.meshId == 0 || maxExpandedNodes == 0) {
      return {};
    }
    if (startNode == goalNode) {
      return { goalPos };
    }

    struct OpenEntry
    {
      float     fScore{};
      float     gScore{};
      NavNodeId node{};
    };
    struct CompareOpen
    {
      bool operator()(const OpenEntry& a, const OpenEntry& b) const noexcept
      {
        return a.fScore > b.fScore;
      }
    };
    struct ParentLink
    {
      NavNodeId    parent{};
      Flight::Vec3 portalMidpoint{};
      Flight::Vec3 portalLeft{};
      Flight::Vec3 portalRight{};
      bool         hasParent{ false };
      bool         hasPortalEdge{ false };
    };

    const std::uint64_t startKey = PackNavNodeKey(startNode);
    const std::uint64_t goalKey = PackNavNodeKey(goalNode);
    const float initialDist = Flight::Distance(startPos, goalPos);

    constexpr float kPreferredStepFactor = 0.78f;  // Mirrors Skyrim BSPathing preferredCostFactor
    constexpr float kHeuristicFactor = 0.75f;      // Strictly <= kPreferredStepFactor to keep A* admissible

    std::priority_queue<OpenEntry, std::vector<OpenEntry>, CompareOpen> open;
    std::unordered_map<std::uint64_t, float> bestG;
    std::unordered_map<std::uint64_t, ParentLink> cameFrom;
    bestG.reserve(std::min<std::size_t>(maxExpandedNodes * 2u, 6144u));
    cameFrom.reserve(std::min<std::size_t>(maxExpandedNodes * 2u, 6144u));

    bestG[startKey] = 0.0f;
    cameFrom[startKey] = ParentLink{ {}, startPos, startPos, startPos, false, false };
    open.push(OpenEntry{ initialDist * kHeuristicFactor, 0.0f, startNode });

    std::uint32_t expanded = 0;
    bool found = false;
    std::uint64_t closestKey = startKey;
    float closestDist = initialDist;

    while (!open.empty() && expanded < maxExpandedNodes) {
      const auto current = open.top();
      open.pop();

      const std::uint64_t currKey = PackNavNodeKey(current.node);
      if (const auto gIt = bestG.find(currKey); gIt != bestG.end() && current.gScore > gIt->second + 1.0e-3f) {
        continue;
      }

      if (currKey == goalKey) {
        found = true;
        break;
      }

      ++expanded;
      const auto triInfo = lookupFn(current.node);
      if (!triInfo) {
        continue;
      }

      const auto parentIt = cameFrom.find(currKey);
      const Flight::Vec3 currEntryPos = (parentIt != cameFrom.end() && parentIt->second.hasParent)
                                          ? parentIt->second.portalMidpoint
                                          : triInfo->centroid;

      if (currKey != startKey) {
        const float distHere = Flight::Distance(currEntryPos, goalPos);
        if (distHere < closestDist) {
          closestDist = distHere;
          closestKey = currKey;
        }
      }

      const float costWeight = triInfo->preferred ? kPreferredStepFactor : 1.0f;
      const std::uint8_t count = std::min<std::uint8_t>(triInfo->neighborCount, 3u);
      for (std::uint8_t e = 0; e < count; ++e) {
        const NavNodeId nextNode = triInfo->neighbors[e];
        if (nextNode.meshId == 0) {
          continue;
        }
        const std::uint64_t nextKey = PackNavNodeKey(nextNode);
        const Flight::Vec3 edgeMid = triInfo->edgeMidpoints[e];
        const float stepCost = std::max(1.0f, Flight::Distance(currEntryPos, edgeMid)) * costWeight;
        const float tentativeG = current.gScore + stepCost;

        const auto prevG = bestG.find(nextKey);
        if (prevG != bestG.end() && tentativeG >= prevG->second) {
          continue;
        }

        bestG[nextKey] = tentativeG;
        cameFrom[nextKey] = ParentLink{
          current.node,
          edgeMid,
          triInfo->hasPortals ? triInfo->portalLeft[e] : edgeMid,
          triInfo->hasPortals ? triInfo->portalRight[e] : edgeMid,
          true,
          triInfo->hasPortals
        };
        const float h = Flight::Distance(edgeMid, goalPos) * kHeuristicFactor;
        open.push(OpenEntry{ tentativeG + h, tentativeG, nextNode });
      }
    }

    std::uint64_t endKey = goalKey;
    if (!found) {
      if (closestKey == startKey || closestDist >= initialDist * 0.80f) {
        return {};
      }
      endKey = closestKey;
    }

    std::vector<Flight::Vec3> reversedMidpoints;
    std::vector<NavPortal> reversedPortals;
    bool allHavePortals = true;

    std::uint64_t cursor = endKey;
    std::uint32_t safety = 0;
    while (cursor != startKey && safety < maxExpandedNodes + 4u) {
      const auto it = cameFrom.find(cursor);
      if (it == cameFrom.end() || !it->second.hasParent) {
        break;
      }
      reversedMidpoints.push_back(it->second.portalMidpoint);
      if (it->second.hasPortalEdge) {
        reversedPortals.push_back(NavPortal{ it->second.portalLeft, it->second.portalRight });
      } else {
        allHavePortals = false;
      }
      cursor = PackNavNodeKey(it->second.parent);
      ++safety;
    }

    if (reversedMidpoints.empty()) {
      return found ? std::vector<Flight::Vec3>{ goalPos } : std::vector<Flight::Vec3>{};
    }

    const Flight::Vec3 finalPos = found ? goalPos : reversedMidpoints.front();
    if (allHavePortals && !reversedPortals.empty()) {
      std::reverse(reversedPortals.begin(), reversedPortals.end());
      const auto smoothed = FunnelSmoothCorridor(startPos, finalPos, reversedPortals, funnelWallMargin);
      return SimplifyWaypoints(smoothed, 45.0f, 28u);
    }

    if (found) {
      reversedMidpoints.insert(reversedMidpoints.begin(), goalPos);
    }
    std::reverse(reversedMidpoints.begin(), reversedMidpoints.end());
    return SimplifyWaypoints(reversedMidpoints);
  }

  // ---- Pure-Domain Wall-Aware Patrol Orbit (NavMesh BFS + Open-Semicircle Reversal + Havok Clamp) ----

  struct NavOrbitNode
  {
    Flight::Vec3             centroid{};
    Flight::Vec3             safePoint{};
    bool                     touchesBoundary{ false };
    std::array<NavNodeId, 3> neighbors{};
    std::uint8_t             neighborCount{ 0 };
  };

  struct PatrolOrbitCandidate
  {
    Flight::Vec3 position{};
    bool         touchesBoundary{ false };
  };

  struct AdaptiveOrbitResult
  {
    Flight::Vec3 targetPoint{};
    std::int8_t  orbitDirection{ 1 };
    bool         reversedDirection{ false };
    bool         shiftedCenter{ false };
    bool         constrainedByWall{ false };
  };

  struct HavokOrbitWallProbe
  {
    bool         hit{ false };
    float        fraction{ 1.0f };
    Flight::Vec3 normal{};
  };

  // Bounded BFS over connected NavMesh triangles around the player's current triangle.
  // Because traversal follows only shared edges and valid portals, it never crosses solid walls into adjacent rooms.
  template <class LookupOrbitFn>
  inline std::vector<PatrolOrbitCandidate> CollectReachableNavOrbitArea(
    NavNodeId           startNode,
    const Flight::Vec3& playerPos,
    float               maxRadius,
    std::uint32_t       maxTriangles,
    LookupOrbitFn&&     lookupOrbitFn)
  {
    std::vector<PatrolOrbitCandidate> result;
    if (startNode.meshId == 0 || maxTriangles == 0) {
      return result;
    }

    const float safeRadius = std::isfinite(maxRadius) && maxRadius > 40.0f ? maxRadius : Flight::kDefaultPatrolOrbitRadius;
    const float boundRadius = safeRadius + 160.0f;
    const float boundRadiusSq = boundRadius * boundRadius;
    constexpr float kMaxVerticalBand = 420.0f;

    std::vector<NavNodeId> queue;
    queue.reserve(std::min<std::size_t>(maxTriangles, 128u));
    std::unordered_map<std::uint64_t, bool> visited;
    visited.reserve(std::min<std::size_t>(maxTriangles * 2u, 256u));

    visited.emplace(PackNavNodeKey(startNode), true);
    queue.push_back(startNode);

    std::size_t head = 0;
    while (head < queue.size() && result.size() < maxTriangles) {
      const NavNodeId current = queue[head++];
      const auto node = lookupOrbitFn(current);
      if (!node) {
        continue;
      }

      const float dx = node->centroid.x - playerPos.x;
      const float dy = node->centroid.y - playerPos.y;
      const float dz = node->centroid.z - playerPos.z;
      const float horizSq = dx * dx + dy * dy;
      if (head > 1 && (horizSq > boundRadiusSq || std::abs(dz) > kMaxVerticalBand)) {
        continue;
      }

      result.push_back(PatrolOrbitCandidate{
        .position = node->safePoint,
        .touchesBoundary = node->touchesBoundary
      });

      const std::uint8_t count = std::min<std::uint8_t>(node->neighborCount, 3u);
      for (std::uint8_t e = 0; e < count; ++e) {
        const NavNodeId next = node->neighbors[e];
        if (next.meshId == 0) {
          continue;
        }
        const std::uint64_t nextKey = PackNavNodeKey(next);
        if (visited.emplace(nextKey, true).second) {
          queue.push_back(next);
        }
      }
    }

    return result;
  }

  // Chooses a wall-safe orbit point inside the reachable NavMesh area around the player:
  // 1) Shifts the orbit center away from nearby walls toward the open interior of the room;
  // 2) Keeps the orbit target inside reachable NavMesh triangles (preferring non-boundary triangles);
  // 3) Reverses orbit direction onto the open semicircle when the forward arc is blocked by a wall.
  inline AdaptiveOrbitResult ComputeAdaptiveNavOrbitPoint(
    const Flight::Vec3&                   birdPos,
    const Flight::Vec3&                   playerPos,
    float                                 orbitRadius,
    float                                 orbitHeight,
    std::int8_t                           currentDirection,
    float                                 reverseCooldown,
    std::span<const PatrolOrbitCandidate> reachableArea) noexcept
  {
    const std::int8_t initDir = currentDirection < 0 ? static_cast<std::int8_t>(-1) : static_cast<std::int8_t>(1);
    const float safeRadius =
      std::isfinite(orbitRadius) && orbitRadius > 40.0f ? orbitRadius : Flight::kDefaultPatrolOrbitRadius;
    const float safeHeight =
      std::isfinite(orbitHeight) && orbitHeight >= 0.0f ? orbitHeight : Flight::kDefaultPatrolIndoorHeight;

    if (reachableArea.empty()) {
      return AdaptiveOrbitResult{
        .targetPoint = Flight::ComputePlayerPatrolPoint(
          birdPos, playerPos, true, safeRadius, safeHeight, safeHeight, initDir),
        .orbitDirection = initDir,
        .reversedDirection = false,
        .shiftedCenter = false,
        .constrainedByWall = false
      };
    }

    // 1. Compute weighted centroid of reachable floor area to detect wall asymmetry beside the player.
    float sumX = 0.0f;
    float sumY = 0.0f;
    float sumW = 0.0f;
    const float sampleLimitSq = (safeRadius * 1.15f) * (safeRadius * 1.15f);
    for (const auto& c : reachableArea) {
      const float dx = c.position.x - playerPos.x;
      const float dy = c.position.y - playerPos.y;
      if (dx * dx + dy * dy > sampleLimitSq) {
        continue;
      }
      const float w = c.touchesBoundary ? 0.45f : 1.0f;
      sumX += c.position.x * w;
      sumY += c.position.y * w;
      sumW += w;
    }

    Flight::Vec3 orbitCenter = playerPos;
    bool shiftedCenter = false;
    if (sumW > 1.0e-3f) {
      const float biasX = (sumX / sumW) - playerPos.x;
      const float biasY = (sumY / sumW) - playerPos.y;
      const float biasLen = std::sqrt(biasX * biasX + biasY * biasY);
      if (biasLen > 12.0f) {
        const float maxShift = safeRadius * 0.55f;
        const float shiftLen = std::min(biasLen * 0.65f, maxShift);
        const float scale = shiftLen / biasLen;
        orbitCenter.x += biasX * scale;
        orbitCenter.y += biasY * scale;
        shiftedCenter = shiftLen > 24.0f;
      }
    }

    float maxReachableFromCenter = 0.0f;
    for (const auto& c : reachableArea) {
      const float dx = c.position.x - orbitCenter.x;
      const float dy = c.position.y - orbitCenter.y;
      maxReachableFromCenter = std::max(maxReachableFromCenter, std::sqrt(dx * dx + dy * dy));
    }
    const float effectiveRadius = std::min(
      safeRadius,
      std::max(std::min(safeRadius, 80.0f), maxReachableFromCenter * 0.92f));

    const Flight::Vec3 fromCenter{ birdPos.x - orbitCenter.x, birdPos.y - orbitCenter.y, 0.0f };
    const Flight::Vec3 radial = fromCenter.Normalized().value_or(Flight::Vec3{ 0.0f, 1.0f, 0.0f });
    constexpr float kInvSqrt2 = 0.70710678f;

    struct DirEval
    {
      PatrolOrbitCandidate candidate{};
      float                score{ std::numeric_limits<float>::infinity() };
      float                distToIdeal{ std::numeric_limits<float>::infinity() };
      float                tangentProgress{ -std::numeric_limits<float>::infinity() };
    };

    const auto evalDirection = [&](std::int8_t dirSign) -> DirEval {
      const float rotX = dirSign >= 0
        ? (radial.x - radial.y) * kInvSqrt2
        : (radial.x + radial.y) * kInvSqrt2;
      const float rotY = dirSign >= 0
        ? (radial.x + radial.y) * kInvSqrt2
        : (-radial.x + radial.y) * kInvSqrt2;
      const float idealX = orbitCenter.x + rotX * effectiveRadius;
      const float idealY = orbitCenter.y + rotY * effectiveRadius;

      const float tanX = dirSign >= 0 ? -radial.y : radial.y;
      const float tanY = dirSign >= 0 ? radial.x : -radial.x;

      DirEval best{};
      for (const auto& c : reachableArea) {
        const float dx = c.position.x - idealX;
        const float dy = c.position.y - idealY;
        const float dist = std::sqrt(dx * dx + dy * dy);
        const float wallPenalty = c.touchesBoundary ? 55.0f : 0.0f;
        const float score = dist + wallPenalty;
        if (score < best.score) {
          best.score = score;
          best.distToIdeal = dist;
          best.candidate = c;
          best.tangentProgress = (c.position.x - birdPos.x) * tanX + (c.position.y - birdPos.y) * tanY;
        }
      }
      return best;
    };

    const DirEval primary = evalDirection(initDir);
    const std::int8_t oppDir = static_cast<std::int8_t>(-initDir);
    const DirEval alt = evalDirection(oppDir);

    std::int8_t chosenDir = initDir;
    const DirEval* chosen = &primary;
    bool reversed = false;

    const bool forwardBlocked =
      primary.distToIdeal > std::max(90.0f, effectiveRadius * 0.45f) ||
      primary.tangentProgress < std::max(30.0f, effectiveRadius * 0.15f);
    const bool altClearlyOpen =
      alt.score + 35.0f < primary.score * 0.85f &&
      alt.tangentProgress > primary.tangentProgress + 40.0f;

    if (forwardBlocked && altClearlyOpen && reverseCooldown <= 0.0f) {
      chosenDir = oppDir;
      chosen = &alt;
      reversed = true;
    }

    const float targetZ = std::max(chosen->candidate.position.z + 56.0f, playerPos.z + safeHeight);
    const bool constrained =
      shiftedCenter || reversed || chosen->candidate.touchesBoundary || chosen->distToIdeal > 40.0f;

    return AdaptiveOrbitResult{
      .targetPoint = Flight::Vec3{ chosen->candidate.position.x, chosen->candidate.position.y, targetZ },
      .orbitDirection = chosenDir,
      .reversedDirection = reversed,
      .shiftedCenter = shiftedCenter,
      .constrainedByWall = constrained
    };
  }

  // Applies optional Havok wall pullback, open-semicircle reversal, and ceiling clamping to an orbit point.
  inline AdaptiveOrbitResult ApplyHavokOrbitWallAndCeiling(
    const Flight::Vec3&        anchorPos,
    const Flight::Vec3&        desiredPoint,
    const Flight::Vec3&        altPoint,
    const HavokOrbitWallProbe& wallProbe,
    const HavokOrbitWallProbe& altWallProbe,
    std::optional<float>       ceilingZ,
    float                      floorZ,
    float                      orbitRadius,
    float                      wallMargin,
    float                      ceilingMargin,
    std::int8_t                currentDirection,
    float                      reverseCooldown) noexcept
  {
    const std::int8_t initDir = currentDirection < 0 ? static_cast<std::int8_t>(-1) : static_cast<std::int8_t>(1);
    const float safeMargin = std::clamp(wallMargin, 24.0f, 200.0f);
    const float safeCeilMargin = std::clamp(ceilingMargin, 24.0f, 160.0f);

    struct PullResult
    {
      Flight::Vec3 point{};
      float        safeDist{ 0.0f };
    };

    const auto pullBack = [&](const Flight::Vec3& target, const HavokOrbitWallProbe& probe) -> PullResult {
      const Flight::Vec3 rayVec = target - anchorPos;
      const float rayLen = rayVec.Length();
      if (!probe.hit || rayLen <= 1.0f || !std::isfinite(probe.fraction)) {
        return { target, rayLen };
      }
      const float hitDist = std::clamp(probe.fraction, 0.0f, 1.0f) * rayLen;
      const float safeDist = std::max(0.0f, hitDist - safeMargin);
      Flight::Vec3 clamped = anchorPos + (rayVec / rayLen) * safeDist;
      if (safeDist < 24.0f) {
        const Flight::Vec3 horizNormal{ probe.normal.x, probe.normal.y, 0.0f };
        if (const auto unitN = horizNormal.Normalized()) {
          clamped.x += unitN->x * (safeMargin * 0.35f);
          clamped.y += unitN->y * (safeMargin * 0.35f);
        }
      }
      return { clamped, safeDist };
    };

    AdaptiveOrbitResult out{};
    out.orbitDirection = initDir;

    const PullResult primary = pullBack(desiredPoint, wallProbe);
    out.targetPoint = primary.point;
    out.constrainedByWall = wallProbe.hit;

    const float tightWallThreshold = std::min(std::max(orbitRadius, 80.0f) * 0.45f, 160.0f);
    if (wallProbe.hit && primary.safeDist < tightWallThreshold && reverseCooldown <= 0.0f) {
      const PullResult alt = pullBack(altPoint, altWallProbe);
      if ((!altWallProbe.hit || alt.safeDist > primary.safeDist + 70.0f) &&
          alt.safeDist > primary.safeDist * 1.25f) {
        out.targetPoint = alt.point;
        out.orbitDirection = static_cast<std::int8_t>(-initDir);
        out.reversedDirection = true;
        out.constrainedByWall = true;
      }
    }

    if (ceilingZ && std::isfinite(*ceilingZ)) {
      const float maxZ = *ceilingZ - safeCeilMargin;
      if (out.targetPoint.z > maxZ) {
        out.targetPoint.z = std::max(floorZ + 44.0f, maxZ);
        out.constrainedByWall = true;
      }
    }

    return out;
  }
}
