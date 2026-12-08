#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

import Firebird.FlightMath;
import Firebird.Navigation;

namespace
{
  namespace Flight = Firebird::Flight;
  namespace Nav = Firebird::Navigation;

  int failures = 0;

  void Check(bool condition, std::string_view label)
  {
    if (!condition) {
      std::fprintf(stderr, "FAIL: %.*s\n", static_cast<int>(label.size()), label.data());
      ++failures;
    }
  }

  std::array<Nav::ProbeSample, Nav::kProbeCount> MakeOpenSamples(
    const Flight::Vec3& forward,
    const Flight::Vec3& goalDir)
  {
    const auto dirs = Nav::BuildProbeDirections(forward, goalDir);
    std::array<Nav::ProbeSample, Nav::kProbeCount> out{};
    for (std::size_t i = 0; i < Nav::kProbeCount; ++i) {
      out[i] = Nav::ProbeSample{
        .direction = dirs[i],
        .hitFraction = 1.0f,
        .hitNormal = {},
        .hit = false
      };
    }
    return out;
  }

  void TestClearLosFliesDirectly()
  {
    const Flight::Vec3 pos{ 0.0f, 0.0f, 100.0f };
    const Flight::Vec3 fwd{ 0.0f, 1.0f, 0.0f };
    const Flight::Vec3 goal{ 120.0f, 800.0f, 100.0f };
    const Flight::Vec3 goalDir = (goal - pos).Normalized().value();

    const auto samples = MakeOpenSamples(fwd, goalDir);
    Nav::AvoidanceParams params{};
    Nav::AvoidanceState state{};

    const auto out = Nav::EvaluateContextSteering(pos, fwd, goal, true, 420.0f, samples, params, state, 0.05f);
    Check(!out.avoiding, "clear LOS with open rays does not trigger avoidance");
    Check(out.direction.Dot(goalDir) > 0.999f, "clear LOS steers directly at goal");
  }

  void TestWallAheadSelectsLeftDoorway()
  {
    const Flight::Vec3 pos{ 0.0f, 0.0f, 100.0f };
    const Flight::Vec3 fwd{ 0.0f, 1.0f, 0.0f };
    const Flight::Vec3 goal{ 0.0f, 600.0f, 100.0f };
    const Flight::Vec3 goalDir{ 0.0f, 1.0f, 0.0f };

    auto samples = MakeOpenSamples(fwd, goalDir);
    // Solid wall straight ahead and to the right; doorway opening on mid-left (indices 3 and 5).
    for (std::size_t i = 0; i < Nav::kProbeCount; ++i) {
      if (i == 3 || i == 5) {
        continue;  // open doorway on the left
      }
      samples[i].hit = true;
      samples[i].hitFraction = 0.25f;
      samples[i].hitNormal = Flight::Vec3{ 0.0f, -1.0f, 0.0f };
    }

    Nav::AvoidanceParams params{};
    Nav::AvoidanceState state{};
    const auto out = Nav::EvaluateContextSteering(pos, fwd, goal, false, 420.0f, samples, params, state, 0.05f);

    Check(out.avoiding, "blocked wall triggers avoidance");
    Check(out.direction.x < -0.35f, "bird steers toward open left doorway");
    Check(state.committedSide == -1, "commits to left side hysteresis");
  }

  void TestSymmetricPillarDoesNotOscillate()
  {
    const Flight::Vec3 pos{ 0.0f, 0.0f, 100.0f };
    const Flight::Vec3 fwd{ 0.0f, 1.0f, 0.0f };
    const Flight::Vec3 goal{ 0.0f, 700.0f, 100.0f };
    const Flight::Vec3 goalDir{ 0.0f, 1.0f, 0.0f };

    auto samples = MakeOpenSamples(fwd, goalDir);
    // Pillar directly in front blocks center, narrow-left/right, vertical, and direct-goal rays;
    // both mid-left (3) and mid-right (4) are symmetrically clear.
    for (std::size_t idx : { 0u, 1u, 2u, 9u, 10u, 11u, 14u }) {
      samples[idx].hit = true;
      samples[idx].hitFraction = 0.30f;
      samples[idx].hitNormal = Flight::Vec3{ 0.0f, -1.0f, 0.0f };
    }

    Nav::AvoidanceParams params{};
    Nav::AvoidanceState state{};
    const auto first = Nav::EvaluateContextSteering(pos, fwd, goal, false, 420.0f, samples, params, state, 0.05f);
    Check(first.avoiding, "symmetric pillar triggers avoidance");
    Check(state.committedSide != 0, "symmetric pillar commits to a side");
    const std::int8_t chosenSide = state.committedSide;

    // Slightly nudge opposite side clearance; hysteresis should keep the same side.
    const std::size_t oppositeIdx = chosenSide < 0 ? 4u : 3u;
    samples[oppositeIdx].hit = false;
    samples[oppositeIdx].hitFraction = 1.0f;
    const std::size_t sameIdx = chosenSide < 0 ? 3u : 4u;
    samples[sameIdx].hit = true;
    samples[sameIdx].hitFraction = 0.94f;

    const auto second = Nav::EvaluateContextSteering(pos, fwd, goal, false, 420.0f, samples, params, state, 0.05f);
    Check(second.avoiding, "remains avoiding on consecutive step");
    const bool sameSign = (chosenSide < 0) ? (second.direction.x < -0.2f) : (second.direction.x > 0.2f);
    Check(sameSign, "side-commitment hysteresis prevents oscillation across consecutive frames");
  }

  void TestLowWallClimbsOver()
  {
    const Flight::Vec3 pos{ 0.0f, 0.0f, 60.0f };
    const Flight::Vec3 fwd{ 0.0f, 1.0f, 0.0f };
    const Flight::Vec3 goal{ 0.0f, 500.0f, 60.0f };
    const Flight::Vec3 goalDir{ 0.0f, 1.0f, 0.0f };

    auto samples = MakeOpenSamples(fwd, goalDir);
    // All horizontal & downward rays hit a wide fence/wall; climb rays (9, 10, 12, 13) are clear.
    for (std::size_t idx : { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 11u, 14u }) {
      samples[idx].hit = true;
      samples[idx].hitFraction = 0.28f;
      samples[idx].hitNormal = Flight::Vec3{ 0.0f, -1.0f, 0.0f };
    }

    Nav::AvoidanceParams params{};
    Nav::AvoidanceState state{};
    const auto out = Nav::EvaluateContextSteering(pos, fwd, goal, false, 420.0f, samples, params, state, 0.05f);
    Check(out.avoiding, "wide low wall triggers avoidance");
    Check(out.direction.z > 0.25f, "bird pitches upward to fly over low wall");
  }

  void TestGroundClearancePriorityAndTerminalDive()
  {
    Nav::AvoidanceParams params{};
    params.minGroundClearance = 70.0f;
    params.diveDistance = 260.0f;

    const Flight::Vec3 divingDir = Flight::Vec3{ 0.0f, 0.9f, -0.435f }.Normalized().value();

    // Below 1m (35 u) and far from target (800 u): must pull up above 1m urgently
    bool enforced = false;
    bool urgent = false;
    const auto lifted = Nav::ApplyGroundClearance(divingDir, 35.0f, 800.0f, true, params, enforced, false, true, &urgent);
    Check(enforced && urgent, "low ground altitude far from target enforces urgent ground pull-up");
    Check(lifted.z > 0.25f, "ground clearance pulls bird upward above 1 m");

    // Inside pull-up cushion (85 u, just above 70 u) while diving: smoothly bends descent toward level flight
    bool bufferEnforced = false;
    const auto leveled = Nav::ApplyGroundClearance(divingDir, 85.0f, 800.0f, true, params, bufferEnforced);
    Check(bufferEnforced && leveled.z > divingDir.z + 0.20f && leveled.z <= 0.0f,
      "pull-up cushion smoothly levels out descending bird as it nears minGroundClearance");

    // Exactly at floorAlt (70 u) while diving: levels completely to z = 0 (ground skim)
    bool floorEnforced = false;
    const auto skimmed = Nav::ApplyGroundClearance(divingDir, 70.0f, 800.0f, true, params, floorEnforced);
    Check(floorEnforced && std::abs(skimmed.z) < 0.01f, "levels completely to horizontal skim at minGroundClearance");

    // Within diveDistance (180 u <= 260 u) with direct LOS: allows diving straight to target for explosion
    bool diveEnforced = true;
    const auto diveAllowed = Nav::ApplyGroundClearance(divingDir, 40.0f, 180.0f, true, params, diveEnforced);
    Check(!diveEnforced && diveAllowed.z < -0.3f, "allows diving below 1 m when target is visible within diveDistance");

    // Within diveDistance but WITHOUT direct LOS: still enforces 1m clearance!
    bool blockedDiveEnforced = false;
    const auto blockedLift = Nav::ApplyGroundClearance(divingDir, 40.0f, 180.0f, false, params, blockedDiveEnforced);
    Check(blockedDiveEnforced && blockedLift.z > 0.25f, "keeps 1 m clearance if LOS is blocked even at close distance");
  }

  void TestFireballFlightAndGroundSkimNoTopMagnet()
  {
    Nav::AvoidanceParams params{};
    params.minGroundClearance = 100.0f;
    params.diveDistance = 260.0f;

    // 1. Level cast from a hill/balcony (260 u above ground): ZERO top-down ground magnet!
    bool highEnforced = true;
    const auto levelHigh = Nav::ApplyGroundClearance(
      Flight::Vec3{ 0.0f, 1.0f, 0.0f }, 260.0f, std::numeric_limits<float>::infinity(), false, params, highEnforced);
    Check(!highEnforced && std::abs(levelHigh.z) < 1.0e-4f,
      "level flight above ground is NEVER pulled downward by terrain");

    // 2. Gentle upward cast near ground (112 u) or high (260 u): flies freely like a normal fireball
    const Flight::Vec3 gentleClimb = Flight::Vec3{ 0.0f, 0.98f, 0.18f }.Normalized().value();
    bool climbEnforced = true;
    const auto freeClimb = Nav::ApplyGroundClearance(
      gentleClimb, 112.0f, std::numeric_limits<float>::infinity(), false, params, climbEnforced);
    Check(!climbEnforced && std::abs(freeClimb.z - gentleClimb.z) < 1.0e-4f,
      "upward cast above floor flies freely without being flattened or pulled down");

    // 3. Downward fireball cast from high balcony (400 u): flies freely downward until reaching pull-up cushion
    const Flight::Vec3 downCast = Flight::Vec3{ 0.0f, 0.82f, -0.57f }.Normalized().value();
    bool highDiveEnforced = true;
    const auto highDive = Nav::ApplyGroundClearance(
      downCast, 400.0f, std::numeric_limits<float>::infinity(), false, params, highDiveEnforced);
    Check(!highDiveEnforced && std::abs(highDive.z - downCast.z) < 1.0e-4f,
      "downward cast high above ground flies freely like a normal fireball until approaching ground");

    // 4. Same downward cast entering pull-up cushion (135 u) -> smoothly curves toward level skim AND latches ground skim
    bool cushionEnforced = false;
    bool cushionUrgent = false;
    bool skimLatched = false;
    const auto curvingOut = Nav::ApplyGroundClearance(
      downCast, 135.0f, std::numeric_limits<float>::infinity(), false, params, cushionEnforced, false, false, &cushionUrgent, &skimLatched);
    Check(cushionEnforced && cushionUrgent, "steep downward cast near ground triggers urgent pull-up cushion");
    Check(curvingOut.z > downCast.z + 0.30f && curvingOut.z <= 0.0f,
      "pull-up cushion bends steep downward cast smoothly toward level skimming");
    Check(skimLatched, "engaging the leveling cushion latches ground-skim terrain-following mode");

    // 5. After cushion latches: flying level over downhill terrain (200 u) gently pulls downward to hug ground!
    bool hugEnforced = false;
    bool hugUrgent = true;
    const auto hugged = Nav::ApplyGroundClearance(
      Flight::Vec3{ 0.0f, 1.0f, 0.0f }, 200.0f, std::numeric_limits<float>::infinity(), false, params, hugEnforced, false, false, &hugUrgent, &skimLatched);
    Check(hugEnforced && !hugUrgent, "post-cushion terrain hugging gently pulls bird downward without urgent jerk");
    Check(hugged.z < -0.15f && hugged.z > -0.45f, "post-cushion pull-down follows downhill slope smoothly");

    // 6. Within deadband above minGroundClearance (105 u) while latched: zero jitter
    bool deadbandEnforced = true;
    const auto steady = Nav::ApplyGroundClearance(
      Flight::Vec3{ 0.0f, 1.0f, 0.0f }, 105.0f, std::numeric_limits<float>::infinity(), false, params, deadbandEnforced, false, false, nullptr, &skimLatched);
    Check(!deadbandEnforced && std::abs(steady.z) < 1.0e-4f, "latched ground skim holds steady within deadband");

    // 7. Latched bird chasing an elevated locked target (desired.z = +0.25) is allowed to climb freely
    const Flight::Vec3 climbToEnemy = Flight::Vec3{ 0.0f, 0.968f, 0.25f }.Normalized().value();
    bool climbTargetEnforced = true;
    const auto climbTarget = Nav::ApplyGroundClearance(
      climbToEnemy, 200.0f, 900.0f, true, params, climbTargetEnforced, false, true, nullptr, &skimLatched);
    Check(!climbTargetEnforced && std::abs(climbTarget.z - climbToEnemy.z) < 1.0e-4f,
      "latched ground skim yields when climbing toward an elevated locked target");

    // 8. Unlatched level flight with skimLatched pointer still stays unlatched and untouched
    bool neverLatched = false;
    bool unlatchedEnforced = true;
    const auto freeHigh = Nav::ApplyGroundClearance(
      Flight::Vec3{ 0.0f, 1.0f, 0.0f }, 220.0f, std::numeric_limits<float>::infinity(), false, params, unlatchedEnforced, false, false, nullptr, &neverLatched);
    Check(!unlatchedEnforced && !neverLatched && std::abs(freeHigh.z) < 1.0e-4f,
      "before leveling cushion triggers, bird stays unlatched with zero top-down ground pull");
  }

  void TestNavMeshLShapedCorridorPath()
  {
    // Build an L-shaped corridor of 3 triangles:
    // Tri 0 (start room, x=0..200, y=0..200) -> edge midpoint at doorway (200, 150, 0)
    // Tri 1 (corner hall, x=200..400, y=100..300) -> edge midpoint at doorway (300, 300, 0)
    // Tri 2 (goal room behind wall, x=200..400, y=300..500)
    std::unordered_map<std::uint64_t, Nav::NavTriangleInfo> graph;
    const Nav::NavNodeId n0{ 100u, 0u };
    const Nav::NavNodeId n1{ 100u, 1u };
    const Nav::NavNodeId n2{ 100u, 2u };

    Nav::NavTriangleInfo t0{};
    t0.centroid = { 100.0f, 100.0f, 0.0f };
    t0.neighbors[0] = n1;
    t0.edgeMidpoints[0] = { 200.0f, 150.0f, 0.0f };
    t0.neighborCount = 1;

    Nav::NavTriangleInfo t1{};
    t1.centroid = { 300.0f, 200.0f, 0.0f };
    t1.neighbors[0] = n0;
    t1.edgeMidpoints[0] = { 200.0f, 150.0f, 0.0f };
    t1.neighbors[1] = n2;
    t1.edgeMidpoints[1] = { 300.0f, 300.0f, 0.0f };
    t1.neighborCount = 2;

    Nav::NavTriangleInfo t2{};
    t2.centroid = { 300.0f, 400.0f, 0.0f };
    t2.neighbors[0] = n1;
    t2.edgeMidpoints[0] = { 300.0f, 300.0f, 0.0f };
    t2.neighborCount = 1;

    graph[Nav::PackNavNodeKey(n0)] = t0;
    graph[Nav::PackNavNodeKey(n1)] = t1;
    graph[Nav::PackNavNodeKey(n2)] = t2;

    const auto path = Nav::FindNavPath(
      n0,
      { 50.0f, 50.0f, 0.0f },
      n2,
      { 320.0f, 460.0f, 0.0f },
      128u,
      [&](Nav::NavNodeId id) -> std::optional<Nav::NavTriangleInfo> {
        if (const auto it = graph.find(Nav::PackNavNodeKey(id)); it != graph.end()) {
          return it->second;
        }
        return std::nullopt;
      });

    Check(path.size() >= 2, "L-shaped corridor produces doorway waypoint(s) plus goal");
    if (path.size() >= 2) {
      Check(std::abs(path[0].x - 200.0f) < 1.0f && std::abs(path[0].y - 150.0f) < 1.0f,
        "first waypoint passes through first doorway midpoint");
      Check(std::abs(path.back().x - 320.0f) < 1.0f && std::abs(path.back().y - 460.0f) < 1.0f,
        "final waypoint ends at goal position");
    }
  }

  void TestNavMeshCrossMeshPortal()
  {
    std::unordered_map<std::uint64_t, Nav::NavTriangleInfo> graph;
    const Nav::NavNodeId a{ 1u, 5u };
    const Nav::NavNodeId b{ 2u, 12u };

    Nav::NavTriangleInfo ta{};
    ta.centroid = { 0.0f, 0.0f, 0.0f };
    ta.neighbors[0] = b;
    ta.edgeMidpoints[0] = { 180.0f, 0.0f, 0.0f };
    ta.neighborCount = 1;

    Nav::NavTriangleInfo tb{};
    tb.centroid = { 360.0f, 0.0f, 0.0f };
    tb.neighbors[0] = a;
    tb.edgeMidpoints[0] = { 180.0f, 0.0f, 0.0f };
    tb.neighborCount = 1;

    graph[Nav::PackNavNodeKey(a)] = ta;
    graph[Nav::PackNavNodeKey(b)] = tb;

    const auto path = Nav::FindNavPath(
      a,
      { 0.0f, 0.0f, 0.0f },
      b,
      { 400.0f, 0.0f, 0.0f },
      64u,
      [&](Nav::NavNodeId id) -> std::optional<Nav::NavTriangleInfo> {
        if (const auto it = graph.find(Nav::PackNavNodeKey(id)); it != graph.end()) {
          return it->second;
        }
        return std::nullopt;
      });

    Check(path.size() == 2, "cross-mesh portal path returns portal midpoint and goal");
    if (path.size() == 2) {
      Check(std::abs(path[0].x - 180.0f) < 1.0f, "portal midpoint preserved across meshes");
    }
  }

  void TestNavMeshUnreachableBoundedAndPartialProgress()
  {
    // Unreachable distant goal with minimal progress (< 20%): returns empty and respects maxExpandedNodes
    std::uint32_t lookups = 0;
    const auto emptyPath = Nav::FindNavPath(
      Nav::NavNodeId{ 1u, 0u },
      { 0.0f, 0.0f, 0.0f },
      Nav::NavNodeId{ 1u, 9999u },
      { 9999.0f, 0.0f, 0.0f },
      12u,
      [&](Nav::NavNodeId id) -> std::optional<Nav::NavTriangleInfo> {
        ++lookups;
        Nav::NavTriangleInfo info{};
        info.centroid = { static_cast<float>(id.triIndex) * 100.0f, 0.0f, 0.0f };
        info.neighbors[0] = Nav::NavNodeId{ id.meshId, static_cast<std::uint16_t>(id.triIndex + 1u) };
        info.edgeMidpoints[0] = { static_cast<float>(id.triIndex) * 100.0f + 50.0f, 0.0f, 0.0f };
        info.neighborCount = 1;
        return info;
      });

    Check(emptyPath.empty(), "unreachable goal with <20% progress returns empty path");
    Check(lookups <= 12u, "expansion respects maxExpandedNodes bound");

    // Disconnected goal where reachable corridor gets 60% closer: returns best-progress partial path!
    const auto partialPath = Nav::FindNavPath(
      Nav::NavNodeId{ 1u, 0u },
      { 0.0f, 0.0f, 0.0f },
      Nav::NavNodeId{ 2u, 99u },
      { 1000.0f, 0.0f, 0.0f },
      16u,
      [&](Nav::NavNodeId id) -> std::optional<Nav::NavTriangleInfo> {
        if (id.meshId != 1u || id.triIndex > 6u) {
          return std::nullopt;
        }
        Nav::NavTriangleInfo info{};
        info.centroid = { static_cast<float>(id.triIndex) * 100.0f, 0.0f, 0.0f };
        if (id.triIndex < 6u) {
          info.neighbors[0] = Nav::NavNodeId{ 1u, static_cast<std::uint16_t>(id.triIndex + 1u) };
          info.edgeMidpoints[0] = { static_cast<float>(id.triIndex) * 100.0f + 50.0f, 0.0f, 0.0f };
          info.neighborCount = 1;
        }
        return info;
      });

    Check(!partialPath.empty(), "partial best-progress fallback returns waypoints toward disconnected goal");
    if (!partialPath.empty()) {
      Check(partialPath.back().x >= 500.0f, "partial fallback reaches closest expanded portal");
    }
  }

  void TestClairvoyanceFunnelPullsStraightThroughWideCorridorAndRoundsCorners()
  {
    // 1. Straight wide corridor with staggered portals (left-shifted then right-shifted, still enclosing x=0):
    // Funnel must pull straight through to just the goal without zigzagging.
    const std::vector<Nav::NavPortal> straightPortals{
      Nav::NavPortal{ { -140.0f, 200.0f, 0.0f }, { 80.0f, 200.0f, 0.0f } },
      Nav::NavPortal{ { -80.0f, 400.0f, 0.0f }, { 140.0f, 400.0f, 0.0f } },
      Nav::NavPortal{ { -120.0f, 600.0f, 0.0f }, { 120.0f, 600.0f, 0.0f } }
    };
    const auto straightOut = Nav::FunnelSmoothCorridor(
      { 0.0f, 0.0f, 0.0f },
      { 0.0f, 800.0f, 0.0f },
      straightPortals,
      25.0f);
    Check(straightOut.size() == 1 && std::abs(straightOut[0].y - 800.0f) < 1.0f,
      "funnel pulls straight through staggered wide corridor with zero zigzag");

    // 2. 90-degree right-turn dungeon corridor with inner wall corner at (100, 200):
    // Portal 0 (north entry): left=(0, 200), right=(100, 200) -> shrunk right=(75, 200) with wallMargin=25
    // Portal 1 (east exit):   left=(100, 300), right=(100, 200) -> shrunk right=(100, 225)
    // Funnel emits a smooth corner inset away from the solid inner wall at (100, 200).
    const std::vector<Nav::NavPortal> lTurnPortals{
      Nav::NavPortal{ { 100.0f, 200.0f, 0.0f }, { 0.0f, 200.0f, 0.0f } },   // deliberately flipped winding to test auto-fix
      Nav::NavPortal{ { 100.0f, 300.0f, 0.0f }, { 100.0f, 200.0f, 0.0f } }
    };
    const auto lOut = Nav::FunnelSmoothCorridor(
      { 50.0f, 0.0f, 0.0f },
      { 300.0f, 250.0f, 0.0f },
      lTurnPortals,
      25.0f);
    Check(lOut.size() >= 2, "L-turn dungeon corridor emits corner waypoint plus goal");
    if (lOut.size() >= 2) {
      const auto& corner = lOut[0];
      const float distFromInnerWall = Flight::Distance(corner, { 100.0f, 200.0f, 0.0f });
      Check(distFromInnerWall >= 20.0f && distFromInnerWall <= 45.0f,
        "funnel rounds inner corner with wing-clearance wallMargin");
      Check(std::abs(lOut.back().x - 300.0f) < 1.0f && std::abs(lOut.back().y - 250.0f) < 1.0f,
        "funnel path ends cleanly at target position");
    }
  }

  void TestNavMeshPreferredCorridorTakesCenterPath()
  {
    // Diamond graph from Start (0,0) to Goal (600,0):
    // Branch A (upper, y=+200): preferred = true (kPreferred center hall)
    // Branch B (lower, y=-200): preferred = false (equal geometric length, cluttered side aisle)
    std::unordered_map<std::uint64_t, Nav::NavTriangleInfo> graph;
    const Nav::NavNodeId nStart{ 7u, 0u };
    const Nav::NavNodeId nPref{ 7u, 1u };
    const Nav::NavNodeId nNorm{ 7u, 2u };
    const Nav::NavNodeId nGoal{ 7u, 3u };

    Nav::NavTriangleInfo tStart{};
    tStart.centroid = { 0.0f, 0.0f, 0.0f };
    tStart.neighbors[0] = nPref;
    tStart.edgeMidpoints[0] = { 150.0f, 150.0f, 0.0f };
    tStart.neighbors[1] = nNorm;
    tStart.edgeMidpoints[1] = { 150.0f, -150.0f, 0.0f };
    tStart.neighborCount = 2;

    Nav::NavTriangleInfo tPref{};
    tPref.centroid = { 300.0f, 200.0f, 0.0f };
    tPref.preferred = true;
    tPref.neighbors[0] = nGoal;
    tPref.edgeMidpoints[0] = { 450.0f, 150.0f, 0.0f };
    tPref.neighborCount = 1;

    Nav::NavTriangleInfo tNorm{};
    tNorm.centroid = { 300.0f, -200.0f, 0.0f };
    tNorm.preferred = false;
    tNorm.neighbors[0] = nGoal;
    tNorm.edgeMidpoints[0] = { 450.0f, -150.0f, 0.0f };
    tNorm.neighborCount = 1;

    Nav::NavTriangleInfo tGoal{};
    tGoal.centroid = { 600.0f, 0.0f, 0.0f };
    tGoal.neighborCount = 0;

    graph[Nav::PackNavNodeKey(nStart)] = tStart;
    graph[Nav::PackNavNodeKey(nPref)] = tPref;
    graph[Nav::PackNavNodeKey(nNorm)] = tNorm;
    graph[Nav::PackNavNodeKey(nGoal)] = tGoal;

    const auto path = Nav::FindNavPath(
      nStart,
      { 0.0f, 0.0f, 0.0f },
      nGoal,
      { 600.0f, 0.0f, 0.0f },
      64u,
      [&](Nav::NavNodeId id) -> std::optional<Nav::NavTriangleInfo> {
        if (const auto it = graph.find(Nav::PackNavNodeKey(id)); it != graph.end()) {
          return it->second;
        }
        return std::nullopt;
      });

    Check(path.size() >= 2 && path[0].y > 50.0f,
      "A* prefers BSNavmeshTriangle::kPreferred main corridor over equal-length non-preferred side branch");
  }

  void TestAdvanceWaypointProgressesAndSkips()
  {
    Nav::AvoidanceState state{};
    state.navWaypoints = {
      { 100.0f, 0.0f, 100.0f },
      { 300.0f, 0.0f, 100.0f },
      { 600.0f, 0.0f, 100.0f }
    };

    const auto wp0 = Nav::AdvanceWaypoint({ 0.0f, 0.0f, 100.0f }, state, 80.0f);
    Check(wp0.has_value() && std::abs(wp0->x - 100.0f) < 1.0f, "starts at waypoint 0");

    // Reaching within reachRadius advances to waypoint 1
    const auto wp1 = Nav::AdvanceWaypoint({ 90.0f, 10.0f, 100.0f }, state, 80.0f);
    Check(wp1.has_value() && std::abs(wp1->x - 300.0f) < 1.0f, "advances past reached waypoint 0");

    // Jumping closer to waypoint 2 skips waypoint 1 cleanly
    const auto wp2 = Nav::AdvanceWaypoint({ 510.0f, 0.0f, 100.0f }, state, 80.0f);
    Check(wp2.has_value() && std::abs(wp2->x - 600.0f) < 1.0f, "skips ahead when closer to next waypoint");

    // Reaching final waypoint completes path
    const auto done = Nav::AdvanceWaypoint({ 580.0f, 0.0f, 100.0f }, state, 80.0f);
    Check(!done.has_value(), "returns nullopt once all waypoints reached");
  }

  void TestVerticalVaultSoarsOverObstacleWhenCeilingOpen()
  {
    const Flight::Vec3 pos{ 0.0f, 0.0f, 120.0f };
    const Flight::Vec3 fwd{ 0.0f, 1.0f, 0.0f };
    const Flight::Vec3 goal{ 0.0f, 900.0f, 120.0f };
    const Flight::Vec3 goalDir{ 0.0f, 1.0f, 0.0f };

    Nav::AvoidanceParams params{};
    params.verticalVaultEnabled = true;
    params.vaultMinCeiling = 170.0f;

    // Obstacle straight ahead blocking LOS, but sky/ceiling is wide open above it
    auto samples = MakeOpenSamples(fwd, goalDir);
    samples[0].hit = true;
    samples[0].hitFraction = 0.28f;
    samples[0].hitNormal = { 0.0f, -1.0f, 0.0f };
    samples[Nav::kProbeCount - 1].hit = true;
    samples[Nav::kProbeCount - 1].hitFraction = 0.28f;

    Nav::VerticalVaultProbe openSky{
      .ceilingClearance = 500.0f,
      .vaultArcHitFraction = 1.0f,
      .overTopHitFraction = 0.95f,
      .hasVaultSample = true
    };

    Nav::AvoidanceState state{};
    const auto out = Nav::EvaluateContextSteering(
      pos, fwd, goal, false, 450.0f, samples, params, state, 0.05f,
      120.0f, 900.0f, false, 1200.0f, 240.0f, openSky);
    Check(out.avoiding && out.maneuver == Nav::AvoidanceManeuver::VerticalVault,
      "open sky above obstacle engages VerticalVault maneuver");
    Check(out.direction.z >= 0.40f, "VerticalVault pitches cleanly upward over obstacle");

    // Same obstacle under a low cave ceiling -> must NOT vault into ceiling; steers around horizontally
    Nav::VerticalVaultProbe lowCeiling{
      .ceilingClearance = 95.0f,
      .vaultArcHitFraction = 1.0f,
      .overTopHitFraction = 0.95f,
      .hasVaultSample = true
    };
    Nav::AvoidanceState caveState{};
    const auto caveOut = Nav::EvaluateContextSteering(
      pos, fwd, goal, false, 450.0f, samples, params, caveState, 0.05f,
      120.0f, 900.0f, false, 1200.0f, 240.0f, lowCeiling);
    Check(caveOut.maneuver != Nav::AvoidanceManeuver::VerticalVault,
      "low ceiling suppresses VerticalVault and keeps bird beneath roof");
  }

  void TestDubinsTurnCircleOvershootAndReentry()
  {
    const float rMin = Nav::ComputeTurnRadius(1400.0f, 240.0f);
    Check(rMin > 300.0f && rMin < 360.0f, "ComputeTurnRadius matches v / omega_max (~334 u)");

    const Flight::Vec3 pos{ 0.0f, 0.0f, 150.0f };
    const Flight::Vec3 fwd{ 0.0f, 1.0f, 0.0f };
    // Right turning circle center is at (+334, 0); a goal at (+300, 30) sits strictly inside it!
    const Flight::Vec3 insideGoal{ 300.0f, 30.0f, 150.0f };
    const Flight::Vec3 outsideGoal{ 300.0f, 520.0f, 150.0f };
    Check(Nav::IsInsideTurningCircle(pos, fwd, insideGoal, rMin),
      "target sharply off-axis at ~1*R_min is detected inside minimum turning circle");
    Check(!Nav::IsInsideTurningCircle(pos, fwd, outsideGoal, rMin),
      "target well ahead of turning circle is kinematically reachable");

    Nav::AvoidanceParams params{};
    params.dubinsOvershootEnabled = true;
    params.dubinsTurnMargin = 1.05f;
    params.diveDistance = 260.0f;

    const Flight::Vec3 goalDir = (insideGoal - pos).Normalized().value();
    const auto openSamples = MakeOpenSamples(fwd, goalDir);
    Nav::AvoidanceState state{};

    // Given target inside turning circle beyond diveDistance -> bird extends forward cleanly
    const auto ext = Nav::EvaluateContextSteering(
      pos, fwd, insideGoal, true, 450.0f, openSamples, params, state, 0.05f,
      150.0f, 301.5f, true, 1400.0f, 240.0f);
    Check(ext.avoiding && ext.maneuver == Nav::AvoidanceManeuver::DubinsExtend,
      "off-axis target inside turning circle triggers DubinsExtend overshoot");
    Check(ext.direction.Dot(fwd) > 0.85f,
      "DubinsExtend flies straight forward along clear tangent to open turning room");

    // After extending forward (+400 in Y), target exits turning circle -> releases into clean turn onto target
    const Flight::Vec3 extendedPos{ 0.0f, 420.0f, 150.0f };
    const Flight::Vec3 reentryGoalDir = (insideGoal - extendedPos).Normalized().value();
    const auto reentrySamples = MakeOpenSamples(fwd, reentryGoalDir);
    const auto reentry = Nav::EvaluateContextSteering(
      extendedPos, fwd, insideGoal, true, 450.0f, reentrySamples, params, state, 0.05f,
      150.0f, Flight::Distance(extendedPos, insideGoal), true, 1400.0f, 240.0f);
    Check(reentry.maneuver == Nav::AvoidanceManeuver::None,
      "once target exits turning circle, DubinsExtend releases for crisp re-entry turn");
  }

  void TestWallAwareNavOrbitAndHavokClamp()
  {
    // 1. Bounded BFS from player's triangle stays strictly inside the connected room and never jumps across a wall.
    std::unordered_map<std::uint64_t, Nav::NavOrbitNode> graph;
    const Nav::NavNodeId roomA0{ 10u, 0u };
    const Nav::NavNodeId roomA1{ 10u, 1u };
    const Nav::NavNodeId roomA2{ 10u, 2u };
    const Nav::NavNodeId roomB0{ 10u, 9u };  // Adjacent physically across wall (-50, 0), NOT connected by edge

    Nav::NavOrbitNode nA0{};
    nA0.centroid = { 30.0f, 0.0f, 0.0f };
    nA0.safePoint = { 50.0f, 0.0f, 0.0f };
    nA0.touchesBoundary = true;
    nA0.neighbors[0] = roomA1;
    nA0.neighbors[1] = roomA2;
    nA0.neighborCount = 2;

    Nav::NavOrbitNode nA1{};
    nA1.centroid = { 220.0f, 180.0f, 0.0f };
    nA1.safePoint = { 220.0f, 180.0f, 0.0f };
    nA1.touchesBoundary = false;
    nA1.neighbors[0] = roomA0;
    nA1.neighborCount = 1;

    Nav::NavOrbitNode nA2{};
    nA2.centroid = { 220.0f, -180.0f, 0.0f };
    nA2.safePoint = { 220.0f, -180.0f, 0.0f };
    nA2.touchesBoundary = false;
    nA2.neighbors[0] = roomA0;
    nA2.neighborCount = 1;

    Nav::NavOrbitNode nB0{};
    nB0.centroid = { -50.0f, 0.0f, 0.0f };
    nB0.safePoint = { -50.0f, 0.0f, 0.0f };
    nB0.touchesBoundary = true;
    nB0.neighborCount = 0;

    graph[Nav::PackNavNodeKey(roomA0)] = nA0;
    graph[Nav::PackNavNodeKey(roomA1)] = nA1;
    graph[Nav::PackNavNodeKey(roomA2)] = nA2;
    graph[Nav::PackNavNodeKey(roomB0)] = nB0;

    const auto area = Nav::CollectReachableNavOrbitArea(
      roomA0,
      { 15.0f, 0.0f, 0.0f },
      400.0f,
      32u,
      [&](Nav::NavNodeId id) -> std::optional<Nav::NavOrbitNode> {
        if (const auto it = graph.find(Nav::PackNavNodeKey(id)); it != graph.end()) {
          return it->second;
        }
        return std::nullopt;
      });

    Check(area.size() == 3u, "NavMesh orbit BFS visits all 3 connected room triangles and skips disconnected room behind wall");
    for (const auto& c : area) {
      Check(c.position.x > 0.0f, "NavMesh orbit BFS never leaks behind solid wall at x=0");
    }

    // 2. Adaptive NavMesh orbit shifts center into the open room and reverses direction when forward arc hits the wall.
    const Flight::Vec3 playerAtWall{ 10.0f, 0.0f, 0.0f };
    std::vector<Nav::PatrolOrbitCandidate> eastRoom;
    for (float x = 30.0f; x <= 430.0f; x += 100.0f) {
      for (float y = -280.0f; y <= 280.0f; y += 140.0f) {
        eastRoom.push_back(Nav::PatrolOrbitCandidate{
          .position = { x, y, 0.0f },
          .touchesBoundary = (x <= 40.0f)
        });
      }
    }

    // Bird sits near the northern wall boundary; CCW (+1) pushes further west into the wall (x < 0),
    // while CW (-1) sweeps cleanly east into the open room.
    const Flight::Vec3 birdNearWall{ 40.0f, 260.0f, 160.0f };
    const auto adaptive = Nav::ComputeAdaptiveNavOrbitPoint(
      birdNearWall, playerAtWall, 350.0f, 160.0f, 1, 0.0f, eastRoom);
    Check(adaptive.shiftedCenter, "adaptive NavMesh orbit shifts center away from wall into open room");
    Check(adaptive.targetPoint.x > playerAtWall.x + 20.0f,
      "adaptive NavMesh orbit keeps target point strictly inside open room");
    Check(adaptive.reversedDirection && adaptive.orbitDirection == -1,
      "adaptive NavMesh orbit reverses onto open semicircle when forward CCW arc hits wall");

    // Cooldown hysteresis prevents flipping while reverseCooldown > 0
    const auto cooled = Nav::ComputeAdaptiveNavOrbitPoint(
      birdNearWall, playerAtWall, 350.0f, 160.0f, 1, 0.5f, eastRoom);
    Check(!cooled.reversedDirection && cooled.orbitDirection == 1,
      "adaptive NavMesh orbit respects reverseCooldown hysteresis");

    // 3. Havok wall pullback, semicircle reversal, and ceiling clamping
    const Flight::Vec3 anchor{ 0.0f, 0.0f, 160.0f };
    const Flight::Vec3 desired{ -400.0f, 0.0f, 160.0f };
    const Flight::Vec3 altOpen{ 400.0f, 0.0f, 160.0f };

    // Close wall (hit at 100 u, margin 80 u -> safeDist = 20 u < threshold) while opposite arc is open -> reverses
    const auto revHavok = Nav::ApplyHavokOrbitWallAndCeiling(
      anchor,
      desired,
      altOpen,
      Nav::HavokOrbitWallProbe{ true, 0.25f, { 1.0f, 0.0f, 0.0f } },
      Nav::HavokOrbitWallProbe{ false, 1.0f, {} },
      140.0f,  // low cave ceiling at z=140
      0.0f,
      400.0f,
      80.0f,
      40.0f,
      1,
      0.0f);
    Check(revHavok.reversedDirection && revHavok.orbitDirection == -1,
      "Havok orbit reverses onto open semicircle when close wall blocks primary arc");
    Check(revHavok.targetPoint.x > 350.0f, "reversed Havok orbit selects open opposite arc");
    Check(std::abs(revHavok.targetPoint.z - 100.0f) < 1.0f,
      "Havok orbit clamps target altitude cleanly beneath low cave ceiling (140 - 40 = 100)");

    // Moderate wall (hit at 320 u, margin 80 u -> safeDist = 240 u >= threshold) -> pulls back without reversing
    const auto pullHavok = Nav::ApplyHavokOrbitWallAndCeiling(
      anchor,
      desired,
      altOpen,
      Nav::HavokOrbitWallProbe{ true, 0.80f, { 1.0f, 0.0f, 0.0f } },
      Nav::HavokOrbitWallProbe{ false, 1.0f, {} },
      std::nullopt,
      0.0f,
      400.0f,
      80.0f,
      40.0f,
      1,
      0.0f);
    Check(!pullHavok.reversedDirection && pullHavok.orbitDirection == 1,
      "moderate wall pulls orbit point inward without unnecessary direction flip");
    Check(std::abs(pullHavok.targetPoint.x - (-240.0f)) < 1.0f,
      "moderate wall pullback places target at hitDist - wallMargin");
  }

  void TestAvoidanceStateResetAndRepathFlag()
  {
    Nav::AvoidanceState st{};
    st.orbitDirection = -1;
    st.hasAttemptedPath = true;
    st.repathCooldown = 0.30f;
    st.navWaypoints.push_back({ 10.0f, 20.0f, 30.0f });

    st.ClearPath();
    Check(st.navWaypoints.empty() && st.hasAttemptedPath && std::abs(st.repathCooldown - 0.30f) < 1.0e-4f,
      "ClearPath keeps hasAttemptedPath and repathCooldown so unreachable targets respect throttle");

    st.Reset(true);
    Check(st.orbitDirection == -1 && !st.hasAttemptedPath,
      "Reset(true) preserves swarm orbitDirection while clearing navigation state");

    st.Reset(false);
    Check(st.orbitDirection == 1, "Reset(false) restores default orbitDirection");
  }
}

int main()
{
  TestClearLosFliesDirectly();
  TestWallAheadSelectsLeftDoorway();
  TestSymmetricPillarDoesNotOscillate();
  TestLowWallClimbsOver();
  TestGroundClearancePriorityAndTerminalDive();
  TestFireballFlightAndGroundSkimNoTopMagnet();
  TestNavMeshLShapedCorridorPath();
  TestNavMeshCrossMeshPortal();
  TestNavMeshUnreachableBoundedAndPartialProgress();
  TestClairvoyanceFunnelPullsStraightThroughWideCorridorAndRoundsCorners();
  TestNavMeshPreferredCorridorTakesCenterPath();
  TestAdvanceWaypointProgressesAndSkips();
  TestVerticalVaultSoarsOverObstacleWhenCeilingOpen();
  TestDubinsTurnCircleOvershootAndReentry();
  TestWallAwareNavOrbitAndHavokClamp();
  TestAvoidanceStateResetAndRepathFlag();

  if (failures != 0) {
    std::fprintf(stderr, "NavigationTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("NavigationTests: all contracts passed");
  return 0;
}
