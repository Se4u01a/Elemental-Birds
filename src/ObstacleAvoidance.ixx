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
    bool                        urgentGroundPullUp{ false };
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
    // Steps past non-solid/trigger/actor hits (up to 3 segments) so a bystander or trigger box
    // never hides a solid wall behind it.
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
      const Flight::Vec3 totalDelta = to - from;
      const float totalLen = totalDelta.Length();
      if (!std::isfinite(totalLen) || totalLen <= 1.0f) {
        return {};
      }

      const float scale = RE::bhkWorld::GetWorldScale();
      if (!(scale > 0.0f) || !std::isfinite(scale)) {
        return {};
      }

      const Flight::Vec3 unitDir = totalDelta / totalLen;
      constexpr int kMaxRaySegments = 3;
      constexpr float kSkipStep = 16.0f;

      float traveled = 0.0f;
      Flight::Vec3 curFrom = from;

      for (int seg = 0; seg < kMaxRaySegments; ++seg) {
        const float remainingLen = totalLen - traveled;
        if (remainingLen <= 2.0f) {
          return {};
        }
        const Flight::Vec3 segDelta = to - curFrom;

        RE::bhkPickData pickData{};
        pickData.rayInput.from = RE::hkVector4(curFrom.x * scale, curFrom.y * scale, curFrom.z * scale, 0.0f);
        pickData.rayInput.to = RE::hkVector4(to.x * scale, to.y * scale, to.z * scale, 0.0f);
        pickData.ray = RE::hkVector4(segDelta.x * scale, segDelta.y * scale, segDelta.z * scale, 0.0f);
        pickData.rayInput.enableShapeCollectionFilter = false;
        pickData.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kLOS);

        if (!world->PickObject(pickData) || pickData.pickFailed || !pickData.rayOutput.HasHit()) {
          return {};
        }

        const float subFrac = pickData.rayOutput.hitFraction;
        if (!std::isfinite(subFrac) || subFrac < 0.0f || subFrac >= 1.0f) {
          return {};
        }

        const float hitDist = traveled + subFrac * remainingLen;
        const float combinedFrac = std::clamp(hitDist / totalLen, 0.0f, 1.0f);

        bool ignoreHit = false;
        const auto* collidable = pickData.rayOutput.rootCollidable;
        if (!collidable || !IsSolidObstacleLayer(collidable->GetCollisionLayer())) {
          ignoreHit = true;
        } else if (const auto* hitRef = RE::TESHavokUtilities::FindCollidableRef(*collidable)) {
          if (hitRef == ignoreProj || hitRef == ignoreShooter || hitRef == ignoreTarget ||
              hitRef->As<RE::Actor>() != nullptr) {
            ignoreHit = true;
          }
        }

        if (!ignoreHit) {
          alignas(16) float normalBuf[4]{};
          _mm_store_ps(normalBuf, pickData.rayOutput.normal.quad);
          return RayHit{
            .hit = true,
            .fraction = combinedFrac,
            .normal = Flight::Vec3{ normalBuf[0], normalBuf[1], normalBuf[2] }
          };
        }

        traveled = hitDist + kSkipStep;
        if (traveled + 4.0f >= totalLen) {
          return {};
        }
        curFrom = from + unitDir * traveled;
      }

      return {};
    }

    // Caller must hold a read lock on `world->worldLock`.
    // Probes directly beneath the bird and optionally one look-ahead point along horizontal heading so
    // rising slopes are skimmed smoothly without ever pulling the bird downward over cliffs or valleys.
    inline float ProbeGroundAltitudeLocked(
      RE::bhkWorld*            world,
      const Flight::Vec3&      birdPos,
      float                    maxProbeDepth,
      const RE::TESObjectREFR* ignoreProj,
      const RE::TESObjectREFR* ignoreShooter,
      const RE::TESObjectREFR* ignoreTarget,
      const Flight::Vec3&      birdDirUnit = { 0.0f, 0.0f, 0.0f },
      float                    birdSpeed = 0.0f) noexcept
    {
      if (!world || !(maxProbeDepth > 4.0f)) {
        return std::numeric_limits<float>::infinity();
      }
      const Flight::Vec3 rayEnd{ birdPos.x, birdPos.y, birdPos.z - maxProbeDepth };
      const auto hit = CastWorldRayLocked(world, birdPos, rayEnd, ignoreProj, ignoreShooter, ignoreTarget);
      float bestAlt = hit.hit ? (hit.fraction * maxProbeDepth) : std::numeric_limits<float>::infinity();

      const Flight::Vec3 horiz{ birdDirUnit.x, birdDirUnit.y, 0.0f };
      if (const auto unitHoriz = horiz.Normalized(); unitHoriz && birdSpeed > 120.0f) {
        const float lookAhead = std::clamp(birdSpeed * 0.14f, 90.0f, 195.0f);
        const Flight::Vec3 aheadPos{
          birdPos.x + unitHoriz->x * lookAhead,
          birdPos.y + unitHoriz->y * lookAhead,
          birdPos.z
        };
        const auto fwdCheck = CastWorldRayLocked(world, birdPos, aheadPos, ignoreProj, ignoreShooter, ignoreTarget);
        if (!fwdCheck.hit) {
          const Flight::Vec3 aheadEnd{ aheadPos.x, aheadPos.y, aheadPos.z - maxProbeDepth };
          const auto aheadHit = CastWorldRayLocked(world, aheadPos, aheadEnd, ignoreProj, ignoreShooter, ignoreTarget);
          if (aheadHit.hit) {
            bestAlt = std::min(bestAlt, aheadHit.fraction * maxProbeDepth);
          }
        } else if (fwdCheck.normal.z > 0.35f) {
          // Rising ground/hill directly ahead: treat approaching slope as low ground clearance so the bird skims up it.
          const float slopeAlt = fwdCheck.fraction * lookAhead * 0.45f;
          bestAlt = std::min(bestAlt, slopeAlt);
        }
      }

      return bestAlt;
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

      constexpr float kMaxSearchDist = 2000.0f;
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
          if (PointInTriangleXY(pos, v0, v1, v2) && dz >= -140.0f && dz <= 560.0f) {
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

    // Clairvoyance-style native BSPathing spatial-grid triangle lookup (SE/AE) with
    // safe fallback to FindNearestNavNode (for VR or high-altitude aerial positions).
    inline std::optional<Navigation::NavNodeId> ResolveNavNodeClairvoyance(
      const RE::TESObjectCELL* cell,
      const Flight::Vec3&      pos) noexcept
    {
      if (!cell) {
        return std::nullopt;
      }

      if (!REL::Module::IsVR()) {
        if (auto* pathing = RE::Pathing::GetSingleton()) {
          const RE::NiPoint3 niPos{ pos.x, pos.y, pos.z };
          RE::BSTSmartPointer<RE::BSPathingCell> pathCell{};
          auto* mutableCell = const_cast<RE::TESObjectCELL*>(cell);
          auto* worldSpace = cell->GetRuntimeData().worldSpace;
          if (pathing->GetPathingCell(niPos, mutableCell, worldSpace, pathCell) && pathCell) {
            RE::BSPathingLocation loc(niPos, pathCell);
            if (loc.ResolveToClosestNavmeshAndTriangle(pathing->defaultTriangleFilter)) {
              RE::BSTSmartPointer<RE::BSNavmesh> nav{};
              std::uint16_t triIndex = 0xFFFFu;
              if (loc.GetNavMeshAndTriangle(nav, triIndex) && nav) {
                const std::uint32_t meshId = nav->QNavmeshID();
                if (meshId != 0 && triIndex < nav->triangles.size()) {
                  const auto& tri = nav->triangles[triIndex];
                  if (!tri.triangleFlags.any(RE::BSNavmeshTriangle::TriangleFlag::kDeleted) &&
                      !IsClosedDoorTriangle(*nav, triIndex)) {
                    return Navigation::NavNodeId{ meshId, triIndex };
                  }
                }
              }
            }
          }
        }
      }

      return FindNearestNavNode(cell, pos);
    }

    inline std::vector<Flight::Vec3> BuildNavWaypoints(
      const RE::TESObjectCELL*           birdCell,
      const RE::TESObjectCELL*           targetCell,
      const Flight::Vec3&                birdPos,
      const Flight::Vec3&                targetFeetPos,
      const Flight::Vec3&                rawAimPoint,
      const Navigation::AvoidanceParams& params,
      RE::bhkWorld*                      world,
      const RE::TESObjectREFR*           ignoreProj,
      const RE::TESObjectREFR*           ignoreShooter,
      const RE::TESObjectREFR*           ignoreTarget)
    {
      const auto startNode = ResolveNavNodeClairvoyance(birdCell, birdPos);
      if (!startNode) {
        return {};
      }
      const auto* resolvedTargetCell = targetCell ? targetCell : birdCell;
      auto goalNode = ResolveNavNodeClairvoyance(resolvedTargetCell, targetFeetPos);
      if (!goalNode) {
        goalNode = ResolveNavNodeClairvoyance(resolvedTargetCell, rawAimPoint);
      }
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
        info.preferred = tri.triangleFlags.any(RE::BSNavmeshTriangle::TriangleFlag::kPreferred);
        info.hasPortals = true;

        static constexpr std::array<RE::BSNavmeshTriangle::TriangleFlag, 3> kEdgeLinkFlags{
          RE::BSNavmeshTriangle::TriangleFlag::kEdge0_Link,
          RE::BSNavmeshTriangle::TriangleFlag::kEdge1_Link,
          RE::BSNavmeshTriangle::TriangleFlag::kEdge2_Link
        };

        for (std::uint8_t e = 0; e < 3; ++e) {
          const Flight::Vec3& edgeA = v[e];
          const Flight::Vec3& edgeB = v[(e + 1) % 3];
          const Flight::Vec3 edgeMid = (edgeA + edgeB) * 0.5f;
          if (tri.triangleFlags.any(kEdgeLinkFlags[e])) {
            const std::uint16_t extraIdx = tri.triangles[e];
            if (extraIdx < nav->extraEdgeInfo.size()) {
              const auto& extra = nav->extraEdgeInfo[extraIdx];
              const auto edgeType = static_cast<RE::EDGE_EXTRA_INFO_TYPE>(extra.type.underlying());
              const bool isPortal =
                edgeType == RE::EDGE_EXTRA_INFO_TYPE::kPortal ||
                edgeType == RE::EDGE_EXTRA_INFO_TYPE::kEnableDisablePortal;
              if (isPortal && extra.portal.otherMeshID != 0 && extra.portal.triangle != 0xFFFFu) {
                const std::uint8_t slot = info.neighborCount;
                info.neighbors[slot] = Navigation::NavNodeId{
                  extra.portal.otherMeshID,
                  extra.portal.triangle
                };
                info.edgeMidpoints[slot] = edgeMid;
                info.portalLeft[slot] = edgeA;
                info.portalRight[slot] = edgeB;
                ++info.neighborCount;
              }
            }
          } else {
            const std::uint16_t nbTri = tri.triangles[e];
            if (nbTri != 0xFFFFu && nbTri < nav->triangles.size()) {
              const auto& nb = nav->triangles[nbTri];
              if (!nb.triangleFlags.any(RE::BSNavmeshTriangle::TriangleFlag::kDeleted) &&
                  !IsClosedDoorTriangle(*nav, nbTri)) {
                const std::uint8_t slot = info.neighborCount;
                info.neighbors[slot] = Navigation::NavNodeId{ id.meshId, nbTri };
                info.edgeMidpoints[slot] = edgeMid;
                info.portalLeft[slot] = edgeA;
                info.portalRight[slot] = edgeB;
                ++info.neighborCount;
              }
            }
          }
        }

        return info;
      };

      const std::uint32_t effectiveMaxNodes = params.navmeshMaxNodes;
      const float funnelMargin = std::clamp(params.clearanceRadius * 0.55f, 18.0f, 44.0f);

      auto waypoints = Navigation::FindNavPath(
        *startNode,
        birdPos,
        *goalNode,
        rawAimPoint,
        effectiveMaxNodes,
        lookupTri,
        funnelMargin);

      if (waypoints.size() <= 1) {
        return waypoints;
      }

      // Lift intermediate floor-level funnel waypoints to at least `minGroundClearance + 20`,
      // clamping cleanly beneath ceilings and door lintels.
      const float desiredLift = std::max(params.navmeshFlightHeight, params.minGroundClearance + 20.0f);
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

    inline std::vector<Navigation::PatrolOrbitCandidate> CollectNavOrbitCandidates(
      const RE::TESObjectCELL* casterCell,
      const Flight::Vec3&      playerPos,
      float                    orbitRadius)
    {
      const auto startNode = ResolveNavNodeClairvoyance(casterCell, playerPos);
      if (!startNode) {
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

      auto lookupOrbitTri = [&](Navigation::NavNodeId id) -> std::optional<Navigation::NavOrbitNode> {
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

        Navigation::NavOrbitNode node{};
        node.centroid = (v[0] + v[1] + v[2]) * (1.0f / 3.0f);
        node.safePoint = node.centroid;

        static constexpr std::array<RE::BSNavmeshTriangle::TriangleFlag, 3> kEdgeLinkFlags{
          RE::BSNavmeshTriangle::TriangleFlag::kEdge0_Link,
          RE::BSNavmeshTriangle::TriangleFlag::kEdge1_Link,
          RE::BSNavmeshTriangle::TriangleFlag::kEdge2_Link
        };

        std::uint8_t boundaryCount = 0;
        std::uint8_t lastBoundaryEdge = 0;
        std::uint8_t lastOpenEdge = 0;

        for (std::uint8_t e = 0; e < 3; ++e) {
          bool edgeOpen = false;
          if (tri.triangleFlags.any(kEdgeLinkFlags[e])) {
            const std::uint16_t extraIdx = tri.triangles[e];
            if (extraIdx < nav->extraEdgeInfo.size()) {
              const auto& extra = nav->extraEdgeInfo[extraIdx];
              const auto edgeType = static_cast<RE::EDGE_EXTRA_INFO_TYPE>(extra.type.underlying());
              const bool isPortal =
                edgeType == RE::EDGE_EXTRA_INFO_TYPE::kPortal ||
                edgeType == RE::EDGE_EXTRA_INFO_TYPE::kEnableDisablePortal;
              if (isPortal && extra.portal.otherMeshID != 0 && extra.portal.triangle != 0xFFFFu) {
                node.neighbors[node.neighborCount++] = Navigation::NavNodeId{
                  extra.portal.otherMeshID,
                  extra.portal.triangle
                };
                edgeOpen = true;
              }
            }
          } else {
            const std::uint16_t nbTri = tri.triangles[e];
            if (nbTri != 0xFFFFu && nbTri < nav->triangles.size()) {
              const auto& nb = nav->triangles[nbTri];
              if (!nb.triangleFlags.any(RE::BSNavmeshTriangle::TriangleFlag::kDeleted) &&
                  !IsClosedDoorTriangle(*nav, nbTri)) {
                node.neighbors[node.neighborCount++] = Navigation::NavNodeId{ id.meshId, nbTri };
                edgeOpen = true;
              }
            }
          }

          if (edgeOpen) {
            lastOpenEdge = e;
          } else {
            ++boundaryCount;
            lastBoundaryEdge = e;
          }
        }

        node.touchesBoundary = boundaryCount > 0;
        // Pull the orbit anchor slightly inside the triangle away from solid wall boundary edges.
        if (boundaryCount == 1) {
          const Flight::Vec3& oppositeVertex = v[(lastBoundaryEdge + 2) % 3];
          node.safePoint = node.centroid + (oppositeVertex - node.centroid) * 0.35f;
        } else if (boundaryCount == 2) {
          const Flight::Vec3 openMid = (v[lastOpenEdge] + v[(lastOpenEdge + 1) % 3]) * 0.5f;
          node.safePoint = node.centroid + (openMid - node.centroid) * 0.30f;
        }
        return node;
      };

      return Navigation::CollectReachableNavOrbitArea(
        *startNode,
        playerPos,
        orbitRadius,
        96u,
        lookupOrbitTri);
    }
  }  // namespace detail

  // P2-03: Checks whether `from` has an unobstructed direct path to `to` without crossing solid walls.
  // Respects pure NavMesh mode (`!params.havokEnabled && params.navmeshEnabled`) by avoiding Havok raycasts.
  inline bool CanReachDirectly(
    RE::Projectile*                    projectile,
    RE::Actor*                         shooter,
    RE::Actor*                         target,
    const Flight::Vec3&                from,
    const Flight::Vec3&                to,
    const Flight::Vec3&                targetFeetPos,
    const Navigation::AvoidanceParams& params)
  {
    if (!projectile) {
      return true;
    }
    if (Flight::Distance(from, to) <= 4.0f) {
      return true;
    }

    auto* birdCell = projectile->GetParentCell();
    if (!birdCell) {
      return true;
    }

    if (!params.havokEnabled && params.navmeshEnabled) {
      Navigation::AvoidanceParams checkParams = params;
      checkParams.navmeshMaxNodes = std::min(params.navmeshMaxNodes, 128u);
      const auto* goalCell = target ? target->GetParentCell() : birdCell;
      const auto waypoints = detail::BuildNavWaypoints(
        birdCell,
        goalCell,
        from,
        targetFeetPos,
        to,
        checkParams,
        nullptr,
        projectile,
        shooter,
        target);
      return waypoints.size() == 1 && Flight::Distance(waypoints.back(), to) <= 24.0f;
    }

    if (auto* world = birdCell->GetbhkWorld()) {
      RE::BSReadLockGuard lock{ world->worldLock };
      const auto hit = detail::CastWorldRayLocked(world, from, to, projectile, shooter, target);
      return !hit.hit || hit.fraction >= 0.96f;
    }
    return true;
  }

  inline float ProbeGroundDistanceBelow(
    RE::TESObjectCELL*       cell,
    const Flight::Vec3&      position,
    float                    maxDepth,
    const RE::TESObjectREFR* projectile,
    const RE::TESObjectREFR* shooter) noexcept
  {
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) {
      return std::numeric_limits<float>::infinity();
    }

    RE::BSReadLockGuard lock{ world->worldLock };
    return detail::ProbeGroundAltitudeLocked(world, position, maxDepth, projectile, shooter, nullptr);
  }

  // Two-phase fireball + latched ground-skim control during Launch or targetless flight:
  // flies freely until entering the leveling cushion, then latches terrain-hugging at `minGroundClearance`.
  // Must run strictly on the main thread from FrameUpdate (outside Havok physics step).
  inline NavigationResult UpdateGroundClearanceOnly(
    RE::Projectile*                    projectile,
    RE::Actor*                         shooter,
    const Flight::Vec3&                birdPos,
    const Flight::Vec3&                birdDirUnit,
    float                              birdSpeed,
    const Navigation::AvoidanceParams& params,
    Navigation::AvoidanceState&        state,
    float                              deltaSeconds,
    bool                               skyCast = false,
    bool*                              ioGroundSkimLatched = nullptr)
  {
    if (!params.enabled || !params.havokEnabled || params.minGroundClearance <= 0.0f || !projectile) {
      state.activelyAvoiding = false;
      state.cachedUrgentGround = false;
      state.hasCachedSteer = false;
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

    if (state.probeCooldown > 0.0f && state.hasCachedSteer && birdDirUnit.z > -0.25f) {
      return state.activelyAvoiding
        ? NavigationResult{ state.cachedSteerDir, state.cachedUrgentGround, state.cachedUrgentGround }
        : NavigationResult{};
    }

    const bool skimLatchedBefore = ioGroundSkimLatched != nullptr && *ioGroundSkimLatched;
    float groundAltitude = std::numeric_limits<float>::infinity();
    {
      RE::BSReadLockGuard lock{ world->worldLock };
      const float maxDepth = skimLatchedBefore
        ? std::max(900.0f, params.minGroundClearance * 6.0f)
        : std::max(700.0f, params.minGroundClearance * 5.0f);
      groundAltitude = detail::ProbeGroundAltitudeLocked(
        world, birdPos, maxDepth, projectile, shooter, nullptr, birdDirUnit, birdSpeed);
    }

    const bool nearOrDescending =
      birdDirUnit.z < -0.10f ||
      skimLatchedBefore ||
      (std::isfinite(groundAltitude) && groundAltitude < params.minGroundClearance + 220.0f);
    state.probeCooldown = nearOrDescending ? std::min(params.probeInterval, 0.02f) : params.probeInterval;

    bool enforced = false;
    bool urgentPullUp = false;
    const Flight::Vec3 safeDir = Navigation::ApplyGroundClearance(
      birdDirUnit,
      groundAltitude,
      std::numeric_limits<float>::infinity(),
      false,
      params,
      enforced,
      skyCast,
      false,
      &urgentPullUp,
      ioGroundSkimLatched);

    state.activelyAvoiding = enforced;
    state.cachedUrgentGround = urgentPullUp;
    state.cachedSteerDir = safeDir;
    state.hasCachedSteer = true;
    if (enforced) {
      return { safeDir, urgentPullUp, urgentPullUp };
    }
    return { std::nullopt, false, false };
  }

  // Computes a wall-safe patrol orbit point around the player/caster using:
  // A) Connected BSNavmesh BFS from the caster's triangle (zero Havok rays, never crosses solid walls);
  // B) Dynamic open-space center shift + open-semicircle reversal when the player stands against a wall;
  // C) Optional Havok wall pullback and ceiling clamping when `params.havokEnabled == true`.
  // Must run strictly on the main thread from FrameUpdate (outside Havok physics step).
  inline Flight::Vec3 ComputeSafePatrolPoint(
    RE::Projectile*                    projectile,
    RE::Actor*                         caster,
    const Flight::Vec3&                birdPos,
    const Flight::Vec3&                playerPos,
    bool                               outdoors,
    float                              orbitRadius,
    float                              outdoorHeight,
    float                              indoorHeight,
    const Navigation::AvoidanceParams& params,
    Navigation::AvoidanceState&        state,
    float                              deltaSeconds)
  {
    const float dt = (deltaSeconds > 0.0f && std::isfinite(deltaSeconds)) ? deltaSeconds : 0.0f;
    if (state.orbitReverseCooldown > 0.0f) {
      state.orbitReverseCooldown = std::max(0.0f, state.orbitReverseCooldown - dt);
    }
    if (state.patrolRefreshCooldown > 0.0f) {
      state.patrolRefreshCooldown = std::max(0.0f, state.patrolRefreshCooldown - dt);
    }

    if (!params.enabled || (!params.havokEnabled && !params.navmeshEnabled) || !caster) {
      return Flight::ComputePlayerPatrolPoint(
        birdPos, playerPos, outdoors, orbitRadius, outdoorHeight, indoorHeight, state.orbitDirection);
    }

    if (state.cachedSafePatrolPoint &&
        state.patrolRefreshCooldown > 0.0f &&
        Flight::Distance(playerPos, state.cachedPatrolPlayerPos) < 40.0f &&
        Flight::Distance(birdPos, *state.cachedSafePatrolPoint) > 95.0f) {
      return *state.cachedSafePatrolPoint;
    }

    state.patrolRefreshCooldown = 0.08f;
    state.cachedPatrolPlayerPos = playerPos;

    const float orbitHeight = outdoors ? outdoorHeight : indoorHeight;
    Flight::Vec3 candidatePoint = Flight::ComputePlayerPatrolPoint(
      birdPos, playerPos, outdoors, orbitRadius, outdoorHeight, indoorHeight, state.orbitDirection);
    float localFloorZ = playerPos.z;

    auto* casterCell = caster->GetParentCell();
    if (params.navmeshEnabled && casterCell) {
      const auto reachableArea = detail::CollectNavOrbitCandidates(casterCell, playerPos, orbitRadius);
      if (!reachableArea.empty()) {
        const auto navOrbit = Navigation::ComputeAdaptiveNavOrbitPoint(
          birdPos,
          playerPos,
          orbitRadius,
          orbitHeight,
          state.orbitDirection,
          state.orbitReverseCooldown,
          reachableArea);
        candidatePoint = navOrbit.targetPoint;
        state.orbitDirection = navOrbit.orbitDirection;
        if (navOrbit.reversedDirection) {
          state.orbitReverseCooldown = 0.75f;
        }
        localFloorZ = std::min(playerPos.z, candidatePoint.z - 56.0f);
      }
    }

    if (params.havokEnabled && casterCell) {
      if (auto* world = casterCell->GetbhkWorld()) {
        const float wallMargin = std::clamp(params.clearanceRadius + 36.0f, 56.0f, 140.0f);
        const float ceilingMargin = std::max(36.0f, params.clearanceRadius * 0.75f);
        const float tightWallThreshold = std::min(std::max(orbitRadius, 80.0f) * 0.45f, 160.0f);

        Flight::Vec3 anchorPos{ playerPos.x, playerPos.y, playerPos.z + orbitHeight };
        Navigation::HavokOrbitWallProbe wallProbe{};
        Navigation::HavokOrbitWallProbe altWallProbe{};
        Flight::Vec3 desiredForHavok = candidatePoint;
        Flight::Vec3 altForHavok = candidatePoint;
        std::optional<float> ceilingZ;

        {
          RE::BSReadLockGuard lock{ world->worldLock };

          // Clamp the caster's vertical anchor strictly beneath any ceiling or overhang above the player.
          const Flight::Vec3 anchorRayStart{ playerPos.x, playerPos.y, playerPos.z + 48.0f };
          const Flight::Vec3 anchorRayEnd{ playerPos.x, playerPos.y, playerPos.z + orbitHeight + ceilingMargin };
          const auto anchorCeilHit = detail::CastWorldRayLocked(
            world, anchorRayStart, anchorRayEnd, projectile, caster, nullptr);
          if (anchorCeilHit.hit) {
            const float hitZ = anchorRayStart.z + (anchorRayEnd.z - anchorRayStart.z) * anchorCeilHit.fraction;
            anchorPos.z = std::clamp(hitZ - ceilingMargin, playerPos.z + 48.0f, playerPos.z + orbitHeight);
          }

          desiredForHavok.z = std::min(candidatePoint.z, anchorPos.z);
          if (desiredForHavok.z < playerPos.z + 48.0f) {
            desiredForHavok.z = anchorPos.z;
          }

          const auto wallHit = detail::CastWorldRayLocked(
            world, anchorPos, desiredForHavok, projectile, caster, nullptr);
          wallProbe = { wallHit.hit, wallHit.fraction, wallHit.normal };

          const float rayLen = Flight::Distance(anchorPos, desiredForHavok);
          const float safePrimaryDist = wallHit.hit ? std::max(0.0f, wallHit.fraction * rayLen - wallMargin) : rayLen;

          if (wallHit.hit && safePrimaryDist < tightWallThreshold && state.orbitReverseCooldown <= 0.0f) {
            altForHavok = Flight::ComputePlayerPatrolPoint(
              birdPos,
              playerPos,
              outdoors,
              orbitRadius,
              outdoorHeight,
              indoorHeight,
              static_cast<std::int8_t>(-state.orbitDirection));
            altForHavok.z = anchorPos.z;
            const auto altHit = detail::CastWorldRayLocked(
              world, anchorPos, altForHavok, projectile, caster, nullptr);
            altWallProbe = { altHit.hit, altHit.fraction, altHit.normal };
          }

          const auto prelim = Navigation::ApplyHavokOrbitWallAndCeiling(
            anchorPos,
            desiredForHavok,
            altForHavok,
            wallProbe,
            altWallProbe,
            std::nullopt,
            localFloorZ,
            orbitRadius,
            wallMargin,
            ceilingMargin,
            state.orbitDirection,
            state.orbitReverseCooldown);

          const float ceilStartZ = std::min(prelim.targetPoint.z - 16.0f, std::max(localFloorZ + 36.0f, playerPos.z + 36.0f));
          const float ceilEndZ = prelim.targetPoint.z + ceilingMargin;
          if (ceilEndZ > ceilStartZ + 8.0f) {
            const Flight::Vec3 ceilRayStart{ prelim.targetPoint.x, prelim.targetPoint.y, ceilStartZ };
            const Flight::Vec3 ceilRayEnd{ prelim.targetPoint.x, prelim.targetPoint.y, ceilEndZ };
            const auto ceilHit = detail::CastWorldRayLocked(
              world, ceilRayStart, ceilRayEnd, projectile, caster, nullptr);
            if (ceilHit.hit) {
              ceilingZ = ceilStartZ + (ceilEndZ - ceilStartZ) * ceilHit.fraction;
            }
          }
        }

        const auto havokOrbit = Navigation::ApplyHavokOrbitWallAndCeiling(
          anchorPos,
          desiredForHavok,
          altForHavok,
          wallProbe,
          altWallProbe,
          ceilingZ,
          localFloorZ,
          orbitRadius,
          wallMargin,
          ceilingMargin,
          state.orbitDirection,
          state.orbitReverseCooldown);
        candidatePoint = havokOrbit.targetPoint;
        state.orbitDirection = havokOrbit.orbitDirection;
        if (havokOrbit.reversedDirection) {
          state.orbitReverseCooldown = 0.75f;
        }
      }
    }

    state.cachedSafePatrolPoint = candidatePoint;
    return candidatePoint;
  }

  // A patrol point can use local obstacle avoidance without an actor or a terminal dive.
  // Must run strictly on the main thread from FrameUpdate (outside Havok physics step).
  inline NavigationResult UpdateBirdNavigation(
    RE::Projectile*                    projectile,
    RE::Actor*                         shooter,
    RE::Actor*                         target,
    const Flight::Vec3&                birdPos,
    const Flight::Vec3&                birdDirUnit,
    float                              birdSpeed,
    float                              turnRateDegPerSec,
    const Flight::Vec3&                targetFeetPos,
    const Flight::Vec3&                rawAimPoint,
    const Navigation::AvoidanceParams& params,
    Navigation::AvoidanceState&        state,
    float                              deltaSeconds,
    bool                               skyCast = false,
    bool*                              ioGroundSkimLatched = nullptr)
  {
    if (!params.enabled || (!params.havokEnabled && !params.navmeshEnabled) || !projectile) {
      state.activelyAvoiding = false;
      state.cachedUrgentGround = false;
      state.hasCachedSteer = false;
      return {};
    }

    auto* birdCell = projectile->GetParentCell();
    if (!birdCell) {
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

    // Pure NavMesh-only routing mode: zero Havok raycasts or worldLock acquisitions.
    if (!params.havokEnabled) {
      const float distToTarget = Flight::Distance(birdPos, rawAimPoint);
      // P2-04: Never re-run A* every frame after an unreachable query; wait for repathCooldown.
      const bool shouldRepath = state.repathCooldown <= 0.0f || (!activeWaypoint && !state.hasAttemptedPath);
      if ((target || distToTarget > 180.0f) && shouldRepath) {
        state.hasAttemptedPath = true;
        state.repathCooldown = params.navmeshRepathInterval;
        const auto* goalCell = target ? target->GetParentCell() : (shooter ? shooter->GetParentCell() : birdCell);
        auto path = detail::BuildNavWaypoints(
          birdCell,
          goalCell,
          birdPos,
          targetFeetPos,
          rawAimPoint,
          params,
          nullptr,
          projectile,
          shooter,
          target);
        if (!path.empty()) {
          state.navWaypoints = std::move(path);
          state.navWaypointIndex = 0;
          activeWaypoint = Navigation::AdvanceWaypoint(birdPos, state, 115.0f);
        } else {
          state.ClearPath();
          activeWaypoint.reset();
        }
      }

      // P2-03: Only release terminal dive in pure-NavMesh mode when Funnel proved a direct
      // corner-free corridor all the way to the target (never dive straight through a wall).
      const bool directNavCorridor =
        state.navWaypoints.size() == 1 &&
        Flight::Distance(state.navWaypoints.back(), rawAimPoint) <= 24.0f;
      if (target && distToTarget <= params.diveDistance && directNavCorridor) {
        state.ClearPath();
        state.activelyAvoiding = false;
        state.cachedUrgentGround = false;
        state.hasCachedSteer = false;
        return { std::nullopt, false, false };
      }

      state.activelyAvoiding = false;
      state.cachedUrgentGround = false;
      if (activeWaypoint) {
        if (const auto toWp = (*activeWaypoint - birdPos).Normalized()) {
          state.cachedSteerDir = *toWp;
          state.hasCachedSteer = true;
          return { *toWp, false, false };
        }
      }
      state.hasCachedSteer = false;
      return { std::nullopt, false, false };
    }

    auto* world = birdCell->GetbhkWorld();
    if (!world) {
      return {};
    }

    if (state.probeCooldown > 0.0f && state.hasCachedSteer) {
      if (state.activelyAvoiding) {
        const bool boostTurn =
          state.activeManeuver != Navigation::AvoidanceManeuver::None || state.cachedUrgentGround;
        return { state.cachedSteerDir, boostTurn, state.cachedUrgentGround };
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

    // 1. Check direct line of sight from bird to target and ground altitude under one read lock.
    bool hasDirectLos = true;
    float groundAltitude = std::numeric_limits<float>::infinity();
    const float distToTarget = Flight::Distance(birdPos, rawAimPoint);
    {
      RE::BSReadLockGuard lock{ world->worldLock };
      if (distToTarget > 48.0f) {
        const auto losHit = detail::CastWorldRayLocked(world, birdPos, rawAimPoint, projectile, shooter, target);
        hasDirectLos = !losHit.hit || losHit.fraction >= 0.96f;
      }
      if (params.minGroundClearance > 0.0f) {
        const bool skimLatched = ioGroundSkimLatched != nullptr && *ioGroundSkimLatched;
        const float maxDepth = skimLatched
          ? std::max(900.0f, params.minGroundClearance * 6.0f)
          : std::max(700.0f, params.minGroundClearance * 5.0f);
        groundAltitude = detail::ProbeGroundAltitudeLocked(
          world, birdPos, maxDepth, projectile, shooter, target, birdDirUnit, birdSpeed);
      }
    }

    // Clear NavMesh path immediately once target is back in direct sight;
    // within terminal diveDistance with clear LOS, bypass avoidance and dive straight into impact.
    if (hasDirectLos) {
      state.ClearPath();
      activeWaypoint.reset();
      if (target && distToTarget <= params.diveDistance) {
        state.activelyAvoiding = false;
        state.hasCachedSteer = false;
        return { std::nullopt, false };
      }
    } else if ((target || distToTarget > 180.0f) && params.navmeshEnabled && state.repathCooldown <= 0.0f) {
      // 2. Target (or patrol point) is behind a wall/corner: compute/refresh Clairvoyance BSNavmesh A* + Funnel corridor path.
      state.hasAttemptedPath = true;
      state.repathCooldown = params.navmeshRepathInterval;
      const auto* goalCell = target ? target->GetParentCell() : (shooter ? shooter->GetParentCell() : birdCell);
      auto path = detail::BuildNavWaypoints(
        birdCell,
        goalCell,
        birdPos,
        targetFeetPos,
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

    // 2b. LOS shortcutting (string-pulling) across NavMesh waypoints for smooth cornering.
    if (activeWaypoint && state.navWaypointIndex + 1 < state.navWaypoints.size()) {
      RE::BSReadLockGuard lock{ world->worldLock };
      const std::size_t maxLookahead = std::min(state.navWaypoints.size() - 1, state.navWaypointIndex + 2);
      for (std::size_t candidate = maxLookahead; candidate > state.navWaypointIndex; --candidate) {
        const auto& wp = state.navWaypoints[candidate];
        const auto hit = detail::CastWorldRayLocked(world, birdPos, wp, projectile, shooter, target);
        if (!hit.hit || hit.fraction >= 0.96f) {
          state.navWaypointIndex = candidate;
          activeWaypoint = wp;
          break;
        }
      }
    }

    const Flight::Vec3 goalPoint = activeWaypoint.value_or(rawAimPoint);
    const Flight::Vec3 goalDir = (goalPoint - birdPos).Normalized().value_or(birdDirUnit);

    // 3. Layer 1: Cast 15-ray 3D feeler fan + 3 lightweight Vertical Vault probes (plus active waypoint LOS)
    // under a single Havok read lock.
    const float dynamicLookAhead = std::clamp(
      std::max(params.probeDistance, birdSpeed * 0.42f),
      params.probeDistance,
      std::max(params.probeDistance, 900.0f));
    const auto probeDirs = Navigation::BuildProbeDirections(birdDirUnit, goalDir);
    std::array<Navigation::ProbeSample, Navigation::kProbeCount> samples{};
    Navigation::VerticalVaultProbe vaultProbe{};
    bool hasLosToGoal = hasDirectLos;
    {
      RE::BSReadLockGuard lock{ world->worldLock };
      if (activeWaypoint) {
        const float wpDist = Flight::Distance(birdPos, *activeWaypoint);
        if (wpDist > 48.0f) {
          const auto wpHit = detail::CastWorldRayLocked(world, birdPos, *activeWaypoint, projectile, shooter, target);
          hasLosToGoal = !wpHit.hit || wpHit.fraction >= 0.96f;
        } else {
          hasLosToGoal = true;
        }
      }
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

      if (params.verticalVaultEnabled) {
        const float maxCeilingProbe = std::max(420.0f, params.vaultMinCeiling + 220.0f);
        const Flight::Vec3 ceilEnd{ birdPos.x, birdPos.y, birdPos.z + maxCeilingProbe };
        const auto ceilHit = detail::CastWorldRayLocked(world, birdPos, ceilEnd, projectile, shooter, target);
        vaultProbe.ceilingClearance =
          ceilHit.hit ? (ceilHit.fraction * maxCeilingProbe) : std::numeric_limits<float>::infinity();
        vaultProbe.hasVaultSample = true;

        if (vaultProbe.ceilingClearance >= params.vaultMinCeiling) {
          Flight::Vec3 horizGoal{ goalDir.x, goalDir.y, 0.0f };
          if (horizGoal.LengthSq() < 1.0e-4f) {
            horizGoal = Flight::Vec3{ birdDirUnit.x, birdDirUnit.y, 0.0f };
          }
          const Flight::Vec3 unitHoriz = horizGoal.Normalized().value_or(Flight::Vec3{ 0.0f, 1.0f, 0.0f });
          constexpr float kVaultArcCos = 0.78801075f;  // cos(38 deg)
          constexpr float kVaultArcSin = 0.61566148f;  // sin(38 deg)
          const Flight::Vec3 arcDir{
            unitHoriz.x * kVaultArcCos,
            unitHoriz.y * kVaultArcCos,
            kVaultArcSin
          };
          const auto arcHit = detail::CastWorldRayLocked(
            world, birdPos, birdPos + arcDir * dynamicLookAhead, projectile, shooter, target);
          vaultProbe.vaultArcHitFraction = arcHit.hit ? arcHit.fraction : 1.0f;

          const float availableLift = std::isfinite(vaultProbe.ceilingClearance)
            ? (vaultProbe.ceilingClearance - 48.0f)
            : 185.0f;
          const float vaultLift = std::clamp(availableLift, 96.0f, 190.0f);
          const float overTopLen = std::min(std::max(140.0f, distToTarget), dynamicLookAhead * 1.15f);
          const Flight::Vec3 liftedOrigin{ birdPos.x, birdPos.y, birdPos.z + vaultLift };
          const Flight::Vec3 liftedEnd{
            birdPos.x + unitHoriz.x * overTopLen,
            birdPos.y + unitHoriz.y * overTopLen,
            birdPos.z + vaultLift
          };
          const auto topHit = detail::CastWorldRayLocked(world, liftedOrigin, liftedEnd, projectile, shooter, target);
          vaultProbe.overTopHitFraction = topHit.hit ? topHit.fraction : 1.0f;
        }
      }
    }

    const auto steering = Navigation::EvaluateContextSteering(
      birdPos,
      birdDirUnit,
      goalPoint,
      hasLosToGoal,
      dynamicLookAhead,
      samples,
      params,
      state,
      params.probeInterval,
      groundAltitude,
      target ? distToTarget : std::numeric_limits<float>::infinity(),
      target && hasDirectLos,
      birdSpeed,
      turnRateDegPerSec,
      vaultProbe,
      skyCast,
      ioGroundSkimLatched);

    state.cachedUrgentGround = steering.urgentGroundPullUp;
    if (steering.avoiding) {
      const bool boostTurn =
        steering.maneuver != Navigation::AvoidanceManeuver::None || steering.urgentGroundPullUp;
      return { steering.direction, boostTurn, steering.urgentGroundPullUp };
    }
    if (activeWaypoint) {
      return { steering.direction, false, false };
    }
    return { std::nullopt, false, false };
  }
}
