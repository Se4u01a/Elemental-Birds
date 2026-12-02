module;

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

export module Firebird.Coverage;

export namespace Firebird::Coverage
{
  enum class SurfacePolicy : std::uint8_t
  {
    Actor = 0,
    Projectile
  };

  enum class Shading : std::uint8_t
  {
    Unsupported = 0,
    Lighting,
    Effect
  };

  enum class Skinning : std::uint8_t
  {
    Rigid = 0,
    Skinned
  };

  enum class Role : std::uint8_t
  {
    Ordinary = 0,
    Decal,
    WeaponBlood,
    ParticleBillboard
  };

  // Vertex-format evidence. Unknown means the description was not populated when the
  // surface was inspected, which proves nothing and must not exclude it.
  enum class Normals : std::uint8_t
  {
    Unknown = 0,
    Present,
    Absent
  };

  enum class Exclusion : std::uint8_t
  {
    Overlay = 0,
    Invisible,
    NoNormals,
    Decal,
    AuxiliaryEffect,
    ParticleBillboard,
    Unsupported
  };

  struct SourceSurface
  {
    std::string_view name;
    Shading          shading{ Shading::Unsupported };
    Skinning         skinning{ Skinning::Rigid };
    Role             role{ Role::Ordinary };
    float            propertyAlpha{ 1.0f };
    float            materialAlpha{ 1.0f };
    Normals          normals{ Normals::Unknown };
  };

  inline std::optional<Exclusion> Exclude(
    const SourceSurface& source,
    SurfacePolicy        policy = SurfacePolicy::Projectile) noexcept
  {
    if (source.name.find(" [Ovl") != source.name.npos || source.name.find(" [SOvl") != source.name.npos) {
      return Exclusion::Overlay;
    }
    if (source.propertyAlpha <= 0.0f || source.materialAlpha <= 0.0f) {
      return Exclusion::Invisible;
    }
    if (source.shading == Shading::Unsupported) {
      return Exclusion::Unsupported;
    }
    if (source.role == Role::ParticleBillboard) {
      return Exclusion::ParticleBillboard;
    }
    if (source.role == Role::WeaponBlood) {
      return Exclusion::Decal;
    }
    if (source.skinning == Skinning::Rigid) {
      if (source.role == Role::Decal) {
        return Exclusion::Decal;
      }
      if (policy == SurfacePolicy::Actor && source.shading == Shading::Effect) {
        return Exclusion::AuxiliaryEffect;
      }
    }
    // Under Actor policy, rigid meshes without normals render black under a lighting material.
    // Under Projectile policy, rigid effect meshes (such as flame wings) are explicitly allowed,
    // while rigid lit meshes without normals remain excluded.
    const bool rejectMissingNormals =
      source.skinning == Skinning::Rigid &&
      source.normals == Normals::Absent &&
      (policy == SurfacePolicy::Actor || source.shading != Shading::Effect);
    if (rejectMissingNormals) {
      return Exclusion::NoNormals;
    }
    return std::nullopt;
  }

  // Both passes share NiAlphaProperty, but only the colour shader multiplies
  // texture alpha by object fade. A positive shared cutoff would therefore
  // produce invisible depth-writing texels as the ghost fades. Zero keeps
  // soft coverage in colour; native Utility depth rejects alpha below 1/255.
  inline constexpr std::uint8_t silhouetteCutoutReference = 0;

  constexpr float ObjectFadeOpacity(float opacity) noexcept
  {
    if (opacity <= 0.0f) {
      return 0.0f;
    }
    constexpr float maximumBlendedFade = 0x1.fffffep-1f;
    return opacity >= 1.0f ? maximumBlendedFade : opacity;
  }

  struct ColorRGBA
  {
    float r{ 1.0f };
    float g{ 1.0f };
    float b{ 1.0f };
    float a{ 1.0f };
  };

  struct CoolingGradient
  {
    ColorRGBA startColor{ 1.0f, 0.85f, 0.25f, 0.65f };
    ColorRGBA endColor{ 0.9f, 0.12f, 0.02f, 0.0f };
    float     startIntensity{ 3.5f };
    float     endIntensity{ 0.8f };
    float     rimPower{ 2.0f };
  };

  struct SampledLook
  {
    float red{};
    float green{};
    float blue{};
    float opacity{};
    float intensity{};
    float rimPower{};
  };

  inline SampledLook SampleCoolingGradient(const CoolingGradient& gradient, float progress) noexcept
  {
    const float t = std::isfinite(progress) ? std::clamp(progress, 0.0f, 1.0f) : 1.0f;
    const auto lerp = [t](float a, float b) noexcept {
      return a + (b - a) * t;
    };

    const float rawAlpha = std::clamp(lerp(gradient.startColor.a, gradient.endColor.a), 0.0f, 1.0f);
    // Ensure silhouettes always reach full invisibility at end of life even if endColor.a > 0.
    const float lifeFade = 1.0f - t;
    const float effectiveAlpha = gradient.endColor.a <= 0.0f ? rawAlpha : rawAlpha * lifeFade;

    return SampledLook{
      .red = std::clamp(lerp(gradient.startColor.r, gradient.endColor.r), 0.0f, 1.0f),
      .green = std::clamp(lerp(gradient.startColor.g, gradient.endColor.g), 0.0f, 1.0f),
      .blue = std::clamp(lerp(gradient.startColor.b, gradient.endColor.b), 0.0f, 1.0f),
      .opacity = ObjectFadeOpacity(effectiveAlpha),
      .intensity = std::max(0.0f, lerp(gradient.startIntensity, gradient.endIntensity)),
      .rimPower = std::max(0.0f, gradient.rimPower)
    };
  }

  // Per-bird silhouette emission cadence. Prevents burst flooding after a frame hitch
  // by scheduling the next emission strictly relative to `now`.
  struct GhostCadence
  {
    bool   armed{ false };
    double nextSpawnTime{ 0.0 };

    void Reset() noexcept
    {
      armed = false;
      nextSpawnTime = 0.0;
    }

    bool ConsumeDue(double now, float spawnInterval) noexcept
    {
      if (!std::isfinite(now) || !std::isfinite(spawnInterval) || spawnInterval <= 0.0f) {
        return false;
      }
      if (!armed) {
        armed = true;
        nextSpawnTime = now + static_cast<double>(spawnInterval);
        return true;
      }
      if (now + 1.0e-6 < nextSpawnTime) {
        return false;
      }
      nextSpawnTime = now + static_cast<double>(spawnInterval);
      return true;
    }
  };

  // Frame-local cold clone budget (limits both count and cumulative wall-clock ms).
  class CloneBudget
  {
  public:
    constexpr CloneBudget(std::size_t maxClones, double maxBudgetMs) noexcept
      : maxClones_(maxClones), maxBudgetMs_(maxBudgetMs)
    {}

    [[nodiscard]] bool CanClone() const noexcept
    {
      if (maxClones_ == 0 || usedClones_ >= maxClones_) {
        return false;
      }
      if (usedClones_ > 0 && maxBudgetMs_ > 0.0 && spentMs_ >= maxBudgetMs_) {
        return false;
      }
      return true;
    }

    void RecordClone(double durationMs) noexcept
    {
      ++usedClones_;
      if (std::isfinite(durationMs) && durationMs > 0.0) {
        spentMs_ += durationMs;
      }
    }

    [[nodiscard]] std::size_t UsedClones() const noexcept { return usedClones_; }
    [[nodiscard]] double      SpentMs() const noexcept { return spentMs_; }

  private:
    std::size_t maxClones_{ 0 };
    double      maxBudgetMs_{ 0.0 };
    std::size_t usedClones_{ 0 };
    double      spentMs_{ 0.0 };
  };

  constexpr bool IsPoolIdleExpired(
    bool   hasActiveGhosts,
    double lastActivityTime,
    double now,
    float  idlePoolSeconds) noexcept
  {
    if (hasActiveGhosts || idlePoolSeconds <= 0.0f) {
      return false;
    }
    return (now - lastActivityTime) >= static_cast<double>(idlePoolSeconds);
  }
}
