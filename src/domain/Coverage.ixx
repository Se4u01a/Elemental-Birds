module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string_view>
#include <vector>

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

  // ---- Dreamsleeve-style Smooth Phantom Echoes (pure-domain pose interpolation) ----

  enum class GhostTrailMode : std::uint8_t
  {
    Stepped = 0,       // Classic discrete frozen ghost snapshots
    SmoothPhantom = 1  // Continuous Dreamsleeve-style interpolated trailing phantom echoes
  };

  struct PoseVec3
  {
    float x{ 0.0f };
    float y{ 0.0f };
    float z{ 0.0f };
  };

  inline constexpr PoseVec3 MixVec3(const PoseVec3& a, const PoseVec3& b, float t) noexcept
  {
    return {
      a.x + (b.x - a.x) * t,
      a.y + (b.y - a.y) * t,
      a.z + (b.z - a.z) * t
    };
  }

  inline float DistanceVec3(const PoseVec3& a, const PoseVec3& b) noexcept
  {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float dz = b.z - a.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
  }

  struct PoseQuat
  {
    float w{ 1.0f };
    float x{ 0.0f };
    float y{ 0.0f };
    float z{ 0.0f };
  };

  inline PoseQuat NormalizeQuat(const PoseQuat& q) noexcept
  {
    const float lenSq = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
    if (!std::isfinite(lenSq) || lenSq <= 1.0e-12f) {
      return { 1.0f, 0.0f, 0.0f, 0.0f };
    }
    const float inv = 1.0f / std::sqrt(lenSq);
    return { q.w * inv, q.x * inv, q.y * inv, q.z * inv };
  }

  // Converts a row-major 3x3 right-handed rotation matrix (Skyrim NiMatrix3 convention: v' = M * v)
  // into a unit quaternion using Shepperd's numerically stable branch selection.
  inline PoseQuat Mat3ToQuat(const std::array<float, 9>& m) noexcept
  {
    const float trace = m[0] + m[4] + m[8];
    PoseQuat q{};
    if (trace > 0.0f) {
      const float s = std::sqrt(trace + 1.0f) * 2.0f;
      q.w = 0.25f * s;
      q.x = (m[7] - m[5]) / s;
      q.y = (m[2] - m[6]) / s;
      q.z = (m[3] - m[1]) / s;
    } else if (m[0] > m[4] && m[0] > m[8]) {
      const float s = std::sqrt(std::max(1.0e-12f, 1.0f + m[0] - m[4] - m[8])) * 2.0f;
      q.w = (m[7] - m[5]) / s;
      q.x = 0.25f * s;
      q.y = (m[1] + m[3]) / s;
      q.z = (m[2] + m[6]) / s;
    } else if (m[4] > m[8]) {
      const float s = std::sqrt(std::max(1.0e-12f, 1.0f + m[4] - m[0] - m[8])) * 2.0f;
      q.w = (m[2] - m[6]) / s;
      q.x = (m[1] + m[3]) / s;
      q.y = 0.25f * s;
      q.z = (m[5] + m[7]) / s;
    } else {
      const float s = std::sqrt(std::max(1.0e-12f, 1.0f + m[8] - m[0] - m[4])) * 2.0f;
      q.w = (m[3] - m[1]) / s;
      q.x = (m[2] + m[6]) / s;
      q.y = (m[5] + m[7]) / s;
      q.z = 0.25f * s;
    }
    return NormalizeQuat(q);
  }

  // Converts a unit quaternion back to a row-major 3x3 rotation matrix (Skyrim NiMatrix3 convention).
  inline std::array<float, 9> QuatToMat3(const PoseQuat& rawQ) noexcept
  {
    const PoseQuat q = NormalizeQuat(rawQ);
    const float xx = q.x * q.x;
    const float yy = q.y * q.y;
    const float zz = q.z * q.z;
    const float xy = q.x * q.y;
    const float xz = q.x * q.z;
    const float yz = q.y * q.z;
    const float wx = q.w * q.x;
    const float wy = q.w * q.y;
    const float wz = q.w * q.z;
    return {
      1.0f - 2.0f * (yy + zz), 2.0f * (xy - wz),        2.0f * (xz + wy),
      2.0f * (xy + wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz - wx),
      2.0f * (xz - wy),        2.0f * (yz + wx),        1.0f - 2.0f * (xx + yy)
    };
  }

  // Shortest-arc spherical linear interpolation (handles antipodal hemisphere flip cleanly).
  inline PoseQuat SlerpQuat(const PoseQuat& rawA, const PoseQuat& rawB, float t) noexcept
  {
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const PoseQuat a = NormalizeQuat(rawA);
    PoseQuat b = NormalizeQuat(rawB);

    float dot = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (dot < 0.0f) {
      b = { -b.w, -b.x, -b.y, -b.z };
      dot = -dot;
    }

    if (dot > 0.9995f) {
      return NormalizeQuat({
        a.w + (b.w - a.w) * clamped,
        a.x + (b.x - a.x) * clamped,
        a.y + (b.y - a.y) * clamped,
        a.z + (b.z - a.z) * clamped
      });
    }

    const float theta0 = std::acos(std::clamp(dot, -1.0f, 1.0f));
    const float sinTheta0 = std::sin(theta0);
    if (std::abs(sinTheta0) < 1.0e-6f) {
      return a;
    }
    const float theta = theta0 * clamped;
    const float s0 = std::sin(theta0 - theta) / sinTheta0;
    const float s1 = std::sin(theta) / sinTheta0;
    return NormalizeQuat({
      a.w * s0 + b.w * s1,
      a.x * s0 + b.x * s1,
      a.y * s0 + b.y * s1,
      a.z * s0 + b.z * s1
    });
  }

  struct PoseTransform
  {
    PoseVec3 position{};
    PoseQuat rotation{};
    float    scale{ 1.0f };
    bool     hidden{ false };
  };

  struct PoseBound
  {
    PoseVec3 center{};
    float    radius{ 0.0f };
  };

  // Conservative culling sphere enclosing both bounding spheres (Dreamsleeve Playback::Motion::Cover).
  inline PoseBound CoverBound(const PoseBound& a, const PoseBound& b) noexcept
  {
    const PoseVec3 center = MixVec3(a.center, b.center, 0.5f);
    const float radius = std::max(a.radius, b.radius) + DistanceVec3(a.center, b.center) * 0.5f;
    return { center, radius };
  }

  struct PoseSample
  {
    double                     timestamp{ 0.0 };
    std::vector<PoseTransform> nodes;
    std::vector<PoseBound>     bounds;
  };

  inline PoseSample InterpolatePose(const PoseSample& a, const PoseSample& b, float t)
  {
    const float u = std::clamp(t, 0.0f, 1.0f);
    PoseSample out;
    out.timestamp = a.timestamp + (b.timestamp - a.timestamp) * static_cast<double>(u);

    const std::size_t nodeCount = std::min(a.nodes.size(), b.nodes.size());
    out.nodes.resize(nodeCount);
    for (std::size_t i = 0; i < nodeCount; ++i) {
      const auto& lhs = a.nodes[i];
      const auto& rhs = b.nodes[i];
      out.nodes[i] = PoseTransform{
        .position = MixVec3(lhs.position, rhs.position, u),
        .rotation = SlerpQuat(lhs.rotation, rhs.rotation, u),
        .scale = lhs.scale + (rhs.scale - lhs.scale) * u,
        .hidden = u < 1.0f ? lhs.hidden : rhs.hidden
      };
    }

    const std::size_t boundCount = std::min(a.bounds.size(), b.bounds.size());
    out.bounds.resize(boundCount);
    for (std::size_t i = 0; i < boundCount; ++i) {
      out.bounds[i] = CoverBound(a.bounds[i], b.bounds[i]);
    }
    return out;
  }

  // Ring buffer of live bird node poses sampled at arbitrary trailing delays for smooth phantom echoes.
  // Throttles committed keyframes by retentionSeconds / (maxSamples - 2) while tracking the latest
  // frame so the full retention window is preserved even at high frame rates (144+ FPS).
  class PoseHistory
  {
  public:
    static constexpr std::size_t kDefaultMaxSamples = 96;

    explicit PoseHistory(std::size_t maxSamples = kDefaultMaxSamples, double retentionSeconds = 1.5) noexcept
      : maxSamples_(std::max<std::size_t>(2, maxSamples))
      , retentionSeconds_(std::max(0.1, retentionSeconds))
      , minSampleInterval_(
          retentionSeconds_ / static_cast<double>(std::max<std::size_t>(1, maxSamples_ > 2 ? maxSamples_ - 2 : 1)))
    {}

    void Clear() noexcept
    {
      samples_.clear();
      latest_.reset();
    }

    [[nodiscard]] bool Empty() const noexcept { return samples_.empty(); }
    [[nodiscard]] std::size_t Size() const noexcept { return samples_.size() + (latest_ ? 1u : 0u); }
    [[nodiscard]] double FirstTimestamp() const noexcept { return samples_.empty() ? 0.0 : samples_.front().timestamp; }
    [[nodiscard]] double LastTimestamp() const noexcept
    {
      if (latest_) {
        return latest_->timestamp;
      }
      return samples_.empty() ? 0.0 : samples_.back().timestamp;
    }

    void Push(PoseSample sample)
    {
      if (!std::isfinite(sample.timestamp)) {
        return;
      }
      if (!samples_.empty()) {
        const double lastTs = LastTimestamp();
        // Guard against non-monotonic timestamps or topology changes.
        if (sample.timestamp < lastTs ||
            sample.nodes.size() != samples_.back().nodes.size()) {
          samples_.clear();
          latest_.reset();
        } else if (sample.timestamp <= lastTs + 1.0e-6) {
          if (latest_) {
            *latest_ = std::move(sample);
          } else {
            samples_.back() = std::move(sample);
          }
          return;
        }
      }

      if (samples_.empty()) {
        samples_.push_back(std::move(sample));
        latest_.reset();
        return;
      }

      const double elapsedSinceCommitted = sample.timestamp - samples_.back().timestamp;
      if (elapsedSinceCommitted + 1.0e-9 < minSampleInterval_) {
        latest_ = std::move(sample);
      } else {
        samples_.push_back(std::move(sample));
        latest_.reset();
      }

      const double cutoff = LastTimestamp() - retentionSeconds_;
      while (samples_.size() > 2 && samples_[1].timestamp < cutoff) {
        samples_.pop_front();
      }
      while (samples_.size() > maxSamples_) {
        samples_.pop_front();
      }
    }

    [[nodiscard]] std::optional<PoseSample> SampleAt(double targetTime) const
    {
      if (samples_.empty() || !std::isfinite(targetTime)) {
        return std::nullopt;
      }
      if (targetTime <= samples_.front().timestamp) {
        return samples_.front();
      }
      if (latest_) {
        if (targetTime >= latest_->timestamp) {
          return *latest_;
        }
        if (targetTime >= samples_.back().timestamp) {
          const double span = latest_->timestamp - samples_.back().timestamp;
          const float t = span > 1.0e-7 ? static_cast<float>((targetTime - samples_.back().timestamp) / span) : 1.0f;
          return InterpolatePose(samples_.back(), *latest_, t);
        }
      } else if (samples_.size() == 1 || targetTime >= samples_.back().timestamp) {
        return samples_.back();
      }
      for (std::size_t i = 1; i < samples_.size(); ++i) {
        const auto& a = samples_[i - 1];
        const auto& b = samples_[i];
        if (targetTime <= b.timestamp) {
          const double span = b.timestamp - a.timestamp;
          const float t = span > 1.0e-7 ? static_cast<float>((targetTime - a.timestamp) / span) : 1.0f;
          return InterpolatePose(a, b, t);
        }
      }
      return latest_ ? *latest_ : samples_.back();
    }

  private:
    std::size_t               maxSamples_;
    double                    retentionSeconds_;
    double                    minSampleInterval_;
    std::deque<PoseSample>    samples_;
    std::optional<PoseSample> latest_;
  };

  // Smooth birth ramp so trailing phantom echoes emerge softly out of the bird instead of popping in.
  inline float EchoBirthRamp(double birdAgeSeconds, float delaySeconds) noexcept
  {
    if (delaySeconds <= 1.0e-4f) {
      return 1.0f;
    }
    if (birdAgeSeconds <= 0.0) {
      return 0.0f;
    }
    return std::clamp(static_cast<float>(birdAgeSeconds / static_cast<double>(delaySeconds)), 0.0f, 1.0f);
  }

  // Samples visual appearance for smooth trailing echo index `echoIndex` out of `echoCount`
  // with optional alpha multiplier (birth ramp * coast-out fade).
  inline SampledLook SampleSmoothPhantomLook(
    const CoolingGradient& gradient,
    std::uint32_t          echoIndex,
    std::uint32_t          echoCount,
    float                  alphaScale) noexcept
  {
    const float denom = static_cast<float>(std::max<std::uint32_t>(1u, echoCount) + 1u);
    const float progress = std::clamp(static_cast<float>(echoIndex + 1u) / denom, 0.0f, 1.0f);
    auto look = SampleCoolingGradient(gradient, progress);
    const float clampedScale = std::isfinite(alphaScale) ? std::clamp(alphaScale, 0.0f, 1.0f) : 0.0f;
    look.opacity = ObjectFadeOpacity(look.opacity * clampedScale);
    return look;
  }
}
