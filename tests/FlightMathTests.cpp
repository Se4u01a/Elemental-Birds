#include <cmath>
#include <cstdio>
#include <optional>
#include <string_view>

import Firebird.FlightMath;

namespace
{
  namespace F = Firebird::Flight;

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
  }

  void TestFireTrailOriginAndVariableSpeed()
  {
    // Given a bird flying north (+Y) and climbing (+Z)
    // When computing fire-trail drop origin behind the bird
    // Then offset moves horizontally behind (-Y) and preserves Z altitude
    const F::Vec3 climbingDir = F::Vec3{ 0.0f, 0.8f, 0.6f }.Normalized().value();
    const F::Vec3 origin = F::ComputeFireTrailOrigin({ 100.0f, 200.0f, 50.0f }, climbingDir, 32.0f);
    Check(Near(origin.x, 100.0f) && Near(origin.y, 168.0f) && Near(origin.z, 50.0f),
      "fire trail origin shifts behind horizontally without lowering altitude");

    // Straight vertical climb has zero horizontal component -> preserves exact sample position
    const F::Vec3 verticalOrigin = F::ComputeFireTrailOrigin({ 10.0f, 20.0f, 30.0f }, { 0.0f, 0.0f, 1.0f }, 32.0f);
    Check(Near(verticalOrigin.x, 10.0f) && Near(verticalOrigin.y, 20.0f) && Near(verticalOrigin.z, 30.0f),
      "vertical flight does not produce NaN or alter origin");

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
}

int main()
{
  TestAnglesAndDirections();
  TestLaunchPhaseAndPitchOffset();
  TestTurnRateClampingAndOppositeTarget();
  TestAccelerationAndTermination();
  TestFireTrailDistanceCadence();
  TestFireTrailOriginAndVariableSpeed();

  if (failures != 0) {
    std::fprintf(stderr, "FlightMathTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("FlightMathTests: all contracts passed");
  return 0;
}
