module;

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

export module Firebird.Guardian;

export namespace Firebird::Guardian
{
  inline constexpr float kSpawnInterval = 3.0f;
  inline constexpr float kMinSpawnInterval = 0.1f;
  inline constexpr float kMaxSpawnInterval = 300.0f;
  inline constexpr float kEnemyRadius = 1200.0f;
  inline constexpr float kMaxEnemyRadius = 30000.0f;
  inline constexpr float kOrbitRadius = 450.0f;
  inline constexpr float kMinOrbitRadius = 80.0f;
  inline constexpr float kMaxOrbitRadius = 5000.0f;
  inline constexpr float kWaitingSpeed = 450.0f;
  inline constexpr float kMinWaitingSpeed = 100.0f;
  inline constexpr float kMaxWaitingSpeed = 5000.0f;

  class Cadence
  {
  public:
    [[nodiscard]] bool Advance(
      std::uint16_t effect,
      float         elapsed,
      float         spawnInterval = kSpawnInterval) noexcept
    {
      if (!std::isfinite(elapsed) || elapsed < 0.0f ||
          !std::isfinite(spawnInterval) || spawnInterval < kMinSpawnInterval) {
        return false;
      }

      const float interval = std::floor(elapsed / spawnInterval);
      const bool sameEffect = effect_ == effect && elapsed >= lastElapsed_;
      const bool due = sameEffect && interval > lastInterval_;
      effect_ = effect;
      lastElapsed_ = elapsed;
      lastInterval_ = interval;
      return due;
    }

  private:
    std::optional<std::uint16_t> effect_{};
    float lastElapsed_{};
    float lastInterval_{};
  };

  [[nodiscard]] inline std::uint32_t EffectiveBirdLimit(
    std::optional<float> globalValue, std::uint32_t iniLimit, std::uint32_t maxActive) noexcept
  {
    const float limit = globalValue && std::isfinite(*globalValue) ? *globalValue : static_cast<float>(iniLimit);
    return static_cast<std::uint32_t>(
      std::clamp(limit, 1.0f, static_cast<float>(std::max(1u, maxActive))));
  }
}
