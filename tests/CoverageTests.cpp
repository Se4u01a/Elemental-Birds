#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string_view>

import Firebird.Coverage;

namespace
{
  namespace C = Firebird::Coverage;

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

  void TestSurfacePolicies()
  {
    // Given a rigid effect-shaded mesh (typical firebird wing glow)
    const C::SourceSurface rigidEffect{
      .name = "FirebirdWingsFX",
      .shading = C::Shading::Effect,
      .skinning = C::Skinning::Rigid,
      .role = C::Role::Ordinary,
      .propertyAlpha = 1.0f,
      .materialAlpha = 1.0f,
      .normals = C::Normals::Absent
    };

    // Under Actor policy it is excluded as AuxiliaryEffect; under Projectile policy it is accepted
    Check(C::Exclude(rigidEffect, C::SurfacePolicy::Actor) == C::Exclusion::AuxiliaryEffect,
      "Actor policy excludes rigid effect mesh");
    Check(!C::Exclude(rigidEffect, C::SurfacePolicy::Projectile).has_value(),
      "Projectile policy allows rigid effect mesh");

    // Particle billboards, overlays, invisible meshes, decals, and rigid lit meshes without normals stay excluded
    const C::SourceSurface billboard{
      .name = "SparkBillboard",
      .shading = C::Shading::Effect,
      .skinning = C::Skinning::Rigid,
      .role = C::Role::ParticleBillboard,
      .propertyAlpha = 1.0f,
      .materialAlpha = 1.0f,
      .normals = C::Normals::Unknown
    };
    Check(C::Exclude(billboard, C::SurfacePolicy::Projectile) == C::Exclusion::ParticleBillboard,
      "Projectile policy excludes particle billboards");

    const C::SourceSurface invisible{
      .name = "HiddenWing",
      .shading = C::Shading::Lighting,
      .skinning = C::Skinning::Skinned,
      .role = C::Role::Ordinary,
      .propertyAlpha = 0.0f,
      .materialAlpha = 1.0f,
      .normals = C::Normals::Present
    };
    Check(C::Exclude(invisible, C::SurfacePolicy::Projectile) == C::Exclusion::Invisible,
      "invisible surfaces are excluded");

    const C::SourceSurface rigidLitNoNormals{
      .name = "BrokenRigidMesh",
      .shading = C::Shading::Lighting,
      .skinning = C::Skinning::Rigid,
      .role = C::Role::Ordinary,
      .propertyAlpha = 1.0f,
      .materialAlpha = 1.0f,
      .normals = C::Normals::Absent
    };
    Check(C::Exclude(rigidLitNoNormals, C::SurfacePolicy::Projectile) == C::Exclusion::NoNormals,
      "rigid lighting mesh without normals is excluded");

    const C::SourceSurface skinnedLit{
      .name = "HawkBody",
      .shading = C::Shading::Lighting,
      .skinning = C::Skinning::Skinned,
      .role = C::Role::Ordinary,
      .propertyAlpha = 1.0f,
      .materialAlpha = 1.0f,
      .normals = C::Normals::Present
    };
    Check(!C::Exclude(skinnedLit, C::SurfacePolicy::Projectile).has_value(),
      "skinned lighting mesh is allowed");
  }

  void TestNativeFadeOpacityContract()
  {
    Check(C::silhouetteCutoutReference == 0, "silhouette cutout reference stays zero");
    Check(C::ObjectFadeOpacity(0.0f) == 0.0f, "zero opacity stays zero");
    Check(C::ObjectFadeOpacity(0.5f) == 0.5f, "mid opacity stays unchanged");
    const float full = C::ObjectFadeOpacity(1.0f);
    Check(full > 0.0f && full < 1.0f && (1.0f - full) < 1.0e-6f,
      "full opacity remains strictly below 1.0 for native blended fade route");
  }

  void TestCoolingGradient()
  {
    const C::CoolingGradient gradient{
      .startColor = { 1.0f, 0.85f, 0.25f, 0.65f },
      .endColor = { 0.9f, 0.12f, 0.02f, 0.0f },
      .startIntensity = 3.5f,
      .endIntensity = 0.8f,
      .rimPower = 2.0f
    };

    const auto start = C::SampleCoolingGradient(gradient, 0.0f);
    Check(Near(start.red, 1.0f) && Near(start.green, 0.85f) && Near(start.blue, 0.25f), "start RGB matches startColor");
    Check(Near(start.opacity, 0.65f) && Near(start.intensity, 3.5f) && Near(start.rimPower, 2.0f), "start opacity/intensity/rim match");

    const auto mid = C::SampleCoolingGradient(gradient, 0.5f);
    Check(Near(mid.red, 0.95f) && Near(mid.green, 0.485f) && Near(mid.blue, 0.135f), "midpoint RGB interpolates linearly");
    Check(Near(mid.opacity, 0.325f) && Near(mid.intensity, 2.15f), "midpoint opacity/intensity interpolate linearly");

    const auto end = C::SampleCoolingGradient(gradient, 1.0f);
    Check(Near(end.red, 0.9f) && Near(end.green, 0.12f) && Near(end.blue, 0.02f), "end RGB matches endColor");
    Check(Near(end.opacity, 0.0f) && Near(end.intensity, 0.8f), "end opacity reaches zero and intensity reaches endIntensity");

    // Out-of-bounds progress clamps safely
    const auto clamped = C::SampleCoolingGradient(gradient, 2.5f);
    Check(Near(clamped.opacity, 0.0f) && Near(clamped.intensity, 0.8f), "progress > 1 clamps safely to end");

    // Non-zero endColor.a still fades to zero at progress == 1.0
    C::CoolingGradient nonZeroEndAlpha = gradient;
    nonZeroEndAlpha.endColor.a = 0.4f;
    const auto endNonZero = C::SampleCoolingGradient(nonZeroEndAlpha, 1.0f);
    Check(Near(endNonZero.opacity, 0.0f), "non-zero endColor.a still fades to invisible at end of life");
  }

  void TestCadenceBudgetAndIdleEviction()
  {
    // Ghost cadence: emits immediately on first due frame, respects spawnInterval, avoids burst after hitch
    C::GhostCadence cadence{};
    Check(cadence.ConsumeDue(10.0, 0.04f), "first silhouette emits immediately");
    Check(!cadence.ConsumeDue(10.02, 0.04f), "does not emit before interval elapses");
    Check(cadence.ConsumeDue(10.04, 0.04f), "emits once interval elapses");
    // Hitch of 0.5s should only trigger one emission and schedule next at now + interval
    Check(cadence.ConsumeDue(10.54, 0.04f), "emits once after hitch");
    Check(!cadence.ConsumeDue(10.55, 0.04f), "does not burst-flood after hitch");

    // Clone budget: enforces both maxClones and maxBudgetMs (always allowing first clone if maxClones > 0)
    C::CloneBudget budget{ 2, 4.0 };
    Check(budget.CanClone(), "budget allows first clone");
    budget.RecordClone(4.5);
    Check(!budget.CanClone(), "budget stops once ms budget is exceeded after first clone");

    C::CloneBudget countBudget{ 2, 10.0 };
    Check(countBudget.CanClone(), "count budget allows clone 1");
    countBudget.RecordClone(1.0);
    Check(countBudget.CanClone(), "count budget allows clone 2 within ms");
    countBudget.RecordClone(1.0);
    Check(!countBudget.CanClone(), "count budget stops at maxClones");
    Check(countBudget.UsedClones() == 2, "records exact clone count");

    // Idle pool eviction
    Check(!C::IsPoolIdleExpired(true, 10.0, 100.0, 30.0f), "pool with active ghosts never evicts");
    Check(!C::IsPoolIdleExpired(false, 10.0, 39.9, 30.0f), "idle pool stays alive before timeout");
    Check(C::IsPoolIdleExpired(false, 10.0, 40.0, 30.0f), "idle pool expires at timeout");
  }

  void TestSmoothPhantomPoseInterpolation()
  {
    // Mat3 <-> Quat round-trip on 90-deg Z, 180-deg X, and 180-deg Y rotations
    const std::array<float, 9> rotZ90{
      0.0f, -1.0f, 0.0f,
      1.0f,  0.0f, 0.0f,
      0.0f,  0.0f, 1.0f
    };
    const auto qZ90 = C::Mat3ToQuat(rotZ90);
    const auto mZ90 = C::QuatToMat3(qZ90);
    for (std::size_t i = 0; i < 9; ++i) {
      Check(Near(mZ90[i], rotZ90[i], 1.0e-3f), "Mat3ToQuat/QuatToMat3 preserves 90-deg Z rotation");
    }

    const std::array<float, 9> rotX180{
      1.0f,  0.0f,  0.0f,
      0.0f, -1.0f,  0.0f,
      0.0f,  0.0f, -1.0f
    };
    const auto mX180 = C::QuatToMat3(C::Mat3ToQuat(rotX180));
    for (std::size_t i = 0; i < 9; ++i) {
      Check(Near(mX180[i], rotX180[i], 1.0e-3f), "Mat3ToQuat/QuatToMat3 preserves 180-deg X rotation");
    }

    // Slerp shortest-arc handles antipodal hemisphere sign flip (-q == q)
    const C::PoseQuat qId{ 1.0f, 0.0f, 0.0f, 0.0f };
    const C::PoseQuat qNegZ90{ -qZ90.w, -qZ90.x, -qZ90.y, -qZ90.z };
    const auto qMid = C::SlerpQuat(qId, qNegZ90, 0.5f);
    const auto mMid = C::QuatToMat3(qMid);
    Check(Near(mMid[0], 0.70710678f, 1.0e-3f) && Near(mMid[3], 0.70710678f, 1.0e-3f),
      "SlerpQuat takes shortest arc (45 deg) despite negated target quaternion");

    // PoseHistory ring buffer: interpolates position, rotation, scale, and conservative bounds
    C::PoseHistory history{ 16, 1.0 };
    C::PoseSample s0{};
    s0.timestamp = 1.0;
    s0.nodes.push_back({ { 0.0f, 0.0f, 100.0f }, qId, 1.0f, false });
    s0.bounds.push_back({ { 0.0f, 0.0f, 100.0f }, 50.0f });

    C::PoseSample s1{};
    s1.timestamp = 1.2;
    s1.nodes.push_back({ { 0.0f, 200.0f, 120.0f }, qZ90, 1.2f, false });
    s1.bounds.push_back({ { 0.0f, 200.0f, 120.0f }, 60.0f });

    history.Push(s0);
    history.Push(s1);
    Check(history.Size() == 2, "PoseHistory stores pushed samples");

    const auto mid = history.SampleAt(1.1);
    Check(mid.has_value() && mid->nodes.size() == 1 && mid->bounds.size() == 1, "SampleAt returns interpolated pose");
    if (mid && !mid->nodes.empty() && !mid->bounds.empty()) {
      Check(Near(mid->nodes[0].position.y, 100.0f, 1.0e-2f) && Near(mid->nodes[0].position.z, 110.0f, 1.0e-2f),
        "PoseHistory linearly interpolates node world position");
      Check(Near(mid->nodes[0].scale, 1.1f, 1.0e-3f), "PoseHistory linearly interpolates scale");
      const auto midMat = C::QuatToMat3(mid->nodes[0].rotation);
      Check(Near(midMat[0], 0.70710678f, 1.0e-3f), "PoseHistory slerps node rotation");
      Check(mid->bounds[0].radius >= 150.0f, "CoverBound produces conservative enclosing culling sphere");
    }

    // Echo birth ramp and progressive cooling fade
    Check(Near(C::EchoBirthRamp(0.0, 0.05f), 0.0f), "birth ramp starts at zero");
    Check(Near(C::EchoBirthRamp(0.025, 0.05f), 0.5f), "birth ramp reaches 0.5 halfway to delay");
    Check(Near(C::EchoBirthRamp(0.20, 0.05f), 1.0f), "birth ramp clamps to 1.0 once past delay");

    C::CoolingGradient grad{};
    const auto nearEcho = C::SampleSmoothPhantomLook(grad, 0, 3, 1.0f);
    const auto farEcho = C::SampleSmoothPhantomLook(grad, 2, 3, 1.0f);
    Check(nearEcho.opacity > farEcho.opacity && nearEcho.intensity > farEcho.intensity,
      "trailing smooth phantom echoes cool and fade monotonically with echo index");
  }

  void TestPoseHistoryHighFpsRetention()
  {
    // Given 240 frames pushed at 144 FPS (~1.67 seconds) into PoseHistory(96, 1.5)
    // When sampling 1.2s behind the head and 3ms behind the head
    // Then full 1.5s retention window is preserved without truncating to 96/144=0.66s
    const C::PoseQuat qId{ 1.0f, 0.0f, 0.0f, 0.0f };
    C::PoseHistory history{ C::PoseHistory::kDefaultMaxSamples, 1.5 };
    constexpr double dt = 1.0 / 144.0;
    double now = 10.0;
    for (int i = 0; i <= 240; ++i) {
      now = 10.0 + static_cast<double>(i) * dt;
      C::PoseSample s{};
      s.timestamp = now;
      s.nodes.push_back({ { static_cast<float>((now - 10.0) * 100.0), 0.0f, 50.0f }, qId, 1.0f, false });
      s.bounds.push_back({ { static_cast<float>((now - 10.0) * 100.0), 0.0f, 50.0f }, 25.0f });
      history.Push(s);
    }

    const double span = history.LastTimestamp() - history.FirstTimestamp();
    Check(span >= 1.45, "144 FPS PoseHistory retains full ~1.5s window instead of truncating at 96 frames");
    Check(Near(static_cast<float>(history.LastTimestamp()), static_cast<float>(now), 1.0e-4f),
      "144 FPS PoseHistory preserves exact latest frame timestamp");

    const auto pastSample = history.SampleAt(now - 1.20);
    Check(pastSample.has_value() && !pastSample->nodes.empty() &&
            Near(pastSample->nodes[0].position.x, static_cast<float>((now - 1.20 - 10.0) * 100.0), 0.5f),
      "144 FPS PoseHistory interpolates accurately 1.2s in the past");

    const auto recentSample = history.SampleAt(now - 0.003);
    Check(recentSample.has_value() && !recentSample->nodes.empty() &&
            Near(recentSample->nodes[0].position.x, static_cast<float>((now - 0.003 - 10.0) * 100.0), 0.5f),
      "144 FPS PoseHistory interpolates cleanly between last committed keyframe and latest frame");
  }
}

int main()
{
  TestSurfacePolicies();
  TestNativeFadeOpacityContract();
  TestCoolingGradient();
  TestCadenceBudgetAndIdleEviction();
  TestSmoothPhantomPoseInterpolation();
  TestPoseHistoryHighFpsRetention();

  if (failures != 0) {
    std::fprintf(stderr, "CoverageTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("CoverageTests: all contracts passed");
  return 0;
}
