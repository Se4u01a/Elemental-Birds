module;

#include "PCH.h"
#include <xmmintrin.h>

export module Firebird.ObstacleAvoidance;
import Firebird.FlightMath;
import Firebird.Navigation;

export namespace Firebird::ObstacleAvoidance
{
  struct NavigationResult
  {
    std::optional<Flight::Vec3> steerDirection{};
    bool                        avoiding{ false };
  };

  namespace detail
  {
    struct RayHit
    {
      bool         hit{ false };
      float        fraction{ 1.0f };
      Flight::Vec3 normal{};
    };

    inline bool IsSolidObstacleLayer(RE::COL_LAYER layer) noexcept
    {
      switch (layer) {
        case RE::COL_LAYER::kStatic:
        case RE::COL_LAYER::kAnimStatic:
        case RE::COL_LAYER::kTransparent:
        case RE::COL_LAYER::kTrees:
        case RE::COL_LAYER::kProps:
        case RE::COL_LAYER::kTerrain:
        case RE::COL_LAYER::kTrap:
        case RE::COL_LAYER::kGround:
        case RE::COL_LAYER::kDebrisLarge:
        case RE::COL_LAYER::kTransparentSmall:
        case RE::COL_LAYER::kInvisibleWall:
        case RE::COL_LAYER::kTransparentSmallAnim:
        case RE::COL_LAYER::kStairHelper:
        case RE::COL_LAYER::kCollisionBox:
          return true;
        default:
          return false;
      }
    }

    // Caller must hold a read lock on `world->worldLock`.
    inline RayHit CastWorldRayLocked(
      RE::bhkWorld*            world,
      const Flight::Vec3&      from,
      const Flight::Vec3&      to,
      const RE::TESObjectREFR* ignoreProj,
      const RE::TESObjectREFR* ignoreShooter,
      const RE::TESObjectREFR* ignoreTarget) noexcept
    {
      if (!world) {
        return {};
      }
      const Flight::Vec3 delta = to - from;
      if (!std::isfinite(delta.x) || !std::isfinite(delta.y) || !std::isfinite(delta.z) ||
          delta.LengthSq() <= 1.0f) {
        return {};
      }

      const float scale = RE::bhkWorld::GetWorldScale();
      if (!(scale > 0.0f) || !std::isfinite(scale)) {
        return {};
      }

      RE::bhkPickData pickData{};
      pickData.rayInput.from = RE::hkVector4(from.x * scale, from.y * scale, from.z * scale, 0.0f);
      pickData.rayInput.to = RE::hkVector4(to.x * scale, to.y * scale, to.z * scale, 0.0f);
      pickData.ray = RE::hkVector4(delta.x * scale, delta.y * scale, delta.z * scale, 0.0f);
      pickData.rayInput.enableShapeCollectionFilter = false;
      pickData.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kLOS);

      if (!world->PickObject(pickData) || pickData.pickFailed || !pickData.rayOutput.HasHit()) {
        return {};
      }

      const float frac = pickData.rayOutput.hitFraction;
      if (!std::isfinite(frac) || frac < 0.0f || frac >= 1.0f) {
        return {};
      }

      const auto* collidable = pickData.rayOutput.rootCollidable;
      if (!collidable) {
        return {};
      }

      if (!IsSolidObstacleLayer(collidable->GetCollisionLayer())) {
        return {};
      }

      if (const auto* hitRef = RE::TESHavokUtilities::FindCollidableRef(*collidable)) {
        if (hitRef == ignoreProj || hitRef == ignoreShooter || hitRef == ignoreTarget) {
          return {};
        }
        // Ignore living/dead actors so bystanders do not look like solid walls.
        if (hitRef->As<RE::Actor>() != nullptr) {
          return {};
        }
      }

      alignas(16) float normalBuf[4]{};
      _mm_store_ps(normalBuf, pickData.rayOutput.normal.quad);
      return RayHit{
        .hit = true,
        .fraction = frac,
        .normal = Flight::Vec3{ normalBuf[0], normalBuf[1], normalBuf[2] }
      };
    }

    inline bool IsClosedDoorTriangle(const RE::BSNavmesh& mesh, std::uint16_t triIndex) noexcept
    {
      for (const auto& closed : mesh.closedDoors) {
        if (closed.triangleIndex == triIndex) {
          return true;
        }
      }
      return false;
    }

    inline float Cross2D(
      float ax, float ay,
      float bx, float by,
      float px, float py) noexcept
    {
      return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    }

    inline bool PointInTriangleXY(
      const Flight::Vec3& p,
      const RE::NiPoint3& a,
      const RE::NiPoint3& b,
      const RE::NiPoint3& c) noexcept
    {
      const float d1 = Cross2D(a.x, a.y, b.x, b.y, p.x, p.y);
      const float d2 = Cross2D(b.x, b.y, c.x, c.y, p.x, p.y);
      const float d3 = Cross2D(c.x, c.y, a.x, a.y, p.x, p.y);
      const bool hasNeg = (d1 < -1.0f) || (d2 < -1.0f) || (d3 < -1.0f);
      const bool hasPos = (d1 > 1.0f) || (d2 > 1.0f) || (d3 > 1.0f);
      return !(hasNeg && hasPos);
    }

    inline std::optional<Navigation::NavNodeId> FindNearestNavNode(
      const RE::TESObjectCELL* cell,
      const Flight::Vec3&      pos) noexcept
    {
      if (!cell) {
        return std::nullopt;
      }
      const auto* navArray = cell->GetRuntimeData().navMeshes;
      if (!navArray || navArray->navMeshes.empty()) {
        return std::nullopt;
      }

      constexpr float kMaxSearchDist = 1800.0f;
      float bestScore = std::numeric_limits<float>::infinity();
      std::optional<Navigation::NavNodeId> bestNode;

      for (const auto& navPtr : navArray->navMeshes) {
        const auto* nav = navPtr.get();
        if (!nav || nav->IsDeleted()) {
          continue;
        }
        const std::uint32_t meshId = nav->GetFormID();
        if (meshId == 0) {
          continue;
        }
        const std::uint32_t vertCount = nav->vertices.size();
        const std::uint32_t triCount = nav->triangles.size();
        if (vertCount < 3 || triCount == 0 || triCount > 0xFFFEu) {
          continue;
        }

        for (std::uint32_t idx = 0; idx < triCount; ++idx) {
          const auto& tri = nav->triangles[idx];
          if (tri.triangleFlags.any(RE::BSNavmeshTriangle::TriangleFlag::kDeleted)) {
            continue;
          }
          const std::uint16_t i0 = tri.vertices[0];
          const std::uint16_t i1 = tri.vertices[1];
          const std::uint16_t i2 = tri.vertices[2];
          if (i0 >= vertCount || i1 >= vertCount || i2 >= vertCount) {
            continue;
          }
          const auto triIndex = static_cast<std::uint16_t>(idx);
          if (IsClosedDoorTriangle(*nav, triIndex)) {
            continue;
          }

          const auto& v0 = nav->vertices[i0].location;
          const auto& v1 = nav->vertices[i1].location;
          const auto& v2 = nav->vertices[i2].location;
          const Flight::Vec3 centroid{
            (v0.x + v1.x + v2.x) * (1.0f / 3.0f),
            (v0.y + v1.y + v2.y) * (1.0f / 3.0f),
            (v0.z + v1.z + v2.z) * (1.0f / 3.0f)
          };

          const float dx = pos.x - centroid.x;
          const float dy = pos.y - centroid.y;
          const float dz = pos.z - centroid.z;
          const float distSq = dx * dx + dy * dy + dz * dz;
          if (distSq > kMaxSearchDist * kMaxSearchDist) {
            continue;
          }

          float score{};
          if (PointInTriangleXY(pos, v0, v1, v2) && dz >= -140.0f && dz <= 520.0f) {
            // Directly above (or slightly below) this walkable triangle.
            score = std::abs(dz) * 0.5f;
          } else {
            const float horizSq = dx * dx + dy * dy;
            const float vertPenaltySq = dz * dz * 2.25f;
            score = 10000.0f + std::sqrt(horizSq + vertPenaltySq);
          }

          if (score < bestScore) {
            bestScore = score;
            bestNode = Navigation::NavNodeId{ meshId, triIndex };
          }
        }
      }

      return bestNode;
    }

    inline std::vector<Flight::Vec3> BuildNavWaypoints(
      const RE::TESObjectCELL*         birdCell,
      const RE::TESObjectCELL*         targetCell,
      const Flight::Vec3&              birdPos,
      const Flight::Vec3&              rawAimPoint,
      const Navigation::AvoidanceParams& params,
      RE::bhkWorld*                    world,
      const RE::TESObjectREFR*         ignoreProj,
      const RE::TESObjectREFR*         ignoreShooter,
      const RE::TESObjectREFR*         ignoreTarget)
    {
      const auto startNode = FindNearestNavNode(birdCell, birdPos);
      if (!startNode) {
        return {};
      }
      const auto goalNode = FindNearestNavNode(targetCell ? targetCell : birdCell, rawAimPoint);
      if (!goalNode) {
        return {};
      }

      std::unordered_map<std::uint32_t, const RE::NavMesh*> meshCache;
      const auto resolveMesh = [&](std::uint32_t meshId) -> const RE::NavMesh* {
        if (const auto it = meshCache.find(meshId); it != meshCache.end()) {
          return it->second;
        }
        const auto* form = RE::TESForm::LookupByID<RE::NavMesh>(meshId);
        if (form && form->IsDeleted()) {
          form = nullptr;
        }
        meshCache.emplace(meshId, form);
        return form;
      };

      auto lookupTri = [&](Navigation::NavNodeId id) -> std::optional<Navigation::NavTriangleInfo> {
        const auto* nav = resolveMesh(id.meshId);
        if (!nav || id.triIndex >= nav->triangles.size()) {
          return std::nullopt;
        }
        const auto& tri = nav->triangles[id.triIndex];
        if (tri.triangleFlags.any(RE::BSNavmeshTriangle::TriangleFlag::kDeleted)) {
          return std::nullopt;
        }
        const std::uint32_t vertCount = nav->vertices.size();
        const std::uint16_t vIdx[3]{ tri.vertices[0], tri.vertices[1], tri.vertices[2] };
        if (vIdx[0] >= vertCount || vIdx[1] >= vertCount || vIdx[2] >= vertCount) {
          return std::nullopt;
        }

        const auto toVec = [](const RE::NiPoint3& p) noexcept {
          return Flight::Vec3{ p.x, p.y, p.z };
        };
        const Flight::Vec3 v[3]{
          toVec(nav->vertices[vIdx[0]].location),
          toVec(nav->vertices[vIdx[1]].location),
          toVec(nav->vertices[vIdx[2]].location)
        };

        Navigation::NavTriangleInfo info{};
        info.centroid = (v[0] + v[1] + v[2]) * (1.0f / 3.0f);

        static constexpr std::array<RE::BSNavmeshTriangle::TriangleFlag, 3> kEdgeLinkFlags{
          RE::BSNavmeshTriangle::TriangleFlag::kEdge0_Link,
          RE::BSNavmeshTriangle::TriangleFlag::kEdge1_Link,
          RE::BSNavmeshTriangle::TriangleFlag::kEdge2_Link
        };

        for (std::uint8_t e = 0; e < 3; ++e) {
          const Flight::Vec3 edgeMid = (v[e] + v[(e + 1) % 3]) * 0.5f;
          if (tri.triangleFlags.any(kEdgeLinkFlags[e])) {
            const std::uint16_t extraIdx = tri.triangles[e];
            if (extraIdx < nav->extraEdgeInfo.size()) {
              const auto& extra = nav->extraEdgeInfo[extraIdx];
              const auto edgeType = static_cast<RE::EDGE_EXTRA_INFO_TYPE>(extra.type.underlying());
              const bool isPortal =
                edgeType == RE::EDGE_EXTRA_INFO_TYPE::kPortal ||
                edgeType == RE::EDGE_EXTRA_INFO_TYPE::kEnableDisablePortal;
              if (isPortal && extra.portal.otherMeshID != 0 && extra.portal.triangle != 0xFFFFu) {
                info.neighbors[info.neighborCount] = Navigation::NavNodeId{
                  extra.portal.otherMeshID,
                  extra.portal.triangle
                };
                info.edgeMidpoints[info.neighborCount] = edgeMid;
                ++info.neighborCount;
              }
            }
          } else {
            const std::uint16_t nbTri = tri.triangles[e];
            if (nbTri != 0xFFFFu && nbTri < nav->triangles.size()) {
              const auto& nb = nav->triangles[nbTri];
              if (!nb.triangleFlags.any(RE::BSNavmeshTriangle::TriangleFlag::kDeleted) &&
                  !IsClosedDoorTriangle(*nav, nbTri)) {
                info.neighbors[info.neighborCount] = Navigation::NavNodeId{ id.meshId, nbTri };
                info.edgeMidpoints[info.neighborCount] = edgeMid;
                ++info.neighborCount;
              }
            }
          }
        }

        return info;
      };

      auto waypoints = Navigation::FindNavPath(
        *startNode,
        birdPos,
        *goalNode,
        rawAimPoint,
        params.navmeshMaxNodes,
        lookupTri);

      if (waypoints.size() <= 1) {
        return waypoints;
      }

      // Lift intermediate floor-level portal midpoints to flight altitude, clamping under ceilings/door lintels.
      const float desiredLift = params.navmeshFlightHeight;
      const float headClearance = std::max(28.0f, params.clearanceRadius * 0.75f);
      if (world) {
        RE::BSReadLockGuard lock{ world->worldLock };
        for (std::size_t i = 0; i + 1 < waypoints.size(); ++i) {
          auto& wp = waypoints[i];
          const float floorZ = wp.z;
          const Flight::Vec3 rayStart{ wp.x, wp.y, floorZ + 24.0f };
          const Flight::Vec3 rayEnd{ wp.x, wp.y, floorZ + desiredLift + headClearance };
          const auto ceilHit = CastWorldRayLocked(world, rayStart, rayEnd, ignoreProj, ignoreShooter, ignoreTarget);
          if (ceilHit.hit) {
            const float ceilZ = rayStart.z + (rayEnd.z - rayStart.z) * ceilHit.fraction;
            wp.z = std::clamp(ceilZ - headClearance, floorZ + 36.0f, floorZ + desiredLift);
          } else {
            wp.z = floorZ + desiredLift;
          }
        }
      } else {
        for (std::size_t i = 0; i + 1 < waypoints.size(); ++i) {
          waypoints[i].z += desiredLift;
        }
      }

      return waypoints;
    }
  }  // namespace detail

  // Evaluates two-layer obstacle avoidance for a single homing Firebird projectile.
  // Must run strictly on the main thread from FrameUpdate (outside Havok physics step).
  inline NavigationResult UpdateBirdNavigation(
    RE::Projectile*                    projectile,
    RE::Actor*                         shooter,
    RE::Actor*                         target,
    const Flight::Vec3&                birdPos,
    const Flight::Vec3&                birdDirUnit,
    float                              birdSpeed,
    const Flight::Vec3&                rawAimPoint,
    const Navigation::AvoidanceParams& params,
    Navigation::AvoidanceState&        state,
    float                              deltaSeconds)
  {
    if (!params.enabled || !projectile || !target) {
      return {};
    }

    auto* birdCell = projectile->GetParentCell();
    if (!birdCell) {
      return {};
    }
    auto* world = birdCell->GetbhkWorld();
    if (!world) {
      return {};
    }

    const float dt = (deltaSeconds > 0.0f && std::isfinite(deltaSeconds)) ? deltaSeconds : 0.0f;
    if (state.probeCooldown > 0.0f) {
      state.probeCooldown = std::max(0.0f, state.probeCooldown - dt);
    }
    if (state.repathCooldown > 0.0f) {
      state.repathCooldown = std::max(0.0f, state.repathCooldown - dt);
    }

    // Always advance active waypoint smoothly even between probe ticks.
    auto activeWaypoint = Navigation::AdvanceWaypoint(birdPos, state, 115.0f);

    if (state.probeCooldown > 0.0f && state.hasCachedSteer) {
      if (state.activelyAvoiding) {
        return { state.cachedSteerDir, true };
      }
      if (activeWaypoint) {
        const auto toWp = (*activeWaypoint - birdPos).Normalized();
        if (toWp) {
          return { *toWp, false };
        }
      }
      return { std::nullopt, false };
    }

    state.probeCooldown = params.probeInterval;

    // 1. Check direct line of sight from bird to target.
    bool hasDirectLos = true;
    const float distToTarget = Flight::Distance(birdPos, rawAimPoint);
    if (distToTarget > 48.0f) {
      RE::BSReadLockGuard lock{ world->worldLock };
      const auto losHit = detail::CastWorldRayLocked(world, birdPos, rawAimPoint, projectile, shooter, target);
      hasDirectLos = !losHit.hit || losHit.fraction >= 0.96f;
    }

    // Clear NavMesh path immediately once target is back in direct sight;
    // at point-blank terminal range with clear LOS, dive straight into impact.
    if (hasDirectLos) {
      state.ClearPath();
      activeWaypoint.reset();
      if (distToTarget < 120.0f) {
        state.activelyAvoiding = false;
        state.hasCachedSteer = false;
        return { std::nullopt, false };
      }
    } else if (params.navmeshEnabled && state.repathCooldown <= 0.0f) {
      // 2. Target is behind a wall/corner: compute/refresh BSNavmesh A* corridor path.
      state.repathCooldown = params.navmeshRepathInterval;
      auto* targetCell = target->GetParentCell();
      auto path = detail::BuildNavWaypoints(
        birdCell,
        targetCell,
        birdPos,
        rawAimPoint,
        params,
        world,
        projectile,
        shooter,
        target);
      if (!path.empty()) {
        state.navWaypoints = std::move(path);
        state.navWaypointIndex = 0;
        activeWaypoint = Navigation::AdvanceWaypoint(birdPos, state, 115.0f);
      }
    }

    const Flight::Vec3 goalPoint = activeWaypoint.value_or(rawAimPoint);
    const Flight::Vec3 goalDir = (goalPoint - birdPos).Normalized().value_or(birdDirUnit);

    // 3. Layer 1: Cast 13-ray 3D feeler fan under a single Havok read lock.
    const float dynamicLookAhead = std::clamp(
      std::max(params.probeDistance, birdSpeed * 0.42f),
      params.probeDistance,
      std::max(params.probeDistance, 900.0f));
    const auto probeDirs = Navigation::BuildProbeDirections(birdDirUnit, goalDir);
    std::array<Navigation::ProbeSample, Navigation::kProbeCount> samples{};
    {
      RE::BSReadLockGuard lock{ world->worldLock };
      for (std::size_t i = 0; i < Navigation::kProbeCount; ++i) {
        const Flight::Vec3 rayEnd = birdPos + probeDirs[i] * dynamicLookAhead;
        const auto hit = detail::CastWorldRayLocked(world, birdPos, rayEnd, projectile, shooter, target);
        samples[i] = Navigation::ProbeSample{
          .direction = probeDirs[i],
          .hitFraction = hit.hit ? hit.fraction : 1.0f,
          .hitNormal = hit.normal,
          .hit = hit.hit
        };
      }
    }

    const auto steering = Navigation::EvaluateContextSteering(
      birdPos,
      birdDirUnit,
      goalPoint,
      hasDirectLos,
      dynamicLookAhead,
      samples,
      params,
      state,
      params.probeInterval);

    if (steering.avoiding) {
      return { steering.direction, true };
    }
    if (activeWaypoint) {
      return { steering.direction, false };
    }
    return { std::nullopt, false };
  }
}
