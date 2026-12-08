module;

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

export module Firebird.ProjectileModes;

export namespace Firebird::Flight
{
  inline constexpr std::uint32_t kMaxActiveBirds = 256;
  inline constexpr std::uint32_t kMaxInitialSuppressRules = 64;

  enum class SessionReset : std::uint32_t
  {
    None = 0,
    LocationChange = 1u << 0,
    PlayerDeath = 1u << 1
  };

  // Event sinks can signal from any thread. Only the frame owner consumes the request.
  class SessionResetSignal
  {
  public:
    void Request(SessionReset cause) noexcept
    {
      pending_.fetch_or(static_cast<std::uint32_t>(cause), std::memory_order_relaxed);
    }

    [[nodiscard]] SessionReset Consume() noexcept
    {
      const auto pending = pending_.exchange(0, std::memory_order_relaxed);
      if ((pending & static_cast<std::uint32_t>(SessionReset::PlayerDeath)) != 0) {
        return SessionReset::PlayerDeath;
      }
      return static_cast<SessionReset>(pending);
    }

  private:
    std::atomic<std::uint32_t> pending_{ 0 };
  };

  struct ProjectileMode
  {
    std::uint32_t formId{};
    float         gravityScale{ 1.0f };
    bool          ignoreCollisions{ false };
  };

  struct ProjectileModeView
  {
    float gravityScale{ 1.0f };
    bool  ignoreCollisions{ false };
  };

  enum class InitialSuppressCaster : std::uint8_t
  {
    Both = 0,
    Player = 1,
    NPC = 2
  };

  struct InitialSuppressRule
  {
    std::uint32_t         baseFormId{};
    InitialSuppressCaster casterFilter{ InitialSuppressCaster::Both };
    bool                  ignoreCollisions{ false };
  };

  // One main-thread writer. Worker hooks get a coherent value or use the engine default.
  class ProjectileModeSnapshot
  {
  public:
    void Publish(std::span<const ProjectileMode> entries) noexcept
    {
      revision_.fetch_add(1);
      const auto count = std::min(entries.size(), slots_.size());
      for (std::size_t i = 0; i < count; ++i) {
        const auto& entry = entries[i];
        const auto packed = (std::uint64_t{ entry.formId } << 32) | std::bit_cast<std::uint32_t>(entry.gravityScale);
        slots_[i].store(packed);
        flags_[i].store(entry.ignoreCollisions ? kFlagIgnoreCollisions : 0u);
      }
      count_.store(static_cast<std::uint32_t>(count));
      revision_.fetch_add(1);
    }

    void PublishInitialSuppress(std::span<const InitialSuppressRule> rules) noexcept
    {
      suppressRevision_.fetch_add(1);
      const auto count = std::min(rules.size(), suppressSlots_.size());
      for (std::size_t i = 0; i < count; ++i) {
        const auto& rule = rules[i];
        const std::uint32_t meta =
          (rule.ignoreCollisions ? kFlagIgnoreCollisions : 0u) |
          (static_cast<std::uint32_t>(rule.casterFilter) << kShiftCasterFilter);
        const auto packed = (std::uint64_t{ rule.baseFormId } << 32) | std::uint64_t{ meta };
        suppressSlots_[i].store(packed);
      }
      suppressCount_.store(static_cast<std::uint32_t>(count));
      suppressRevision_.fetch_add(1);
    }

    [[nodiscard]] std::optional<ProjectileModeView> FindMode(std::uint32_t formId) const noexcept
    {
      const auto revision = revision_.load();
      if (formId == 0 || (revision & 1u) != 0) {
        return std::nullopt;
      }
      const auto count = count_.load();
      for (std::uint32_t i = 0; i < count; ++i) {
        const auto packed = slots_[i].load();
        if (static_cast<std::uint32_t>(packed >> 32) == formId) {
          const auto flags = flags_[i].load();
          if (revision_.load() == revision) {
            return ProjectileModeView{
              .gravityScale = std::bit_cast<float>(static_cast<std::uint32_t>(packed)),
              .ignoreCollisions = (flags & kFlagIgnoreCollisions) != 0u
            };
          }
          return std::nullopt;
        }
      }
      return std::nullopt;
    }

    [[nodiscard]] std::optional<float> FindGravityScale(std::uint32_t formId) const noexcept
    {
      if (const auto mode = FindMode(formId)) {
        return mode->gravityScale;
      }
      return std::nullopt;
    }

    [[nodiscard]] bool ShouldIgnoreInitialCollision(
      std::uint32_t baseFormId,
      bool          shooterIsPlayer) const noexcept
    {
      const auto revision = suppressRevision_.load();
      if (baseFormId == 0 || (revision & 1u) != 0) {
        return false;
      }
      const auto count = suppressCount_.load();
      for (std::uint32_t i = 0; i < count; ++i) {
        const auto packed = suppressSlots_[i].load();
        if (static_cast<std::uint32_t>(packed >> 32) == baseFormId) {
          const auto meta = static_cast<std::uint32_t>(packed & 0xFFFFFFFFu);
          if (suppressRevision_.load() != revision) {
            return false;
          }
          if ((meta & kFlagIgnoreCollisions) == 0u) {
            return false;
          }
          const auto filter = static_cast<InitialSuppressCaster>((meta >> kShiftCasterFilter) & 0x3u);
          switch (filter) {
            case InitialSuppressCaster::Player:
              return shooterIsPlayer;
            case InitialSuppressCaster::NPC:
              return !shooterIsPlayer;
            case InitialSuppressCaster::Both:
            default:
              return true;
          }
        }
      }
      return false;
    }

  private:
    static constexpr std::uint32_t kFlagIgnoreCollisions = 1u << 0;
    static constexpr std::uint32_t kShiftCasterFilter = 1u;

    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

    std::array<std::atomic<std::uint64_t>, kMaxActiveBirds>          slots_{};
    std::array<std::atomic<std::uint32_t>, kMaxActiveBirds>          flags_{};
    std::atomic<std::uint64_t>                                       revision_{ 0 };
    std::atomic<std::uint32_t>                                       count_{ 0 };

    std::array<std::atomic<std::uint64_t>, kMaxInitialSuppressRules> suppressSlots_{};
    std::atomic<std::uint64_t>                                       suppressRevision_{ 0 };
    std::atomic<std::uint32_t>                                       suppressCount_{ 0 };
  };
}
