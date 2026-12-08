#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

import Firebird.EventBus;
import Firebird.FlightMath;
import Firebird.Guardian;
import Firebird.ProjectileModes;
import Firebird.Swarm;

namespace
{
  namespace F = Firebird::Flight;
  namespace Sw = Firebird::Swarm;

  int failures = 0;

  void Check(bool condition, std::string_view label)
  {
    if (!condition) {
      std::fprintf(stderr, "FAIL: %.*s\n", static_cast<int>(label.size()), label.data());
      ++failures;
    }
  }

  bool Near(float a, float b, float eps = 1.0e-3f)
  {
    return std::abs(a - b) <= eps;
  }

  void TestPlayerTransitionReset()
  {
    using F::SessionReset;
    F::SessionResetSignal signal;
    Check(signal.Consume() == SessionReset::None, "normal frames have no pending session reset");

    signal.Request(SessionReset::LocationChange);
    signal.Request(SessionReset::LocationChange);
    Check(signal.Consume() == SessionReset::LocationChange &&
          signal.Consume() == SessionReset::None, "duplicate location events request one cleanup");

    signal.Request(SessionReset::PlayerDeath);
    signal.Request(SessionReset::LocationChange);
    Check(signal.Consume() == SessionReset::PlayerDeath &&
          signal.Consume() == SessionReset::None, "death and location events coalesce without blocking later frames");
    signal.Request(SessionReset::LocationChange);
    Check(signal.Consume() == SessionReset::LocationChange, "later location changes can request independent cleanup");
  }

  void TestProjectileModePublication()
  {
    // Given simultaneous tracked casts and a vanilla projectile
    // When the main thread publishes their modes
    // Then each worker lookup uses its own scale, including zero gravity
    F::ProjectileModeSnapshot modes;
    constexpr std::array firstFrame{ F::ProjectileMode{ 0xFF000001, 0.0f }, F::ProjectileMode{ 0xFF000002, 0.5f } };
    modes.Publish(firstFrame);
    Check(modes.FindGravityScale(0xFF000001) == 0.0f, "tracked zero gravity is distinct from an absent projectile");
    Check(modes.FindGravityScale(0xFF000002) == 0.5f, "second tracked cast has its own gravity scale");
    Check(!modes.FindGravityScale(0xFF000003), "untracked missile uses engine defaults");

    constexpr std::array nextFrame{ F::ProjectileMode{ 0xFF000002, 1.0f } };
    modes.Publish(nextFrame);
    Check(!modes.FindGravityScale(0xFF000001), "finished projectile is dropped from the new snapshot");
    Check(modes.FindGravityScale(0xFF000002) == 1.0f, "live profile change appears in the next snapshot");

    modes.Publish({});
    Check(!modes.FindGravityScale(0xFF000002), "session reset clears worker-visible state");
  }

  void TestAnglesAndDirections()
  {
    // Given north (+Y), east (+X), and straight down (-Z) directions
    // When converted to Skyrim Euler angles and back
    // Then directions round-trip and straight down has pitch +90 deg
    const F::Vec3 north{ 0.0f, 1.0f, 0.0f };
    const auto northAngles = F::AnglesFromDirection(north);
    Check(Near(northAngles.pitch, 0.0f), "north pitch is zero");
    Check(Near(northAngles.yaw, 0.0f), "north yaw is zero");

    const F::Vec3 east{ 1.0f, 0.0f, 0.0f };
    const auto eastAngles = F::AnglesFromDirection(east);
    Check(Near(eastAngles.pitch, 0.0f), "east pitch is zero");
    Check(Near(eastAngles.yaw, F::kHalfPi), "east yaw is +pi/2");

    const auto downAngles = F::StraightDownAngles(0.5f);
    const auto downDir = F::DirectionFromAngles(downAngles.yaw, downAngles.pitch);
    Check(Near(downAngles.pitch, F::kHalfPi), "straight down pitch is +pi/2");
    Check(Near(downDir.z, -1.0f), "straight down direction points along -Z");

    const F::Vec3 diag = F::Vec3{ 0.4f, 0.7f, 0.55f }.Normalized().value();
    const auto diagAngles = F::AnglesFromDirection(diag);
    const auto roundTrip = F::DirectionFromAngles(diagAngles.yaw, diagAngles.pitch);
    Check(Near(diag.x, roundTrip.x) && Near(diag.y, roundTrip.y) && Near(diag.z, roundTrip.z), "direction round-trips through angles");
    Check(diagAngles.pitch < 0.0f, "upward +Z direction has negative Skyrim pitch");
  }

  void TestLaunchPhaseAndPitchOffset()
  {
    // Default FlightParams must fly level on launch with smooth fireball-like homing defaults
    const F::FlightParams defaultParams{};
    Check(Near(defaultParams.launchPitchOffsetDeg, 0.0f), "default launchPitchOffsetDeg is 0.0 (level cast)");
    Check(Near(defaultParams.launchDelay, 0.22f), "default launchDelay is 0.22s");
    Check(Near(defaultParams.turnRateDegPerSec, 125.0f), "default turnRateDegPerSec is 125 deg/s (smooth homing)");
    Check(Near(defaultParams.meleeEngageDistance, 260.0f), "default meleeEngageDistance is 260 u");
    Check(Near(defaultParams.meleeTurnMultiplier, 1.60f), "default meleeTurnMultiplier is 1.60x");

    // Given a horizontal launch along +Y with launchPitchOffsetDeg = -18 and launchDelay = 0.25s
    // When initialized and stepped for 0.10s
    // Then velocity pitches upward (+Z > 0) and phase stays Launch without homing turn
    F::FlightParams params{};
    params.launchDelay = 0.25f;
    params.launchPitchOffsetDeg = -18.0f;
    params.turnRateDegPerSec = 180.0f;

    F::FlightController controller;
    const auto init = controller.Initialize({ 0.0f, 1000.0f, 0.0f }, params);
    Check(init.phase == F::FlightPhase::Launch, "starts in Launch phase");
    Check(!init.wantsTarget, "does not seek target during Launch");
    Check(init.velocity.z > 250.0f, "negative launchPitchOffsetDeg pitches upward (+Z)");
    Check(Near(init.velocity.Length(), 1000.0f, 1.0f), "launch pitch preserves initial speed");

    // Target is to the right (+X), but during Launch the bird must ignore it
    const auto midLaunch = controller.Step(0.10f, { 0.0f, 100.0f, 30.0f }, init.velocity, F::Vec3{ 1000.0f, 100.0f, 0.0f }, params);
    Check(midLaunch.phase == F::FlightPhase::Launch, "remains in Launch before launchDelay");
    Check(Near(midLaunch.direction.x, init.direction.x), "does not steer toward target during Launch");

    // After crossing launchDelay, enters Homing and starts turning toward +X
    const auto enterHoming = controller.Step(0.20f, { 0.0f, 200.0f, 60.0f }, midLaunch.velocity, F::Vec3{ 1000.0f, 200.0f, 60.0f }, params);
    Check(enterHoming.phase == F::FlightPhase::Homing, "transitions to Homing once launchDelay elapses");
    Check(enterHoming.wantsTarget, "requests target in Homing phase");
    Check(enterHoming.direction.x > 0.1f, "begins turning toward target in Homing phase");
  }

  void TestTurnRateClampingAndOppositeTarget()
  {
    // Given a bird flying north (+Y) with turnRate = 90 deg/sec and target due east (+X)
    // When stepped by 0.25s (max turn = 22.5 deg)
    // Then angle turned is clamped to 22.5 deg
    F::FlightParams params{};
    params.launchDelay = 0.0f;
    params.launchPitchOffsetDeg = 0.0f;
    params.turnRateDegPerSec = 90.0f;
    params.accelerateToSpeed = 0.0f;

    F::FlightController controller;
    const auto init = controller.Initialize({ 0.0f, 1000.0f, 0.0f }, params);
    Check(init.phase == F::FlightPhase::Homing, "zero launchDelay starts directly in Homing");

    const auto step = controller.Step(0.25f, { 0.0f, 0.0f, 0.0f }, init.velocity, F::Vec3{ 1000.0f, 0.0f, 0.0f }, params);
    const float turnedRad = std::acos(std::clamp(init.direction.Dot(step.direction), -1.0f, 1.0f));
    const float expectedRad = 22.5f * F::kDegToRad;
    Check(Near(turnedRad, expectedRad, 1.0e-3f), "angular turn is strictly bounded by turnRateDegPerSec * dt");

    F::FlightController slower;
    auto slowParams = params;
    slowParams.turnRateDegPerSec = 45.0f;
    const auto slowInit = slower.Initialize(init.velocity, slowParams);
    const auto slowStep = slower.Step(0.25f, {}, slowInit.velocity, F::Vec3{ 1000.0f, 0.0f, 0.0f }, slowParams);
    Check(Near(std::acos(init.direction.Dot(slowStep.direction)), expectedRad / 2),
      "a second cast with half the turn rate traces a shallower arc");

    // Opposite target (-Y) must still rotate cleanly without NaN or zero-axis failure
    const auto reverseStep = controller.Step(0.25f, { 0.0f, 0.0f, 0.0f }, { 0.0f, 1000.0f, 0.0f }, F::Vec3{ 0.0f, -1000.0f, 0.0f }, params);
    Check(std::isfinite(reverseStep.direction.x) && std::isfinite(reverseStep.direction.y) && std::isfinite(reverseStep.direction.z),
      "180-degree opposite target produces finite direction");
    Check(Near(reverseStep.direction.Length(), 1.0f, 1.0e-3f), "180-degree turn preserves unit direction");
    const float reverseTurn = std::acos(std::clamp(F::Vec3{ 0.0f, 1.0f, 0.0f }.Dot(reverseStep.direction), -1.0f, 1.0f));
    Check(Near(reverseTurn, expectedRad, 1.0e-3f), "180-degree turn advances by maxTurnRad");
  }

  void TestAccelerationAndTermination()
  {
    // Given initial speed 800 and accelerateToSpeed = 1400 with maxFlightTime = 1.0s
    // When stepped repeatedly
    // Then speed ramps smoothly to 1400 and terminates on Expired at 1.0s
    F::FlightParams params{};
    params.launchDelay = 0.0f;
    params.launchPitchOffsetDeg = 0.0f;
    params.accelerateToSpeed = 1400.0f;
    params.accelerationPerSec = 1200.0f;
    params.maxFlightTime = 1.0f;
    params.noTargetTimeout = 0.0f;

    F::FlightController controller;
    auto state = controller.Initialize({ 0.0f, 800.0f, 0.0f }, params);
    state = controller.Step(0.25f, { 0.0f, 0.0f, 0.0f }, state.velocity, std::nullopt, params);
    Check(Near(state.velocity.Length(), 1100.0f, 1.0f), "accelerates smoothly at accelerationPerSec");

    state = controller.Step(0.50f, { 0.0f, 300.0f, 0.0f }, state.velocity, std::nullopt, params);
    Check(Near(state.velocity.Length(), 1400.0f, 1.0f), "clamps speed at accelerateToSpeed");

    state = controller.Step(0.30f, { 0.0f, 900.0f, 0.0f }, state.velocity, std::nullopt, params);
    Check(state.Finished() && state.finishReason == F::FinishReason::Expired, "finishes with Expired after maxFlightTime");

    // Stopped projectile detection
    F::FlightController stoppedCtrl;
    const auto stoppedInit = stoppedCtrl.Initialize({ 0.0f, 1000.0f, 0.0f }, params);
    const auto stopped = stoppedCtrl.Step(0.05f, { 0.0f, 0.0f, 0.0f }, { 0.0f, 10.0f, 0.0f }, std::nullopt, params);
    Check(stoppedInit.phase == F::FlightPhase::Homing && stopped.Finished() && stopped.finishReason == F::FinishReason::Stopped,
      "speed below minSpeedThreshold finishes with Stopped");
  }

  void TestNoTargetTimeout()
  {
    // Given noTargetTimeout = 3.0s and maxFlightTime = 8.0s
    // When flying without a locked target for 3.0s (even if ground-clearance steer aimPoint is supplied)
    // Then finishes with NoTargetTimeout at 3.0s; acquiring a target resets the timer
    F::FlightParams params{};
    params.launchDelay = 0.0f;
    params.launchPitchOffsetDeg = 0.0f;
    params.maxFlightTime = 8.0f;
    params.noTargetTimeout = 3.0f;

    F::FlightController ctrl;
    auto state = ctrl.Initialize({ 0.0f, 1000.0f, 0.0f }, params);
    for (int i = 0; i < 29; ++i) {
      // Simulate ground-clearance aim override with hasLockedTargetOverride = false
      state = ctrl.Step(0.10f, { 0.0f, static_cast<float>(i) * 100.0f, 50.0f }, state.velocity,
        F::Vec3{ 0.0f, static_cast<float>(i + 4) * 100.0f, 200.0f }, params, std::nullopt, false);
      Check(!state.Finished(), "does not expire before 3.0s without target");
    }
    state = ctrl.Step(0.15f, { 0.0f, 3000.0f, 50.0f }, state.velocity, std::nullopt, params, std::nullopt, false);
    Check(state.Finished() && state.finishReason == F::FinishReason::NoTargetTimeout,
      "expires with NoTargetTimeout once 3.0s elapse without locked target");

    // Acquiring target at 2.5s resets timeWithoutTarget
    F::FlightController resetCtrl;
    auto s2 = resetCtrl.Initialize({ 0.0f, 1000.0f, 0.0f }, params);
    s2 = resetCtrl.Step(2.5f, { 0.0f, 0.0f, 0.0f }, s2.velocity, std::nullopt, params);
    Check(!s2.Finished() && Near(resetCtrl.TimeWithoutTarget(), 2.5f), "tracks timeWithoutTarget accurately");
    s2 = resetCtrl.Step(0.1f, { 0.0f, 100.0f, 0.0f }, s2.velocity, F::Vec3{ 1000.0f, 100.0f, 0.0f }, params);
    Check(!s2.Finished() && s2.direction.x > 0.1f && Near(resetCtrl.TimeWithoutTarget(), 0.0f),
      "a late off-axis target starts the turn and resets the no-target timer");
    s2 = resetCtrl.Step(2.0f, { 0.0f, 300.0f, 0.0f }, s2.velocity, std::nullopt, params);
    Check(!s2.Finished(), "survives past 3.0s total flight time after target lock reset");
  }

  void TestPlayerCombatFlightTimeouts()
  {
    F::FlightParams params{};
    params.launchDelay = 0.0f;
    constexpr F::Vec3 position{};
    constexpr F::Vec3 velocity{ 0.0f, 1400.0f, 0.0f };
    F::FlightController controller;
    controller.Initialize(velocity, params);

    // A combat can last past both flight limits without an available hostile.
    const auto waiting = controller.Step(4.0f, position, velocity, std::nullopt, params,
      std::nullopt, false, false, false, true);
    Check(!waiting.Finished() && controller.TimeWithoutTarget() > params.noTargetTimeout,
      "player combat keeps an untargeted projectile past the no-target timeout");
    const auto extended = controller.Step(5.0f, position, velocity, std::nullopt, params,
      std::nullopt, false, false, false, true);
    Check(!extended.Finished() && controller.Elapsed() > params.maxFlightTime,
      "player combat keeps an untargeted projectile past the flight time limit");

    // A combat target farther than searchRadius from the bird is still a real homing target.
    const F::Vec3 remoteTarget{ params.searchRadius + 500.0f, 0.0f, 0.0f };
    const auto attacking = controller.Step(0.1f, position, velocity, remoteTarget, params,
      remoteTarget.Length(), true, false, false, true);
    Check(!attacking.Finished() && attacking.direction.x > 0.0f && Near(controller.TimeWithoutTarget(), 0.0f),
      "late player-centered lock turns the projectile and clears time without a target");
    const auto ended = controller.Step(0.1f, position, attacking.velocity, remoteTarget, params);
    Check(ended.Finished() && ended.finishReason == F::FinishReason::Expired,
      "elapsed flight time applies once player combat ends");

    controller.Initialize(velocity, params);
    controller.Step(4.0f, position, velocity, std::nullopt, params, std::nullopt, false, false, false, true);
    const auto lost = controller.Step(0.1f, position, velocity, std::nullopt, params);
    Check(lost.Finished() && lost.finishReason == F::FinishReason::NoTargetTimeout,
      "time without a target applies once player combat ends before the flight limit");
  }

  void TestExtendedFlightRange()
  {
    F::ExtendedFlightRange range;
    float nativeRange = 12000.0f;
    range.Maintain(nativeRange, 1000.0f);
    Check(Near(nativeRange, 12000.0f) && !range.HasExtension(), "combat flight keeps sufficient native range");
    range.Maintain(nativeRange, 9000.0f);
    Check(nativeRange > 12000.0f && range.HasExtension(), "combat flight extends range before engine expiration");
    const float firstExtension = nativeRange;
    range.Maintain(nativeRange, 19000.0f);
    Check(nativeRange > firstExtension, "combat flight refreshes the range during a long pursuit");
    range.Restore(nativeRange);
    Check(Near(nativeRange, 12000.0f) && !range.HasExtension(), "end of combat or session restores the original range");

    range.Maintain(nativeRange, 9000.0f);
    nativeRange = 28000.0f;
    range.Restore(nativeRange);
    Check(Near(nativeRange, 28000.0f) && !range.HasExtension(), "range restore preserves a newer external value");
  }

  void TestPlayerFlightModes()
  {
    const auto timed = F::EvaluatePlayerFlight(F::PlayerFlightMode::Timed, true);
    Check(!timed.keepFlying && !timed.huntHostiles, "timed mode preserves ordinary flight even in player combat");
    const auto combatIdle = F::EvaluatePlayerFlight(F::PlayerFlightMode::Combat, false);
    Check(!combatIdle.keepFlying && !combatIdle.huntHostiles, "combat mode uses ordinary flight outside combat");
    const auto combatActive = F::EvaluatePlayerFlight(F::PlayerFlightMode::Combat, true);
    Check(combatActive.keepFlying && combatActive.huntHostiles, "combat mode hunts and keeps flying during combat");
    const auto patrolIdle = F::EvaluatePlayerFlight(F::PlayerFlightMode::Patrol, false);
    Check(patrolIdle.keepFlying && !patrolIdle.huntHostiles, "patrol mode keeps flying outside combat with ordinary targeting");
    const auto patrolActive = F::EvaluatePlayerFlight(F::PlayerFlightMode::Patrol, true);
    Check(patrolActive.keepFlying && patrolActive.huntHostiles, "patrol mode switches to hunting when combat starts");
  }

  void TestPlayerPatrolSlots()
  {
    F::BirdSlots slots;
    for (std::uint32_t key = 1u; key <= 5u; ++key) {
      slots.Observe(key, static_cast<float>(key), true);
    }
    Check(slots.HasRoom(6u, 5u, 16u), "sixth player patrol fits");
    slots.Observe(6u, 20.0f, false);
    Check(!slots.HasRoom(6u, 6u, 16u) && slots.KeyToRetire() == 5u,
      "seventh player patrol replaces the oldest waiting one before an older attacker");
    Check(!slots.HasRoom(7u, 16u, 16u), "overall projectile limit also applies to patrol admission");
    Check(!slots.HasRoom(7u, 6u, 16u, 1u), "a pending guardian reserves a place in the shared bird limit");

    F::BirdSlots attacking;
    attacking.Observe(8u, 15.0f, false);
    attacking.Observe(7u, 15.0f, false);
    attacking.Observe(9u, 2.0f, false);
    Check(attacking.KeyToRetire() == 7u, "oldest attacker is chosen deterministically when none are waiting");

    const F::BirdSlots empty;
    Check(!empty.HasRoom(6u, 16u, 16u) && !empty.KeyToRetire(),
      "other projectiles filling every slot cannot be retired to admit a patrol");
  }

  void TestGuardianCadenceAndLimit()
  {
    namespace G = Firebird::Guardian;
    G::Cadence clock;
    Check(!clock.Advance(10u, 0.0f) && !clock.Advance(10u, 2.95f),
      "a new enhancement waits three seconds for its first guardian");
    Check(clock.Advance(10u, 3.0f) && !clock.Advance(10u, 3.1f) && clock.Advance(10u, 6.0f),
      "a live enhancement issues one guardian per three-second interval");
    Check(clock.Advance(10u, 13.0f) && !clock.Advance(10u, 13.1f),
      "a skipped interval can issue only one guardian on resumption");
    Check(!clock.Advance(11u, 0.1f) && !clock.Advance(11u, 2.99f) && clock.Advance(11u, 3.1f),
      "recasting the same enhancement starts a fresh interval");
    clock = {};
    Check(!clock.Advance(11u, 10.0f) && clock.Advance(11u, 12.0f),
      "discovering an active enhancement after load does not replay past intervals");

    G::Cadence customClock;
    Check(!customClock.Advance(20u, 0.0f, 1.5f) && !customClock.Advance(20u, 1.45f, 1.5f) &&
            customClock.Advance(20u, 1.5f, 1.5f) && !customClock.Advance(20u, 2.95f, 1.5f) &&
            customClock.Advance(20u, 3.0f, 1.5f),
      "custom guardian spawnInterval controls cadence ticks deterministically");

    Check(G::EffectiveBirdLimit(3.9f, 6u, 16u) == 3u && G::EffectiveBirdLimit(0.0f, 6u, 16u) == 1u,
      "the live global selects whole bird slots and has a minimum of one");
    Check(G::EffectiveBirdLimit(100.0f, 6u, 16u) == 16u &&
            G::EffectiveBirdLimit(std::nullopt, 4u, 16u) == 4u &&
            G::EffectiveBirdLimit(std::numeric_limits<float>::quiet_NaN(), 4u, 16u) == 4u,
      "the global is bounded by the overall limit and invalid or missing values use the INI");
  }

  void TestPlayerPatrolThenAttack()
  {
    // Given a moving player out of combat, an outward cast returns and circles in the area.
    constexpr float dt = 1.0f / 60.0f;
    F::FlightParams params{};
    params.launchDelay = 0.0f;
    params.playerFlightMode = F::PlayerFlightMode::Patrol;
    const auto peaceful = F::EvaluatePlayerFlight(params.playerFlightMode, false);
    F::FlightController controller;
    F::Vec3 position{ 4000.0f, 0.0f, 160.0f };
    F::Vec3 velocity{ 1400.0f, 0.0f, 0.0f };
    controller.Initialize(velocity, params);

    float maxHoldingDistance = 0.0f;
    float minHoldingDistance = std::numeric_limits<float>::infinity();
    float minHoldingHeight = std::numeric_limits<float>::infinity();
    float maxHoldingHeight = 0.0f;
    for (int frame = 0; frame < 20 * 60; ++frame) {
      const F::Vec3 player{ 60.0f * static_cast<float>(frame) * dt, 0.0f, 0.0f };
      const auto patrolPoint = F::ComputePlayerPatrolPoint(position, player, true);
      const auto step = controller.Step(dt, position, velocity, patrolPoint, params,
        std::nullopt, false, false, false, peaceful.keepFlying);
      velocity = step.velocity;
      position = position + velocity * dt;
      if (frame >= 10 * 60) {
        const float distance = F::Distance(position, player);
        maxHoldingDistance = std::max(maxHoldingDistance, distance);
        minHoldingDistance = std::min(minHoldingDistance, distance);
        const float height = position.z - player.z;
        minHoldingHeight = std::min(minHoldingHeight, height);
        maxHoldingHeight = std::max(maxHoldingHeight, height);
      }
    }

    Check(maxHoldingDistance < 1600.0f && minHoldingDistance > 400.0f,
      "peaceful patrol holds an orbit around the moving player");
    Check(minHoldingHeight > 500.0f && maxHoldingHeight < 620.0f,
      "outdoor patrol climbs and holds close to 560 units above the player");
    const F::Vec3 indoorPlayer{ 1200.0f, 0.0f, 300.0f };
    Check(Near(F::ComputePlayerPatrolPoint(position, indoorPlayer, false).z, indoorPlayer.z + 160.0f),
      "indoor patrol stays at the lower height relative to the player");
    Check(controller.Phase() == F::FlightPhase::Homing && controller.TimeWithoutTarget() > params.maxFlightTime,
      "peaceful patrol survives both timeouts without treating the player as a target");

    // When combat supplies a distant enemy, heading starts turning toward it from the patrol.
    const auto fighting = F::EvaluatePlayerFlight(params.playerFlightMode, true);
    const auto towardEnemy = F::Vec3{ -velocity.y, velocity.x, 0.0f }.Normalized().value();
    const auto enemy = position + towardEnemy * 15000.0f;
    const auto attack = controller.Step(0.2f, position, velocity, enemy, params,
      F::Distance(position, enemy), true, false, false, fighting.keepFlying);
    Check(!attack.Finished() && attack.direction.Dot(towardEnemy) > 0.1f &&
            Near(controller.TimeWithoutTarget(), 0.0f),
      "a distant combat target interrupts a long patrol and starts the attack turn");

    // Once combat and targeting end, the same projectile can return to patrol.
    const auto point = F::ComputePlayerPatrolPoint(position, { 1200.0f, 0.0f, 0.0f }, true);
    const auto resumed = controller.Step(dt, position, attack.velocity, point, params,
      std::nullopt, false, false, false, peaceful.keepFlying);
    Check(!resumed.Finished() && controller.TimeWithoutTarget() > 0.0f,
      "a completed combat search returns a live projectile to peaceful patrol");
  }

  void TestMeleeManeuveringAndEarlyBreakout()
  {
    // Given a melee target 120 units away at 90 degrees off-axis
    // When EngageHomingEarly is called and stepped
    // Then phase switches immediately to Homing, turn rate exceeds base turnRateDegPerSec, and off-axis speed trims down
    F::FlightParams params{};
    params.launchDelay = 0.25f;
    params.launchPitchOffsetDeg = 0.0f;
    params.turnRateDegPerSec = 180.0f;
    params.accelerateToSpeed = 1400.0f;
    params.accelerationPerSec = 4000.0f;
    params.meleeEngageDistance = 360.0f;
    params.meleeTurnMultiplier = 2.5f;
    params.meleeMinSpeed = 650.0f;

    F::FlightController meleeCtrl;
    const auto init = meleeCtrl.Initialize({ 0.0f, 1400.0f, 0.0f }, params);
    Check(init.phase == F::FlightPhase::Launch, "starts in Launch when launchDelay > 0");
    meleeCtrl.EngageHomingEarly();
    Check(meleeCtrl.Phase() == F::FlightPhase::Homing, "EngageHomingEarly switches immediately to Homing");

    const auto meleeStep = meleeCtrl.Step(
      0.10f,
      { 0.0f, 0.0f, 0.0f },
      { 0.0f, 1400.0f, 0.0f },
      F::Vec3{ 120.0f, 0.0f, 0.0f },
      params,
      120.0f,
      true);

    const float baseMaxTurnRad = 180.0f * F::kDegToRad * 0.10f;
    const float actualTurnRad = std::acos(std::clamp(F::Vec3{ 0.0f, 1.0f, 0.0f }.Dot(meleeStep.direction), -1.0f, 1.0f));
    Check(actualTurnRad > baseMaxTurnRad * 1.5f, "melee proximity boosts angular turn rate above base limit");
    Check(meleeStep.velocity.Length() < 1300.0f, "off-axis melee turn moderates speed to prevent orbiting");
  }

  void TestFireTrailDistanceCadence()
  {
    // Given stepDistance = 140 and maxDrops = 5
    // When moving with irregular frame steps
    // Then drops spawn at exact 140-unit intervals and cap at maxDrops
    F::FireTrailTracker tracker;
    tracker.Reset({ 0.0f, 0.0f, 0.0f });

    const auto b1 = tracker.Advance({ 0.0f, 100.0f, 0.0f }, 140.0f, 5);
    Check(b1.count == 0, "no drop before stepDistance reached");

    const auto b2 = tracker.Advance({ 0.0f, 200.0f, 0.0f }, 140.0f, 5);
    Check(b2.count == 1, "one drop emitted on crossing 140");
    Check(Near(b2.positions[0].y, 140.0f, 1.0e-2f), "drop interpolated accurately at y=140");

    // Large step covering 280 and 420
    const auto b3 = tracker.Advance({ 0.0f, 450.0f, 0.0f }, 140.0f, 5);
    Check(b3.count == 2, "two drops emitted across 250-unit segment");
    Check(Near(b3.positions[0].y, 280.0f, 1.0e-2f), "first interpolated drop at y=280");
    Check(Near(b3.positions[1].y, 420.0f, 1.0e-2f), "second interpolated drop at y=420");

    // Push past maxDrops = 5
    const auto b4 = tracker.Advance({ 0.0f, 1000.0f, 0.0f }, 140.0f, 5);
    Check(b4.count == 2 && tracker.DropsEmitted() == 5, "total drops capped at maxDrops");

    const auto b5 = tracker.Advance({ 0.0f, 2000.0f, 0.0f }, 140.0f, 5);
    Check(b5.count == 0 && tracker.DropsEmitted() == 5, "no further drops emitted after maxDrops reached");

    // maxDrops == 0 means unlimited continuous trail over the entire flight
    F::FireTrailTracker unlimited;
    unlimited.Reset({ 0.0f, 0.0f, 0.0f });
    std::size_t emitted = 0;
    for (int i = 1; i <= 50; ++i) {
      emitted += unlimited.Advance({ 0.0f, static_cast<float>(i) * 100.0f, 0.0f }, 140.0f, 0).count;
    }
    Check(emitted == 35 && unlimited.DropsEmitted() == 35,
      "maxDrops=0 emits continuous trail past legacy 24-drop limit (5000 u / 140 u = 35 drops)");
  }

  void TestFireTrailSkipDuringPatrol()
  {
    F::FireTrailTracker tracker;
    tracker.Reset({ 0.0f, 0.0f, 0.0f });
    Check(tracker.Advance({ 150.0f, 0.0f, 0.0f }, 100.0f, 2).count == 1, "initial flight places a trail drop");
    tracker.SkipTo({ 5000.0f, 0.0f, 0.0f });
    Check(tracker.Advance({ 5050.0f, 0.0f, 0.0f }, 100.0f, 2).count == 0,
      "leaving patrol starts a new trail interval without catching up on skipped distance");
    const auto resumed = tracker.Advance({ 5150.0f, 0.0f, 0.0f }, 100.0f, 2);
    Check(resumed.count == 1 && Near(resumed.positions[0].x, 5100.0f) && tracker.DropsEmitted() == 2,
      "trail resumes on the attack path with the original drop budget");
  }

  void TestFireTrailPlacementAlongTurn()
  {
    // Given a bird turning east above a drop in the ground, both legs keep their own X/Y.
    F::FireTrailTracker tracker;
    tracker.Reset({ 0.0f, 0.0f, 180.0f });
    const auto north = tracker.Advance({ 0.0f, 250.0f, 180.0f }, 100.0f, 0);
    const auto east = tracker.Advance({ 200.0f, 250.0f, 180.0f }, 100.0f, 0);
    Check(north.count == 2 && east.count == 2, "fire trail cadence carries through a corner");

    constexpr float clearance = 32.0f;
    const auto beforeTurn = F::ComputeFireTrailOrigin(north.positions[1], 120.0f, clearance);
    const auto acrossSlope = F::ComputeFireTrailOrigin(east.positions[0], 480.0f, clearance);
    const auto fartherDown = F::ComputeFireTrailOrigin(east.positions[1], 600.0f, clearance);
    Check(Near(beforeTurn.x, 0.0f) && Near(beforeTurn.y, 200.0f) && Near(beforeTurn.z, 92.0f),
      "ground drop stays on the northbound path and launches above the local surface");
    Check(Near(acrossSlope.x, 50.0f) && Near(acrossSlope.y, 250.0f) && Near(acrossSlope.z, -268.0f),
      "ground drop follows the eastbound path above the first point on the slope");
    Check(Near(fartherDown.x, 150.0f) && Near(fartherDown.y, 250.0f) && Near(fartherDown.z, -388.0f),
      "a second drop in the same frame uses its own ground height");

    const F::Vec3 sample{ 10.0f, 20.0f, 30.0f };
    const auto skim = F::ComputeFireTrailOrigin(sample, 10.0f, clearance);
    Check(Near(skim.x, sample.x) && Near(skim.y, sample.y) && Near(skim.z, sample.z),
      "a low sample launches down from its existing height");
    const auto noHit = F::ComputeFireTrailOrigin(sample, std::numeric_limits<float>::infinity(), clearance);
    Check(Near(noHit.x, sample.x) && Near(noHit.y, sample.y) && Near(noHit.z, sample.z),
      "a missing ground hit still launches down from the sampled position");
  }

  void TestFireTrailVariableSpeed()
  {
    // Variable speed (slow then fast) produces same total drops over equal total distance
    F::FireTrailTracker slowFast;
    slowFast.Reset({ 0.0f, 0.0f, 0.0f });
    std::size_t total = 0;
    for (int i = 1; i <= 10; ++i) {
      total += slowFast.Advance({ 0.0f, static_cast<float>(i) * 35.0f, 0.0f }, 140.0f, 24).count;
    }
    total += slowFast.Advance({ 0.0f, 700.0f, 0.0f }, 140.0f, 24).count;
    Check(total == 5 && slowFast.DropsEmitted() == 5, "variable speed over 700 units with step 140 emits exactly 5 drops");
  }

  void TestNodeRotation()
  {
    constexpr std::array keys{ 10.0f, 50.0f, -30.0f, -10.0f };
    Check(Near(F::SampleBakedRotation(0.125f, 1.0f, keys), 30.0f * F::kDegToRad) &&
          Near(F::SampleBakedRotation(0.875f, 1.0f, keys), 0.0f) &&
          Near(F::SampleBakedRotation(1.0f, 1.0f, keys), 10.0f * F::kDegToRad),
      "clip interpolates neighboring keys and wraps from last to first");
    const auto spin = [](float elapsed) { return F::SampleNodeRotation(elapsed, 2.0f, std::nullopt); };
    Check(Near(spin(0.0f), 0.0f) && Near(spin(0.125f), F::kHalfPi) && Near(spin(0.5f), 0.0f),
      "spin completes a full turn after one period");
    Check(Near(F::SampleNodeRotation(0.25f, 1.0f, 30.0f), 30.0f * F::kDegToRad) &&
            Near(F::SampleNodeRotation(0.75f, 1.0f, 30.0f), -30.0f * F::kDegToRad),
      "oscillation reaches equal and opposite angles each cycle");
    Check(Near(F::SampleNodeRotation(0.25f, 1.0f, 0.0f), 0.0f),
      "explicit zero amplitude keeps the node at its neutral angle");

    const F::FlightParams params{};
    const F::Vec3 velocity{ 0.0f, 1000.0f, 0.0f };
    F::FlightController coarse;
    F::FlightController fine;
    coarse.Initialize(velocity, params);
    fine.Initialize(velocity, params);
    coarse.Step(0.375f, {}, velocity, std::nullopt, params);
    for (int step = 0; step < 3; ++step) {
      fine.Step(0.125f, {}, velocity, std::nullopt, params);
    }
    Check(Near(spin(coarse.Elapsed()), spin(fine.Elapsed())), "rotation depends on elapsed flight time, not frame count");
    fine.Initialize(velocity, params);
    Check(Near(spin(fine.Elapsed()), 0.0f) && Near(spin(coarse.Elapsed()), 1.5f * F::kPi),
      "a new projectile starts at zero while an earlier cast keeps its phase");
  }

  void TestWingFlapReferenceSequence()
  {
    struct FlightFrame
    {
      float delta;
      float pitchDeg;
      float yawRateDegPerSec;
      bool launch;
    };
    constexpr FlightFrame frames[]{
      { 1.0f / 60.0f, 0.0f, 0.0f, true },
      { 1.0f / 30.0f, -23.0f, 20.0f, false },
      { 0.1f, 0.0f, 138.0f, false },
      { 0.5f, 41.0f, -220.0f, false },
      { 0.0f, 65.0f, 45.0f, false },
      { 1.0f / 60.0f, -5.0f, 0.0f, false }
    };
    // Recorded from the original per-projectile calculation. Values are inner and outer
    // right angles, body bank, phase (all radians), and amplitude scale.
    constexpr std::array<float, 5> reference[]{
      { 0x1.d55932p-3f, -0x1.9ecdaep-2f, 0.0f, 0x1.1bbd16p-2f, 1.0f },
      { 0x1.330570p-1f, -0x1.201be6p-3f, -0x1.d73948p-7f, 0x1.987188p-1f, 1.0f },
      { 0x1.4ae038p-1f, 0x1.64f10ap-2f, -0x1.f804c6p-3f, 0x1.215a22p+1f, 1.0f },
      { -0x1.f13100p-5f, -0x1.d2156cp-3f, 0x1.de621cp-2f, 0x1.85fde0p+2f, 0x1.89b230p-2f },
      { -0x1.d18c74p-6f, -0x1.b46bb0p-4f, -0x1.38c358p-3f, 0x1.85fde0p+2f, 0x1.70a3d8p-3f },
      { 0x1.278b40p-8f, 0x1.e3b708p-4f, -0x1.15a908p-3f, 0x1.c52800p-6f, 0x1.0293c8p-2f }
    };
    static_assert(std::size(frames) == std::size(reference));

    F::WingFlapParams params{ .enabled = true };
    F::PreparedWingFlapParams prepared(params);
    F::WingFlapController controller;
    for (std::size_t i = 0; i < std::size(frames); ++i) {
      const auto& frame = frames[i];
      if (i == std::size(frames) - 1) {
        params.innerAmplitudeDeg = 37.0f;
        params.outerAmplitudeDeg = 26.0f;
        params.outerBiasDeg = -7.0f;
        params.outerPhaseLagDeg = -48.0f;
        params.bankMaxDeg = 24.0f;
        prepared = F::PreparedWingFlapParams(params);
      }
      const auto pose = controller.Step(
        F::WingFlapFrame(frame.delta), frame.pitchDeg * F::kDegToRad, frame.yawRateDegPerSec * F::kDegToRad,
        frame.launch, prepared);
      const std::array actual{
        pose.rightInnerRad, pose.rightOuterRad, pose.bodyBankRad, controller.Phase(), controller.AmplitudeScale()
      };
      Check(actual == reference[i], "prepared wing poses match the original flight sequence");
    }
  }

  void TestWingFlapKinematics()
  {
    // Default wingbeat frequency is slowed by 30% from 2.8 Hz -> 1.96 Hz
    const F::WingFlapParams defaults{};
    Check(Near(defaults.frequencyHz, 1.96f, 1.0e-3f), "default wing frequencyHz is 1.96 Hz (30% slower than 2.8 Hz)");

    // Given WingFlapParams enabled at 2.0 Hz
    // When stepped in level flight, climbing/launching, diving, and turning right
    // Then left/right wings stay mirrored, climb boosts frequency, steep dive damps amplitude, and right turn banks right
    F::WingFlapParams params{};
    params.enabled = true;
    params.frequencyHz = 2.0f;
    params.climbFrequencyBoost = 1.5f;
    params.innerAmplitudeDeg = 45.0f;
    params.outerAmplitudeDeg = 30.0f;
    params.outerBiasDeg = 10.0f;
    params.outerPhaseLagDeg = 45.0f;
    params.glideDivePitchDeg = 40.0f;
    params.bankMaxDeg = 30.0f;
    const F::PreparedWingFlapParams prepared(params);

    F::WingFlapController levelCtrl;
    const auto pQuarter = levelCtrl.Step(F::WingFlapFrame(0.125f), 0.0f, 0.0f, false, prepared);
    Check(Near(levelCtrl.Phase(), F::kHalfPi, 1.0e-3f), "level flight advances phase at base frequencyHz");
    Check(Near(pQuarter.rightInnerRad, 45.0f * F::kDegToRad, 1.0e-3f), "inner right wing hits peak amplitude at pi/2");
    Check(Near(pQuarter.leftInnerRad, -pQuarter.rightInnerRad, 1.0e-4f), "left inner wing mirrors right inner wing");
    Check(Near(pQuarter.leftOuterRad, -pQuarter.rightOuterRad, 1.0e-4f), "left outer wing mirrors right outer wing");

    // Climb/launch boosts frequency by climbFrequencyBoost
    F::WingFlapController climbCtrl;
    climbCtrl.Step(F::WingFlapFrame(0.10f), -30.0f * F::kDegToRad, 0.0f, true, prepared);
    const float expectedClimbPhase = F::kTwoPi * (2.0f * 1.5f) * 0.10f;
    Check(Near(climbCtrl.Phase(), expectedClimbPhase, 1.0e-3f), "launch/climb boosts wingbeat frequency");

    // Steep dive (> glideDivePitchDeg) damps flap amplitude toward glide tuck
    const F::WingFlapFrame frame(0.05f);
    F::WingFlapController diveCtrl;
    for (int i = 0; i < 30; ++i) {
      diveCtrl.Step(frame, 55.0f * F::kDegToRad, 0.0f, false, prepared);
    }
    Check(diveCtrl.AmplitudeScale() < 0.25f, "steep dive damps wing amplitude into glide");

    // Turning right (+yawRate) produces negative Y rotation bank (right wing dips)
    F::WingFlapController bankCtrl;
    F::WingFlapPose bankPose{};
    for (int i = 0; i < 20; ++i) {
      bankPose = bankCtrl.Step(frame, 0.0f, 180.0f * F::kDegToRad, false, prepared);
    }
    Check(bankPose.bodyBankRad < -25.0f * F::kDegToRad && bankPose.bodyBankRad >= -30.5f * F::kDegToRad,
      "right turn banks body smoothly right within bankMaxDeg");

    // Disabled config returns zero pose
    params.enabled = false;
    const auto offPose = levelCtrl.Step(frame, 0.0f, 1.0f, false, F::PreparedWingFlapParams(params));
    Check(Near(offPose.rightInnerRad, 0.0f) && Near(offPose.bodyBankRad, 0.0f), "disabled wing animation outputs neutral pose");
  }


  void TestSmoothHomingRampAndLaunchGroundSkim()
  {
    // Given a bird with launchDelay = 0.22s and smooth turnRate = 125 deg/s
    // When it finishes Launch and begins curving toward an off-axis target 90 deg to the right
    // Then initial Homing turn rate ramps in gently (< full 125 deg/s) and later reaches full rate
    F::FlightParams params{};
    params.launchDelay = 0.22f;
    params.launchPitchOffsetDeg = 0.0f;
    params.turnRateDegPerSec = 125.0f;
    params.accelerateToSpeed = 0.0f;

    F::FlightController ctrl;
    auto st = ctrl.Initialize({ 0.0f, 1000.0f, 0.0f }, params);
    st = ctrl.Step(0.22f, { 0.0f, 220.0f, 120.0f }, st.velocity, F::Vec3{ 2000.0f, 220.0f, 120.0f }, params);
    Check(st.phase == F::FlightPhase::Homing, "enters Homing at launchDelay");
    const float firstTurnDeg =
      std::acos(std::clamp(F::Vec3{ 0.0f, 1.0f, 0.0f }.Dot(st.direction), -1.0f, 1.0f)) * F::kRadToDeg;
    const float fullStepDeg = 125.0f * 0.22f;
    Check(firstTurnDeg > 1.0f && firstTurnDeg < fullStepDeg * 0.90f,
      "homing ramp makes initial turn gently curved instead of abrupt snap");

    // Small-angle ease-out: target 10 deg off-axis turns smoothly slower than full rate
    F::FlightController smallCtrl;
    F::FlightParams zeroDelay = params;
    zeroDelay.launchDelay = 0.0f;
    auto smallInit = smallCtrl.Initialize({ 0.0f, 1000.0f, 0.0f }, zeroDelay);
    const float tenDegRad = 10.0f * F::kDegToRad;
    const F::Vec3 slightRight{ std::sin(tenDegRad) * 1000.0f, std::cos(tenDegRad) * 1000.0f, 0.0f };
    const auto smallStep = smallCtrl.Step(0.05f, { 0.0f, 0.0f, 0.0f }, smallInit.velocity, slightRight, zeroDelay);
    const float smallTurnDeg =
      std::acos(std::clamp(smallInit.direction.Dot(smallStep.direction), -1.0f, 1.0f)) * F::kRadToDeg;
    Check(smallTurnDeg > 1.0f && smallTurnDeg < 125.0f * 0.05f * 0.75f,
      "small-angle ease-out damps minor heading corrections smoothly");

    // Launch-phase ground skim safety: downward cast with allowSteerInLaunch pulls up without entering Homing
    F::FlightController launchSkim;
    const F::Vec3 downVel = F::Vec3{ 0.0f, 700.0f, -700.0f };
    auto ls = launchSkim.Initialize(downVel, params);
    const auto pulled = launchSkim.Step(
      0.05f,
      { 0.0f, 0.0f, 90.0f },
      ls.velocity,
      F::Vec3{ 0.0f, 400.0f, 130.0f },
      params,
      std::nullopt,
      false,
      true,
      true);
    Check(pulled.phase == F::FlightPhase::Launch, "ground-skim pull-up keeps Launch phase intact");
    Check(pulled.direction.z > ls.direction.z + 0.15f,
      "downward cast pulls nose upward during Launch when ground skim triggers");
  }

  void TestProgressiveProximityHomingCannotMiss()
  {
    // Given smooth default homing params (turnRate=125, meleeEngageDistance=260, meleeTurnMultiplier=1.60)
    // When measuring angular turn per step at 1000 u, 450 u, 180 u, and 80 u to a 90-deg off-axis target
    // Then turn authority increases strictly monotonically as distance shrinks
    F::FlightParams params{};
    params.launchDelay = 0.0f;
    params.launchPitchOffsetDeg = 0.0f;
    params.turnRateDegPerSec = 125.0f;
    params.meleeEngageDistance = 260.0f;
    params.meleeTurnMultiplier = 1.60f;
    params.meleeMinSpeed = 620.0f;
    params.accelerateToSpeed = 1400.0f;

    const auto measureTurnDeg = [&](float dist) -> float {
      F::FlightController c;
      auto init = c.Initialize({ 0.0f, 1400.0f, 0.0f }, params);
      const auto s = c.Step(0.05f, { 0.0f, 0.0f, 0.0f }, init.velocity, F::Vec3{ dist, 0.0f, 0.0f }, params, dist, true);
      return std::acos(std::clamp(init.direction.Dot(s.direction), -1.0f, 1.0f)) * F::kRadToDeg;
    };

    const float turn1000 = measureTurnDeg(1000.0f);
    const float turn450 = measureTurnDeg(450.0f);
    const float turn180 = measureTurnDeg(180.0f);
    const float turn80 = measureTurnDeg(80.0f);
    Check(turn1000 < turn450 && turn450 < turn180 && turn180 < turn80,
      "homing turn rate ramps up strictly monotonically as bird approaches target");
    Check(turn80 > turn1000 * 2.5f,
      "terminal proximity turn authority is strongly amplified so bird cannot miss");

    // Full 60 Hz 3D intercept simulation against a strafing enemy starting 90 deg off-axis:
    // Bird launches along +Y with launchDelay=0.22s; enemy starts at (+550, +250, 120) and strafes at 220 u/s.
    F::FlightParams chaseParams{};
    F::FlightController chase;
    F::Vec3 pos{ 0.0f, 0.0f, 120.0f };
    F::Vec3 vel{ 0.0f, 900.0f, 0.0f };
    auto st = chase.Initialize(vel, chaseParams);
    vel = st.velocity;

    F::Vec3 enemyPos{ 550.0f, 250.0f, 120.0f };
    const F::Vec3 enemyVel{ -60.0f, 210.0f, 0.0f };
    bool impacted = false;
    float minDist = 1.0e9f;
    constexpr float kDt = 1.0f / 60.0f;
    for (int frame = 0; frame < 180; ++frame) {
      enemyPos = enemyPos + enemyVel * kDt;
      const float dist = F::Distance(pos, enemyPos);
      minDist = std::min(minDist, dist);
      if (dist <= 35.0f) {
        impacted = true;
        break;
      }
      st = chase.Step(kDt, pos, vel, enemyPos, chaseParams, dist, true);
      vel = st.velocity;
      pos = pos + vel * kDt;
    }
    Check(impacted, "progressive proximity homing cleanly intercepts a strafing off-axis enemy without orbiting");
  }

  void TestTargetPriorityCombatAndForwardCone()
  {
    // Given an active combat enemy at 1400 u vs a non-combat neutral fox at 280 u straight ahead
    // Then active combat enemy strictly wins (tier 0 < tier 2)
    const auto combatEnemy = F::ScoreTargetCandidate(F::TargetCandidateInfo{
      .distance = 1400.0f,
      .forwardDot = 0.2f,
      .inCombat = true,
      .hostileToCaster = true,
      .targetingCaster = false
    });
    const auto nearbyFox = F::ScoreTargetCandidate(F::TargetCandidateInfo{
      .distance = 280.0f,
      .forwardDot = 1.0f,
      .inCombat = false,
      .hostileToCaster = false,
      .targetingCaster = false
    });
    Check(combatEnemy.IsBetterThan(nearbyFox), "active combat enemy beats closer non-combat fox");

    // Given an active combat hostile at 1300 u vs an unalerted non-combat hostile at 350 u
    // Then active combat hostile wins (tier 0 < tier 1)
    const auto unalertedBandit = F::ScoreTargetCandidate(F::TargetCandidateInfo{
      .distance = 350.0f,
      .forwardDot = 1.0f,
      .inCombat = false,
      .hostileToCaster = true,
      .targetingCaster = false
    });
    Check(combatEnemy.IsBetterThan(unalertedBandit), "in-combat hostile beats closer unalerted hostile");

    // Within same combat tier: target straight ahead at 900 u beats slightly closer target at 90 deg (650 u) or behind (520 u)
    const auto forwardCombat = F::ScoreTargetCandidate(F::TargetCandidateInfo{
      .distance = 900.0f,
      .forwardDot = 0.99f,
      .inCombat = true,
      .hostileToCaster = true,
      .targetingCaster = false
    });
    const auto sideCombat = F::ScoreTargetCandidate(F::TargetCandidateInfo{
      .distance = 650.0f,
      .forwardDot = 0.0f,
      .inCombat = true,
      .hostileToCaster = true,
      .targetingCaster = false
    });
    const auto behindCombat = F::ScoreTargetCandidate(F::TargetCandidateInfo{
      .distance = 520.0f,
      .forwardDot = -0.8f,
      .inCombat = true,
      .hostileToCaster = true,
      .targetingCaster = false
    });
    Check(forwardCombat.IsBetterThan(sideCombat), "straight-ahead combat target beats closer 90-deg off-axis target");
    Check(forwardCombat.IsBetterThan(behindCombat), "straight-ahead combat target beats closer behind target");

    // Point-blank melee hostile at 120 u off-axis still beats distant straight-ahead hostile at 1400 u
    const auto pointBlankMelee = F::ScoreTargetCandidate(F::TargetCandidateInfo{
      .distance = 120.0f,
      .forwardDot = 0.0f,
      .inCombat = true,
      .hostileToCaster = true,
      .targetingCaster = true
    });
    const auto farForward = F::ScoreTargetCandidate(F::TargetCandidateInfo{
      .distance = 1400.0f,
      .forwardDot = 1.0f,
      .inCombat = true,
      .hostileToCaster = true,
      .targetingCaster = false
    });
    Check(pointBlankMelee.IsBetterThan(farForward), "point-blank melee hostile beats distant forward target");
  }

  void TestConfigurablePatrolOrbitAndCollisionSuppression()
  {
    // Custom orbit radius and heights (outdoor and indoor)
    const F::Vec3 player{ 100.0f, 200.0f, 50.0f };
    const F::Vec3 bird{ 100.0f, 500.0f, 300.0f };

    const auto outPt = F::ComputePlayerPatrolPoint(bird, player, true, 320.0f, 720.0f, 110.0f);
    const float outHoriz = std::hypot(outPt.x - player.x, outPt.y - player.y);
    Check(Near(outHoriz, 320.0f, 0.5f), "outdoor patrol uses custom orbitRadius");
    Check(Near(outPt.z - player.z, 720.0f, 0.5f), "outdoor patrol uses custom outdoorHeight");

    const auto inPt = F::ComputePlayerPatrolPoint(bird, player, false, 240.0f, 720.0f, 115.0f);
    const float inHoriz = std::hypot(inPt.x - player.x, inPt.y - player.y);
    Check(Near(inHoriz, 240.0f, 0.5f), "indoor patrol uses custom orbitRadius");
    Check(Near(inPt.z - player.z, 115.0f, 0.5f), "indoor patrol uses custom indoorHeight");

    // Reversed CW orbitDirection (-1) leads to opposite side of radial vector (+X vs -X from north)
    const auto cwPt = F::ComputePlayerPatrolPoint(bird, player, false, 240.0f, 720.0f, 115.0f, -1);
    const float cwHoriz = std::hypot(cwPt.x - player.x, cwPt.y - player.y);
    Check(Near(cwHoriz, 240.0f, 0.5f) && (inPt.x - player.x) < 0.0f && (cwPt.x - player.x) > 0.0f,
      "reversed orbitDirection (-1) leads clockwise opposite to CCW (+1)");

    // Patrol direct-return leash with hysteresis
    const auto anchor = F::ComputePatrolReturnAnchor(player, true, 560.0f, 160.0f);
    Check(Near(anchor.z - player.z, 560.0f, 0.5f), "outdoor return anchor uses outdoorHeight");
    Check(!F::EvaluatePatrolReturnToPlayer(anchor + F::Vec3{ 2500.0f, 0.0f, 0.0f }, anchor, 1000.0f, 0.0f, false),
      "patrolReturnDistance == 0 disables direct return leash");
    Check(!F::EvaluatePatrolReturnToPlayer(anchor + F::Vec3{ 1200.0f, 0.0f, 0.0f }, anchor, 1000.0f, 1800.0f, false),
      "bird within patrolReturnDistance stays in normal orbit");
    Check(F::EvaluatePatrolReturnToPlayer(anchor + F::Vec3{ 1850.0f, 0.0f, 0.0f }, anchor, 1000.0f, 1800.0f, false),
      "bird drifting beyond patrolReturnDistance latches direct straight return");
    Check(F::EvaluatePatrolReturnToPlayer(anchor + F::Vec3{ 1200.0f, 0.0f, 0.0f }, anchor, 1000.0f, 1800.0f, true),
      "direct return hysteresis keeps flying straight until back inside orbit envelope");
    Check(!F::EvaluatePatrolReturnToPlayer(anchor + F::Vec3{ 800.0f, 0.0f, 0.0f }, anchor, 1000.0f, 1800.0f, true),
      "direct return releases once bird returns cleanly inside orbit radius");

    // Pre-impact collision suppression contract
    Check(!F::ShouldSuppressCollision(false, false, std::nullopt, 140.0f),
      "collision suppression disabled never suppresses collisions");
    Check(!F::ShouldSuppressCollision(false, true, 900.0f, 140.0f),
      "collision suppression disabled allows distant collisions");
    Check(F::ShouldSuppressCollision(true, false, std::nullopt, 140.0f),
      "collision suppression enabled suppresses collisions while patrolling without target");
    Check(F::ShouldSuppressCollision(true, true, 450.0f, 140.0f),
      "collision suppression enabled suppresses collisions while target is beyond enable distance");
    Check(!F::ShouldSuppressCollision(true, true, 140.0f, 140.0f),
      "collision suppression re-enables collisions at exact enable distance boundary");
    Check(!F::ShouldSuppressCollision(true, true, 65.0f, 140.0f),
      "collision suppression re-enables collisions inside enable distance before impact");

    // Lock-free ProjectileModeSnapshot publishes ignoreCollisions alongside gravityScale
    F::ProjectileModeSnapshot snapshot;
    const F::ProjectileMode modes[] = {
      { 0xAA01u, 0.0f, true },
      { 0xAA02u, 0.5f, false }
    };
    snapshot.Publish(modes);
    const auto m1 = snapshot.FindMode(0xAA01u);
    const auto m2 = snapshot.FindMode(0xAA02u);
    Check(m1.has_value() && Near(m1->gravityScale, 0.0f) && m1->ignoreCollisions,
      "ProjectileModeSnapshot publishes ignoreCollisions=true coherently");
    Check(m2.has_value() && Near(m2->gravityScale, 0.5f) && !m2->ignoreCollisions,
      "ProjectileModeSnapshot publishes ignoreCollisions=false coherently");

    const F::ProjectileMode updated[] = { { 0xAA01u, 0.0f, false } };
    snapshot.Publish(updated);
    const auto m1After = snapshot.FindMode(0xAA01u);
    Check(m1After.has_value() && !m1After->ignoreCollisions,
      "ProjectileModeSnapshot reflects collision re-enable before impact");
    Check(!snapshot.FindMode(0xAA02u).has_value(),
      "ProjectileModeSnapshot drops entries removed from active set");
  }

  void TestBakedTranslationAndClockOnly()
  {
    constexpr std::array scalarKeys{ -10.0f, 0.0f, 10.0f, 0.0f };
    Check(Near(F::SampleBakedScalar(0.0f, 1.0f, scalarKeys), -10.0f) &&
            Near(F::SampleBakedScalar(0.125f, 1.0f, scalarKeys), -5.0f) &&
            Near(F::SampleBakedScalar(0.5f, 1.0f, scalarKeys), 10.0f) &&
            Near(F::SampleBakedScalar(1.0f, 1.0f, scalarKeys), -10.0f),
      "SampleBakedScalar interpolates linearly and wraps across loop boundary");

    constexpr std::array singleKey{ 7.5f };
    Check(Near(F::SampleBakedScalar(0.37f, 2.0f, singleKey), 7.5f),
      "SampleBakedScalar supports 1-key constant hold pose");

    constexpr std::array vecKeys{
      F::Vec3{ 0.0f, 0.0f, 0.0f },
      F::Vec3{ 4.0f, -2.0f, 6.0f }
    };
    const auto mid = F::SampleBakedTranslation(0.25f, 1.0f, vecKeys);
    Check(Near(mid.x, 2.0f) && Near(mid.y, -1.0f) && Near(mid.z, 3.0f),
      "SampleBakedTranslation interpolates 3D vectors linearly");

    Check(Near(F::SampleNodeScalar(0.25f, 1.0f, 8.0f, 2.0f), 10.0f) &&
            Near(F::SampleNodeScalar(0.75f, 1.0f, 8.0f, 2.0f), -6.0f),
      "SampleNodeScalar oscillates symmetrically around bias");

    F::FlightParams params{};
    F::FlightController ctrl;
    ctrl.Initialize({ 0.0f, 600.0f, 0.0f }, params);
    ctrl.AdvanceClockOnly(0.45f);
    ctrl.AdvanceClockOnly(0.30f);
    Check(Near(ctrl.Elapsed(), 0.75f), "AdvanceClockOnly accumulates elapsed time for perched animations");
  }

  void TestSwarmFanAndPerchDetonation()
  {
    // Given swarm count = 5 with yaw spread 42 deg and speedJitter 0.12
    // When computing sibling launch plans 1..4 around baseAngles = {0, 0}
    // Then siblings fan out symmetrically (-21, -10.5, +10.5, +21 deg), offset laterally, and stagger animation phase
    Sw::SwarmParams sp{};
    sp.count = 5u;
    sp.spreadYawDeg = 42.0f;
    sp.spreadPitchDeg = 14.0f;
    sp.spawnOffsetRadius = 18.0f;
    sp.speedJitter = 0.12f;

    const F::Vec3 origin{ 100.0f, 200.0f, 120.0f };
    const F::EulerAngles baseAngles{ 0.0f, 0.0f };
    const auto s1 = Sw::ComputeSiblingLaunch(1, 5, origin, baseAngles, sp);
    const auto s2 = Sw::ComputeSiblingLaunch(2, 5, origin, baseAngles, sp);
    const auto s3 = Sw::ComputeSiblingLaunch(3, 5, origin, baseAngles, sp);
    const auto s4 = Sw::ComputeSiblingLaunch(4, 5, origin, baseAngles, sp);

    Check(Near(s1.angles.yaw, -s2.angles.yaw, 1.0e-3f) && Near(s3.angles.yaw, -s4.angles.yaw, 1.0e-3f),
      "swarm sibling yaw angles are symmetric pairs around primary heading");
    Check(std::abs(s3.angles.yaw) > std::abs(s1.angles.yaw) && Near(s4.angles.yaw, 21.0f * F::kDegToRad, 1.0e-3f),
      "outer siblings span full half-spread yaw");
    Check(s1.angles.pitch < 0.0f && s3.angles.pitch < s1.angles.pitch,
      "outer siblings lift gently upward on launch");
    Check(s1.origin.x < origin.x && s2.origin.x > origin.x && s3.origin.x < s1.origin.x && s4.origin.x > s2.origin.x,
      "siblings spread laterally without overlapping at spawn");
    Check(Near(s1.animationPhaseOffset, 0.2f) && Near(s4.animationPhaseOffset, 0.8f),
      "siblings receive evenly staggered wing animation phase offsets");
    Check(s1.speedMultiplier < 1.0f && s2.speedMultiplier > 1.0f,
      "speedJitter alternates sibling speeds cleanly");

    // Bone and fallback perch poses push butterflies outward onto surface
    const auto bonePose = Sw::ComputeBonePerchPose(
      0, F::Vec3{ 115.0f, 200.0f, 160.0f }, F::Vec3{ 100.0f, 200.0f, 100.0f }, 0.0f, 14.0f);
    Check(Near(bonePose.position.x, 129.0f, 0.2f) && Near(bonePose.position.y, 200.0f, 0.2f),
      "ComputeBonePerchPose offsets outward along radial normal from actor center");

    const auto fb0 = Sw::ComputeFallbackPerchPose(0, { 0.0f, 0.0f, 0.0f }, 0.0f, 120.0f, 22.0f, 14.0f);
    const auto fb1 = Sw::ComputeFallbackPerchPose(1, { 0.0f, 0.0f, 0.0f }, 0.0f, 120.0f, 22.0f, 14.0f);
    Check(Near(std::hypot(fb0.position.x, fb0.position.y), 36.0f, 0.2f) &&
            F::Distance(fb0.position, fb1.position) > 20.0f,
      "ComputeFallbackPerchPose distributes perched slots around actor body without overlap");

    // Perch group threshold (5 butterflies -> arm -> 1.0s countdown -> detonate + reset)
    Sw::PerchGroupState group{};
    const auto below = Sw::StepPerchGroup(group, 4u, 5u, 1.0f, 0.5f);
    Check(!below.armed && !below.detonateNow && !group.armed,
      "fewer than 5 perched butterflies do not arm detonation");

    const auto armed1 = Sw::StepPerchGroup(group, 5u, 5u, 1.0f, 0.4f);
    Check(armed1.armed && !armed1.detonateNow && Near(armed1.countdown, 0.0f),
      "reaching 5 perched butterflies starts the countdown at the instant of arming");

    const auto armed2 = Sw::StepPerchGroup(group, 5u, 5u, 1.0f, 0.9f);
    Check(armed2.armed && !armed2.detonateNow && Near(armed2.countdown, 0.9f),
      "countdown accumulates cleanly without premature detonation");

    const auto boom = Sw::StepPerchGroup(group, 5u, 5u, 1.0f, 0.15f);
    Check(boom.detonateNow && !boom.armed && !group.armed && Near(group.countdown, 0.0f),
      "detonates at >= 1.0s and resets group state");

    // Independent element stacks on same enemy do not interfere
    Sw::PerchGroupState fireGroup{};
    Sw::PerchGroupState frostGroup{};
    (void)Sw::StepPerchGroup(fireGroup, 5u, 5u, 1.0f, 0.5f);
    const auto frostStep = Sw::StepPerchGroup(frostGroup, 3u, 5u, 1.0f, 0.5f);
    Check(fireGroup.armed && !frostGroup.armed && !frostStep.armed,
      "separate element perch groups track thresholds independently");

    // Losing all perched butterflies cancels armed countdown
    const auto canceled = Sw::StepPerchGroup(fireGroup, 0u, 5u, 1.0f, 0.1f);
    Check(!canceled.armed && !canceled.detonateNow && !fireGroup.armed,
      "zero perched butterflies resets an armed group cleanly");

    const auto instant = Sw::StepPerchGroup(fireGroup, 5u, 5u, 0.0f, 0.0f);
    Check(instant.detonateNow && !fireGroup.armed, "a zero-second fuse detonates on arming");
  }

  void TestChaoticSwarmScatterAndFlutter()
  {
    // Given a seeded swarm with chaotic flutter (amplitude=105, freq=1.45)
    // When computing sibling launch plans with non-zero cast seeds
    // Then siblings break mirror symmetry, stagger launchDelayOffset and wing speedScale, and differ between casts
    Sw::SwarmParams sp{};
    sp.count = 5u;
    sp.spreadYawDeg = 75.0f;
    sp.spreadPitchDeg = 32.0f;
    sp.spawnOffsetRadius = 28.0f;
    sp.speedJitter = 0.22f;
    sp.flutterAmplitude = 105.0f;
    sp.flutterFrequencyHz = 1.45f;

    const F::Vec3 origin{ 100.0f, 200.0f, 120.0f };
    const F::EulerAngles baseAngles{ 0.0f, 0.0f };
    const auto a1 = Sw::ComputeSiblingLaunch(1, 5, origin, baseAngles, sp, 0x13579BDFu);
    const auto a2 = Sw::ComputeSiblingLaunch(2, 5, origin, baseAngles, sp, 0x13579BDFu);
    const auto b1 = Sw::ComputeSiblingLaunch(1, 5, origin, baseAngles, sp, 0x2468ACE1u);

    Check(!Near(a1.angles.yaw, -a2.angles.yaw, 1.0e-3f),
      "seeded swarm siblings break rigid mirror symmetry");
    Check(a1.flightSeed != 0u && a2.flightSeed != 0u && a1.flightSeed != a2.flightSeed,
      "seeded siblings receive distinct flight seeds");
    Check(!Near(a1.angles.yaw, b1.angles.yaw, 1.0e-3f) || !Near(a1.angles.pitch, b1.angles.pitch, 1.0e-3f),
      "distinct cast seeds produce distinct sibling scatter patterns");
    Check(a1.launchDelayOffset >= 0.04f && a1.launchDelayOffset <= 0.33f &&
            a2.launchDelayOffset >= 0.04f && a2.launchDelayOffset <= 0.33f &&
            !Near(a1.launchDelayOffset, a2.launchDelayOffset, 1.0e-4f),
      "seeded siblings receive distinct staggered launchDelayOffset values");
    Check(a1.animationSpeedScale >= 0.85f && a1.animationSpeedScale <= 1.17f &&
            !Near(a1.animationSpeedScale, a2.animationSpeedScale, 1.0e-4f),
      "seeded siblings flap wings at slightly desynchronized speeds");

    // 3D flutter weave: strong at range, differs across seeds, zero when disabled, tapers smoothly to 0 near attachDistance
    const F::Vec3 fwd{ 0.0f, 1.0f, 0.0f };
    const auto far1 = Sw::ComputeSwarmFlutterOffset(0.75f, a1.flightSeed, fwd, 600.0f, 64.0f, sp);
    const auto far2 = Sw::ComputeSwarmFlutterOffset(0.75f, a2.flightSeed, fwd, 600.0f, 64.0f, sp);
    Check(far1.Length() > 10.0f && far2.Length() > 10.0f && F::Distance(far1, far2) > 10.0f,
      "ComputeSwarmFlutterOffset produces distinct 3D chaotic weave per butterfly at range");

    const auto mid = Sw::ComputeSwarmFlutterOffset(0.75f, a1.flightSeed, fwd, 180.0f, 64.0f, sp);
    const auto close = Sw::ComputeSwarmFlutterOffset(0.75f, a1.flightSeed, fwd, 80.0f, 64.0f, sp);
    Check(mid.Length() < far1.Length() && Near(close.Length(), 0.0f, 1.0e-4f),
      "ComputeSwarmFlutterOffset tapers smoothly to zero as butterfly approaches attachDistance");

    const auto freeFlight = Sw::ComputeSwarmFlutterOffset(0.75f, a1.flightSeed, fwd, -1.0f, 64.0f, sp);
    Check(Near(freeFlight.x, far1.x, 1.0e-3f) && Near(freeFlight.z, far1.z, 1.0e-3f),
      "ComputeSwarmFlutterOffset stays active at full amplitude during free flight (targetDistance < 0)");

    Sw::SwarmParams noFlutter = sp;
    noFlutter.flutterAmplitude = 0.0f;
    Check(Near(Sw::ComputeSwarmFlutterOffset(0.75f, a1.flightSeed, fwd, 600.0f, 64.0f, noFlutter).Length(), 0.0f),
      "flutterAmplitude == 0 disables chaotic flutter completely");
    Check(Near(Sw::ComputeSwarmSpeedWave(0.75f, a1.flightSeed, noFlutter), 1.0f),
      "flutterAmplitude == 0 disables speed surge modulation");

    const float wave1 = Sw::ComputeSwarmSpeedWave(0.75f, a1.flightSeed, sp);
    const float wave2 = Sw::ComputeSwarmSpeedWave(0.75f, a2.flightSeed, sp);
    Check(wave1 >= 0.83f && wave1 <= 1.17f && wave2 >= 0.83f && wave2 <= 1.17f && !Near(wave1, wave2, 1.0e-4f),
      "ComputeSwarmSpeedWave produces bounded asynchronous speed surges per butterfly");
  }

  void TestAmbientSwarmCloudAndPacedPerch()
  {
    // Given a 12-butterfly 360-degree surround swarm with 3-stack perch detonation
    // When launching siblings around the caster and querying ambient orbit & staggered engagement
    // Then butterflies span all 4 quadrants around the caster, orbit in mixed directions, and peel off in waves of 3
    Sw::SwarmParams sp{};
    sp.count = 12u;
    sp.spreadYawDeg = 360.0f;
    sp.spreadPitchDeg = 28.0f;
    sp.spawnOffsetRadius = 110.0f;
    sp.speedJitter = 0.24f;
    sp.flutterAmplitude = 95.0f;
    sp.flutterFrequencyHz = 1.35f;

    const F::Vec3 casterChest{ 500.0f, -300.0f, 120.0f };
    const F::EulerAngles baseAngles{ 0.0f, 0.3f };
    constexpr std::uint32_t kSeed = 0x91E10DA5u;

    bool hasPosX = false;
    bool hasNegX = false;
    bool hasPosY = false;
    bool hasNegY = false;
    bool hasCW = false;
    bool hasCCW = false;
    bool radialValid = true;
    for (std::uint32_t i = 1u; i < sp.count; ++i) {
      const auto plan = Sw::ComputeSiblingLaunch(i, sp.count, casterChest, baseAngles, sp, kSeed);
      const float dx = plan.origin.x - casterChest.x;
      const float dy = plan.origin.y - casterChest.y;
      const float r = std::hypot(dx, dy);
      if (dx > 15.0f) hasPosX = true;
      if (dx < -15.0f) hasNegX = true;
      if (dy > 15.0f) hasPosY = true;
      if (dy < -15.0f) hasNegY = true;
      if (r < 50.0f || r > 150.0f) {
        radialValid = false;
      }
      const auto env = Sw::ComputeSwarmAmbientOrbit(plan.flightSeed, 2.5f, 170.0f, 125.0f, 110.0f);
      if (env.orbitDirection > 0) hasCW = true;
      if (env.orbitDirection < 0) hasCCW = true;
      Check(env.orbitRadius >= 60.0f && env.orbitRadius <= 320.0f &&
              env.outdoorHeight >= 45.0f && env.indoorHeight >= 40.0f,
        "ComputeSwarmAmbientOrbit stays within safe organic bounds");
    }
    Check(hasPosX && hasNegX && hasPosY && hasNegY && radialValid,
      "360-degree swarm spawns butterflies in a full surround cloud around caster");
    Check(hasCW && hasCCW,
      "ambient swarm butterflies mix clockwise and counter-clockwise orbit directions");

    // Staggered engagement waves for 12 butterflies with detonateCount = 3
    const float w0 = Sw::ComputeSwarmEngageCooldown(0u, 12u, 3u, kSeed);
    const float w1 = Sw::ComputeSwarmEngageCooldown(3u, 12u, 3u, kSeed);
    const float w2 = Sw::ComputeSwarmEngageCooldown(6u, 12u, 3u, kSeed);
    const float w3 = Sw::ComputeSwarmEngageCooldown(9u, 12u, 3u, kSeed);
    Check(w0 >= 0.5f && w0 < w1 && w1 < w2 && w2 < w3 && w3 <= 7.5f,
      "ComputeSwarmEngageCooldown staggers butterflies into periodic waves of detonateCount");

    const float reengage = Sw::ComputeSwarmReengageCooldown(kSeed, 1u);
    Check(reengage >= 1.10f && reengage <= 2.65f,
      "ComputeSwarmReengageCooldown returns bounded re-engage pause");

    // 3-stack perch detonation triggers at exactly 3 butterflies after 1.0s
    Sw::PerchGroupState stack{};
    const auto two = Sw::StepPerchGroup(stack, 2u, 3u, 1.0f, 0.5f);
    Check(!two.armed && !two.detonateNow, "2 perched butterflies do not arm a 3-stack detonation");
    const auto three = Sw::StepPerchGroup(stack, 3u, 3u, 1.0f, 1.2f);
    Check(three.armed && !three.detonateNow && Near(three.countdown, 0.0f),
      "a long frame before the third landing cannot consume the fuse");
    const auto waiting = Sw::StepPerchGroup(stack, 3u, 3u, 1.0f, 0.75f);
    Check(waiting.armed && !waiting.detonateNow, "3-stack group waits for the full fuse after landing");
    const auto det = Sw::StepPerchGroup(stack, 3u, 3u, 1.0f, 0.25f);
    Check(det.detonateNow && !stack.armed, "3-stack perched group detonates cleanly after 1.0s");
  }

  void TestDeferredEventBusAndSyncUnsubscribe()
  {
    struct TestEvt { std::uint32_t id{}; };
    using Bus = Firebird::Domain::DeferredEventBus<TestEvt, void(*)(const TestEvt*, void*)>;

    Bus bus;
    struct SelfState { Bus* bus{}; std::uint64_t token{}; int calls{}; };
    SelfState self{ &bus, 0, 0 };
    self.token = bus.Subscribe([](const TestEvt*, void* ud) {
      auto* st = static_cast<SelfState*>(ud);
      ++st->calls;
      st->bus->Unsubscribe(st->token);
    }, &self);

    bus.Enqueue(TestEvt{ 1u });
    bus.Enqueue(TestEvt{ 2u });
    Check(self.calls == 0, "DeferredEventBus does not deliver synchronously during Enqueue");
    bus.Flush();
    Check(self.calls == 1, "self-unsubscribe inside callback stops further delivery without deadlock");

    // Multithreaded synchronous external Unsubscribe waits for active callback to finish.
    struct SyncState
    {
      std::mutex              mtx{};
      std::condition_variable cv{};
      bool                    entered{ false };
      bool                    release{ false };
      std::atomic<bool>       alive{ true };
      std::atomic<bool>       sawDeadUserData{ false };
      std::atomic<int>        calls{ 0 };
    };
    SyncState st{};
    const std::uint64_t extToken = bus.Subscribe([](const TestEvt*, void* ud) {
      auto* s = static_cast<SyncState*>(ud);
      s->calls.fetch_add(1);
      {
        std::scoped_lock lk{ s->mtx };
        s->entered = true;
      }
      s->cv.notify_all();
      {
        std::unique_lock lk{ s->mtx };
        s->cv.wait(lk, [&]() { return s->release; });
      }
      if (!s->alive.load()) {
        s->sawDeadUserData.store(true);
      }
    }, &st);

    bus.Enqueue(TestEvt{ 10u });
    bus.Enqueue(TestEvt{ 11u });
    std::thread dispatcher([&]() { bus.Flush(); });

    {
      std::unique_lock lk{ st.mtx };
      st.cv.wait(lk, [&]() { return st.entered; });
    }

    std::atomic<bool> unsubDone{ false };
    std::thread unsubscriber([&]() {
      bus.Unsubscribe(extToken);
      unsubDone.store(true);
      st.alive.store(false);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Check(!unsubDone.load(), "external Unsubscribe blocks while callback is still in flight");

    {
      std::scoped_lock lk{ st.mtx };
      st.release = true;
    }
    st.cv.notify_all();

    unsubscriber.join();
    dispatcher.join();
    Check(unsubDone.load() && !st.sawDeadUserData.load() && st.calls.load() == 1,
      "external Unsubscribe returns only after active callback exits and skips remaining queued events");
  }

  void TestInitialSuppressRules()
  {
    F::ProjectileModeSnapshot modes;
    constexpr std::array rules{
      F::InitialSuppressRule{ 0x050008B0u, F::InitialSuppressCaster::Both, true },
      F::InitialSuppressRule{ 0x050008C0u, F::InitialSuppressCaster::Player, true },
      F::InitialSuppressRule{ 0x050008D0u, F::InitialSuppressCaster::NPC, true },
      F::InitialSuppressRule{ 0x050008E0u, F::InitialSuppressCaster::Both, false }
    };
    modes.PublishInitialSuppress(rules);
    Check(modes.ShouldIgnoreInitialCollision(0x050008B0u, true) &&
            modes.ShouldIgnoreInitialCollision(0x050008B0u, false),
      "InitialSuppress Both suppresses frame-0 collisions for player and NPC");
    Check(modes.ShouldIgnoreInitialCollision(0x050008C0u, true) &&
            !modes.ShouldIgnoreInitialCollision(0x050008C0u, false),
      "InitialSuppress Player suppresses only player-shot projectiles");
    Check(!modes.ShouldIgnoreInitialCollision(0x050008D0u, true) &&
            modes.ShouldIgnoreInitialCollision(0x050008D0u, false),
      "InitialSuppress NPC suppresses only NPC-shot projectiles");
    Check(!modes.ShouldIgnoreInitialCollision(0x050008E0u, true) &&
            !modes.ShouldIgnoreInitialCollision(0x05000999u, true),
      "disabled or unknown base FormIDs are not suppressed");
  }

  void TestPerchDetonationAttribution()
  {
    // Caster 0x14 owns 2 butterflies with castPower=0.5f; caster 0x200 owns 1 with castPower=3.0f.
    // Attribution must pick caster 0x14 and keep castPower=0.5f (no cross-caster bleed, no 1.0 floor).
    constexpr std::array mixed{
      Sw::PerchMemberAttribution{ 0x200u, 1u, 3.0f, 0.9f },
      Sw::PerchMemberAttribution{ 0x14u,  2u, 0.5f, 0.4f },
      Sw::PerchMemberAttribution{ 0x14u,  3u, 0.4f, 0.2f }
    };
    const auto resMixed = Sw::SelectPerchDetonationAttribution(mixed);
    Check(resMixed.casterFormId == 0x14u && Near(resMixed.castPower, 0.5f),
      "perch attribution selects majority caster and uses only that caster's castPower without 1.0 floor");

    // Tie on count (1 vs 1): oldest perchElapsed wins.
    constexpr std::array tiedCount{
      Sw::PerchMemberAttribution{ 0x14u,  5u, 1.2f, 0.3f },
      Sw::PerchMemberAttribution{ 0x300u, 2u, 0.8f, 0.9f }
    };
    const auto resTied = Sw::SelectPerchDetonationAttribution(tiedCount);
    Check(resTied.casterFormId == 0x300u && Near(resTied.castPower, 0.8f),
      "perch attribution breaks count ties by earliest-perched elapsed time");

    // Tie on count and elapsed: lowest casterFormId wins deterministically.
    constexpr std::array fullTie{
      Sw::PerchMemberAttribution{ 0x300u, 1u, 1.5f, 0.5f },
      Sw::PerchMemberAttribution{ 0x14u,  9u, 0.75f, 0.5f }
    };
    const auto resFullTie = Sw::SelectPerchDetonationAttribution(fullTie);
    Check(resFullTie.casterFormId == 0x14u && Near(resFullTie.castPower, 0.75f),
      "perch attribution breaks exact ties deterministically by casterFormId");
  }
}

int main()
{
  TestPlayerTransitionReset();
  TestProjectileModePublication();
  TestAnglesAndDirections();
  TestLaunchPhaseAndPitchOffset();
  TestTurnRateClampingAndOppositeTarget();
  TestAccelerationAndTermination();
  TestNoTargetTimeout();
  TestPlayerCombatFlightTimeouts();
  TestExtendedFlightRange();
  TestPlayerFlightModes();
  TestPlayerPatrolSlots();
  TestGuardianCadenceAndLimit();
  TestPlayerPatrolThenAttack();
  TestMeleeManeuveringAndEarlyBreakout();
  TestFireTrailDistanceCadence();
  TestFireTrailSkipDuringPatrol();
  TestFireTrailPlacementAlongTurn();
  TestFireTrailVariableSpeed();
  TestNodeRotation();
  TestWingFlapReferenceSequence();
  TestWingFlapKinematics();
  TestSmoothHomingRampAndLaunchGroundSkim();
  TestProgressiveProximityHomingCannotMiss();
  TestTargetPriorityCombatAndForwardCone();
  TestConfigurablePatrolOrbitAndCollisionSuppression();
  TestBakedTranslationAndClockOnly();
  TestSwarmFanAndPerchDetonation();
  TestChaoticSwarmScatterAndFlutter();
  TestAmbientSwarmCloudAndPacedPerch();
  TestDeferredEventBusAndSyncUnsubscribe();
  TestInitialSuppressRules();
  TestPerchDetonationAttribution();

  if (failures != 0) {
    std::fprintf(stderr, "FlightMathTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("FlightMathTests: all contracts passed");
  return 0;
}
