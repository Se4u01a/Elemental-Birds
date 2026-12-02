module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <queue>
#include <unordered_map>
#include <vector>

export module Firebird.Navigation;
import Firebird.FlightMath;

export namespace Firebird::Navigation
{
  inline constexpr std::size_t kProbeCount = 15;

  struct AvoidanceParams
  {
    bool          enabled{ true };
    float         probeDistance{ 420.0f };
    float         clearanceRadius{ 52.0f };
    float         probeInterval{ 0.05f };
    float         avoidanceTurnBoost{ 1.85f };
    float         minGroundClearance{ 70.0f };  // ~1.0 meter in Skyrim units
    float         diveDistance{ 260.0f };       // terminal strike distance allowed to dive below minGroundClearance
    bool          navmeshEnabled{ true };
    float         navmeshFlightHeight{ 105.0f };
    float         navmeshRepathInterval{ 0.30f };
    std::uint32_t navmeshMaxNodes{ 1536 };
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
    bool                      hasCachedSteer{ false };
    bool                      activelyAvoiding{ false };

    void Reset() noexcept
    {
      navWaypoints.clear();
      navWaypointIndex = 0;
      cachedSteerDir = {};
      probeCooldown = 0.0f;
      repathCooldown = 0.0f;
      commitTimer = 0.0f;
      committedSide = 0;
      hasCachedSteer = false;
      activelyAvoiding = false;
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

  // Enforces minimum altitude above ground/floor (`minGroundClearance`) unless the bird has
  // direct LOS and is already within `diveDistance` to strike and detonate on the target.
  inline Flight::Vec3 ApplyGroundClearance(
    const Flight::Vec3&    desiredDirUnit,
    float                  groundAltitude,
    float                  distToTarget,
    bool                   hasDirectLosToTarget,
    const AvoidanceParams& params,
    bool&                  outEnforced) noexcept
  {
    outEnforced = false;
    if (params.minGroundClearance <= 0.0f || !std::isfinite(groundAltitude)) {
      return desiredDirUnit;
    }

    // Permit diving freely when close enough to strike the visible target.
    if (hasDirectLosToTarget && std::isfinite(distToTarget) && distToTarget <= params.diveDistance) {
      return desiredDirUnit;
    }

    const float minFloor = params.minGroundClearance;
    const float softBand = minFloor * 1.45f;
    if (groundAltitude >= softBand) {
      return desiredDirUnit;
    }

    float minAllowedZ = 0.0f;
    if (groundAltitude < minFloor) {
      const float deficit = std::clamp((minFloor - groundAltitude) / std::max(16.0f, minFloor), 0.0f, 1.0f);
      minAllowedZ = 0.24f + 0.42f * deficit;  // actively climbs back above 1 m
    } else {
      const float bufferRatio = std::clamp((softBand - groundAltitude) / std::max(8.0f, softBand - minFloor), 0.0f, 1.0f);
      minAllowedZ = 0.04f * bufferRatio;      // levels out smoothly before crossing 1 m
    }

    if (desiredDirUnit.z >= minAllowedZ) {
      return desiredDirUnit;
    }

    outEnforced = true;
    const float horizScale = std::sqrt(std::max(0.0f, 1.0f - minAllowedZ * minAllowedZ));
    const Flight::Vec3 horiz{ desiredDirUnit.x, desiredDirUnit.y, 0.0f };
    const Flight::Vec3 unitHoriz = horiz.Normalized().value_or(Flight::Vec3{ 0.0f, 1.0f, 0.0f });
    const Flight::Vec3 lifted{
      unitHoriz.x * horizScale,
      unitHoriz.y * horizScale,
      minAllowedZ
    };
    return lifted.Normalized().value_or(desiredDirUnit);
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
    Flight::Vec3 direction{};
    bool         avoiding{ false };
  };

  // Evaluates 3D Context Steering from probed ray clearances, doorway gaps, wall normals,
  // ground clearance priority, and side-commitment hysteresis to produce an obstacle-free direction.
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
    bool                                        hasDirectLosToTarget = false) noexcept
  {
    const auto basis = BuildSteeringBasis(currentDirUnit);
    const Flight::Vec3 toGoalRaw = goalPoint - currentPos;
    const float distToGoal = toGoalRaw.Length();
    const Flight::Vec3 toGoal = toGoalRaw.Normalized().value_or(basis.forward);
    const float safeProbeDist = std::max(64.0f, probeDistance);
    const bool allowDive = hasDirectLosToTarget && std::isfinite(distToTarget) && distToTarget <= params.diveDistance;

    if (state.commitTimer > 0.0f && deltaSeconds > 0.0f) {
      state.commitTimer = std::max(0.0f, state.commitTimer - deltaSeconds);
      if (state.commitTimer <= 0.0f) {
        state.committedSide = 0;
      }
    }

    const ProbeSample& fwdSample = samples[0];
    const ProbeSample& goalSample = samples[kProbeCount - 1];
    const float fwdClearDist = fwdSample.hit ? (fwdSample.hitFraction * safeProbeDist) : safeProbeDist;
    const float goalClearDist = goalSample.hit ? (goalSample.hitFraction * safeProbeDist) : safeProbeDist;
    const float safeMargin = std::max(24.0f, params.clearanceRadius);

    // If line of sight to the active goal/waypoint is clear and neither the forward path nor direct goal ray
    // is about to clip a close wall, fly directly at the goal (while still respecting ground clearance).
    const float neededClearance = std::min(std::max(0.0f, distToGoal - 32.0f), safeMargin * 2.5f);
    const bool forwardSafe = !fwdSample.hit || fwdClearDist >= neededClearance;
    const bool goalRaySafe = !goalSample.hit || goalClearDist >= std::min(distToGoal, safeMargin * 2.2f);

    if (hasLosToGoal && forwardSafe && goalRaySafe) {
      bool floorEnforced = false;
      const Flight::Vec3 safeDir =
        ApplyGroundClearance(toGoal, groundAltitude, distToTarget, hasDirectLosToTarget, params, floorEnforced);
      state.activelyAvoiding = floorEnforced;
      state.cachedSteerDir = safeDir;
      state.hasCachedSteer = true;
      return { safeDir, floorEnforced };
    }

    // Obstacle detected or LOS blocked: score all 15 candidate rays for clearance, openings, and goal alignment.
    const bool forwardBlocked = fwdSample.hit && fwdSample.hitFraction < 0.80f;
    const bool lowToGround = !allowDive && std::isfinite(groundAltitude) &&
                             params.minGroundClearance > 0.0f &&
                             groundAltitude < params.minGroundClearance * 1.8f;

    float bestScore = -std::numeric_limits<float>::infinity();
    std::size_t bestIndex = 0;

    for (std::size_t i = 0; i < kProbeCount; ++i) {
      const auto& s = samples[i];
      const Flight::Vec3 dir = s.direction.Normalized().value_or(basis.forward);
      const float clearance = s.hit ? std::clamp(s.hitFraction, 0.0f, 1.0f) : 1.0f;
      const float clearDist = clearance * safeProbeDist;

      const float goalAlign = dir.Dot(toGoal);
      const float fwdAlign = dir.Dot(basis.forward);

      // Strong bonus for deep clear openings (doorways/arches/corners) when forward is blocked.
      float openingBonus = 0.0f;
      if (forwardBlocked && clearance > 0.85f) {
        openingBonus = 0.55f;
      }

      // Strong penalty for directions that immediately hit a wall within clearanceRadius.
      float dangerPenalty = 0.0f;
      if (s.hit && clearDist < safeMargin * 2.3f) {
        const float closeness = 1.0f - (clearDist / (safeMargin * 2.3f));
        dangerPenalty = 2.6f * closeness;
      }

      // Slight vertical restraint so the bird prefers flying through doorways/around pillars
      // rather than skyrocketing vertically, plus strong downward penalty when close to ground.
      float verticalPenalty = std::abs(dir.Dot(basis.up)) * 0.14f;
      if (lowToGround && dir.z < -0.05f) {
        verticalPenalty += 1.25f * (-dir.z);
      }

      // Side-commitment hysteresis prevents left-right oscillation in front of symmetric obstacles.
      float sideBonus = 0.0f;
      const float sideProj = dir.Dot(basis.right);
      if (state.commitTimer > 0.0f && state.committedSide != 0) {
        const std::int8_t dirSide = sideProj > 0.12f ? 1 : (sideProj < -0.12f ? -1 : 0);
        if (dirSide == state.committedSide) {
          sideBonus = 0.28f;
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

    // Wall-slide repulsion when very close to a surface right ahead so wingtips clear doorframes/corners.
    if (fwdSample.hit && fwdClearDist < safeMargin * 2.5f) {
      if (const auto normal = fwdSample.hitNormal.Normalized()) {
        const float urgency = std::clamp(1.0f - (fwdClearDist / (safeMargin * 2.5f)), 0.0f, 1.0f);
        const Flight::Vec3 pushed = chosenDir + (*normal) * (0.70f * urgency);
        chosenDir = pushed.Normalized().value_or(chosenDir);
      }
    }

    bool floorEnforced = false;
    chosenDir = ApplyGroundClearance(chosenDir, groundAltitude, distToTarget, hasDirectLosToTarget, params, floorEnforced);

    const float chosenSideProj = chosenDir.Dot(basis.right);
    if (std::abs(chosenSideProj) > 0.22f) {
      state.committedSide = chosenSideProj > 0.0f ? 1 : -1;
      state.commitTimer = 0.55f;
    }

    state.activelyAvoiding = true;
    state.cachedSteerDir = chosenDir;
    state.hasCachedSteer = true;
    return { chosenDir, true };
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

  struct NavTriangleInfo
  {
    Flight::Vec3                centroid{};
    std::array<NavNodeId, 3>    neighbors{};
    std::array<Flight::Vec3, 3> edgeMidpoints{};
    std::uint8_t                neighborCount{ 0 };
  };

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
    LookupFn&&          lookupFn)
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
      bool         hasParent{ false };
    };

    const std::uint64_t startKey = PackNavNodeKey(startNode);
    const std::uint64_t goalKey = PackNavNodeKey(goalNode);
    const float initialDist = Flight::Distance(startPos, goalPos);

    std::priority_queue<OpenEntry, std::vector<OpenEntry>, CompareOpen> open;
    std::unordered_map<std::uint64_t, float> bestG;
    std::unordered_map<std::uint64_t, ParentLink> cameFrom;
    bestG.reserve(std::min<std::size_t>(maxExpandedNodes * 2u, 4096u));
    cameFrom.reserve(std::min<std::size_t>(maxExpandedNodes * 2u, 4096u));

    bestG[startKey] = 0.0f;
    cameFrom[startKey] = ParentLink{ {}, startPos, false };
    open.push(OpenEntry{ initialDist, 0.0f, startNode });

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

      const std::uint8_t count = std::min<std::uint8_t>(triInfo->neighborCount, 3u);
      for (std::uint8_t e = 0; e < count; ++e) {
        const NavNodeId nextNode = triInfo->neighbors[e];
        if (nextNode.meshId == 0) {
          continue;
        }
        const std::uint64_t nextKey = PackNavNodeKey(nextNode);
        const Flight::Vec3 edgeMid = triInfo->edgeMidpoints[e];
        const float stepCost = std::max(1.0f, Flight::Distance(currEntryPos, edgeMid));
        const float tentativeG = current.gScore + stepCost;

        const auto prevG = bestG.find(nextKey);
        if (prevG != bestG.end() && tentativeG >= prevG->second) {
          continue;
        }

        bestG[nextKey] = tentativeG;
        cameFrom[nextKey] = ParentLink{ current.node, edgeMid, true };
        const float h = Flight::Distance(edgeMid, goalPos);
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

    std::vector<Flight::Vec3> reversed;
    if (found) {
      reversed.push_back(goalPos);
    }

    std::uint64_t cursor = endKey;
    std::uint32_t safety = 0;
    while (cursor != startKey && safety < maxExpandedNodes + 4u) {
      const auto it = cameFrom.find(cursor);
      if (it == cameFrom.end() || !it->second.hasParent) {
        break;
      }
      reversed.push_back(it->second.portalMidpoint);
      cursor = PackNavNodeKey(it->second.parent);
      ++safety;
    }

    if (reversed.empty()) {
      return {};
    }

    std::reverse(reversed.begin(), reversed.end());
    return SimplifyWaypoints(reversed);
  }
}
