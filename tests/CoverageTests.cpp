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
}

int main()
{
  TestSurfacePolicies();
  TestNativeFadeOpacityContract();
  TestCoolingGradient();
  TestCadenceBudgetAndIdleEviction();

  if (failures != 0) {
    std::fprintf(stderr, "CoverageTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("CoverageTests: all contracts passed");
  return 0;
}
