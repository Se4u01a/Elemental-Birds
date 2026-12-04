module;

#include "PCH.h"
#include <atomic>
#include <mutex>

export module Firebird.Settings;
import Firebird.Config;
import Firebird.FlightMath;
import Firebird.ProjectileModes;

export namespace Firebird
{
  struct ResolvedProfile
  {
    explicit ResolvedProfile(Config::ProjectileProfile profile) :
      config(std::move(profile)),
      wingFlap_(config.wingAnimation.params)
    {}

    RE::FormID                projectileFormId{};
    RE::FormID                fireTrailSpellFormId{};
    std::string               displayName{};
    std::filesystem::path     sourceFile{};
    Config::ProjectileProfile config{};

    void SetConfig(Config::ProjectileProfile updated)
    {
      config = std::move(updated);
      wingFlap_ = Flight::PreparedWingFlapParams(config.wingAnimation.params);
    }

    [[nodiscard]] const Flight::PreparedWingFlapParams& WingFlap() const noexcept
    {
      return wingFlap_;
    }

  private:
    Flight::PreparedWingFlapParams wingFlap_;
  };

  struct ProfileSnapshotEntry
  {
    RE::FormID                projectileFormId{};
    std::string               displayName{};
    std::string               sourceFileName{};
    bool                      hasValidFireTrailSpell{ false };
    Config::ProjectileProfile config{};
  };

  struct SettingsSnapshot
  {
    Config::GlobalLimits              limits{};
    std::vector<ProfileSnapshotEntry> profiles{};
    std::uint64_t                     revision{ 0 };
  };

  class SettingsStore
  {
  public:
    static std::filesystem::path IniPath()
    {
      return std::filesystem::path{ "Data/SKSE/Plugins/Firebird.ini" };
    }

    static std::filesystem::path ProfilesDir()
    {
      return std::filesystem::path{ "Data/SKSE/Plugins/Firebird" };
    }

    void LoadIni()
    {
      Config::GlobalLimits loaded{};
      std::vector<std::string> warnings;
      const auto path = IniPath();
      std::error_code ec;
      if (!std::filesystem::exists(path, ec)) {
        if (ec) {
          logger::warn("Firebird: INI existence check failed: {}", ec.message());
        } else {
          logger::info("Firebird: Firebird.ini not found, using defaults");
        }
      } else {
        std::ifstream input(path, std::ios::binary);
        if (!input) {
          logger::warn("Firebird: cannot open Firebird.ini, using defaults");
        } else {
          const std::string content(
            (std::istreambuf_iterator<char>(input)),
            std::istreambuf_iterator<char>());
          auto parsed = Config::ParseGlobalIni(content);
          loaded = parsed.limits;
          warnings = std::move(parsed.warnings);
        }
      }

      for (const auto& warning : warnings) {
        logger::warn("Firebird: {}", warning);
      }

      {
        std::scoped_lock lock{ mutex_ };
        limits_ = loaded;
        for (auto& [_, prof] : profiles_) {
          if (prof.config.ghostTrail.poolSlots > limits_.slotsPerProjectile) {
            prof.config.ghostTrail.poolSlots = limits_.slotsPerProjectile;
          }
        }
        ++revision_;
      }

#ifndef FIREBIRD_DIAGNOSTICS
      if (loaded.verboseLog) {
        logger::warn("Firebird: VerboseLog=1 requires a diagnostics-enabled build");
      }
#endif
      logger::info(
        "Firebird: limits loaded (MaxActiveBirds={}, SlotsPerProjectile={}, TotalSlots={}, ClonesPerFrame={}, CloneBudgetMs={:.0f}, IdlePoolSeconds={:.0f})",
        loaded.maxActiveBirds,
        loaded.slotsPerProjectile,
        loaded.totalSlots,
        loaded.clonesPerFrame,
        loaded.cloneBudgetMs,
        loaded.idlePoolSeconds);
    }

    void LoadJsonProfiles()
    {
      auto* dataHandler = RE::TESDataHandler::GetSingleton();
      if (!dataHandler) {
        logger::error("Firebird: TESDataHandler unavailable during DataLoaded");
        return;
      }

      const auto dir = ProfilesDir();
      std::error_code ec;
      if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        logger::info("Firebird: profile directory '{}' not present", dir.string());
        std::scoped_lock lock{ mutex_ };
        profiles_.clear();
        profileOrder_.clear();
        ++revision_;
        return;
      }

      std::vector<std::filesystem::path> files;
      for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
          logger::warn("Firebird: error iterating '{}': {}", dir.string(), ec.message());
          break;
        }
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
          files.push_back(entry.path());
        }
      }
      std::sort(files.begin(), files.end());

      std::unordered_map<RE::FormID, ResolvedProfile> loadedProfiles;
      std::vector<RE::FormID> loadedOrder;
      std::size_t loadedCount = 0;
      std::size_t unresolvedCount = 0;

      Config::GlobalLimits currentLimits{};
      {
        std::scoped_lock lock{ mutex_ };
        currentLimits = limits_;
      }

      for (const auto& file : files) {
        std::ifstream input(file, std::ios::binary);
        if (!input) {
          logger::warn("Firebird: cannot read profile '{}'", file.string());
          continue;
        }
        const std::string text(
          (std::istreambuf_iterator<char>(input)),
          std::istreambuf_iterator<char>());

        auto parsed = Config::ParseProfilesJson(text);
        if (!parsed) {
          logger::error(
            "Firebird: failed to parse '{}' ({}:{}): {}",
            file.filename().string(),
            parsed.error().line,
            parsed.error().column,
            parsed.error().message);
          continue;
        }

        for (auto& profile : *parsed) {
          auto* projForm = dataHandler->LookupForm<RE::BGSProjectile>(
            profile.projectile.localFormId,
            profile.projectile.plugin);
          if (!projForm) {
            ++unresolvedCount;
            logger::info(
              "Firebird: skipping unresolved projectile '{}|0x{:06X}' from '{}'",
              profile.projectile.plugin,
              profile.projectile.localFormId,
              file.filename().string());
            continue;
          }

          ResolvedProfile resolved(std::move(profile));
          resolved.projectileFormId = projForm->GetFormID();
          resolved.sourceFile = file;
          const char* rawName = projForm->GetName();
          const std::string specStr = Config::FormatFormSpec(resolved.config.projectile);
          if (rawName && rawName[0] != '\0') {
            resolved.displayName = std::string(rawName) + " (" + specStr + ")";
          } else {
            resolved.displayName = specStr;
          }
          if (resolved.config.fireTrail.spell) {
            resolved.fireTrailSpellFormId = ResolveFireTrailSpell(
              dataHandler,
              *resolved.config.fireTrail.spell,
              resolved.projectileFormId,
              resolved.config.fireTrail.enabled);
            if (resolved.config.fireTrail.enabled && resolved.fireTrailSpellFormId == 0) {
              resolved.config.fireTrail.enabled = false;
            }
          }

          if (resolved.config.ghostTrail.poolSlots > currentLimits.slotsPerProjectile) {
            resolved.config.ghostTrail.poolSlots = currentLimits.slotsPerProjectile;
          }

          const RE::FormID key = resolved.projectileFormId;
          if (const auto previous = loadedProfiles.find(key); previous != loadedProfiles.end()) {
            logger::warn("Firebird: duplicate PROJ {} in '{}', overriding '{}'", specStr,
              file.filename().string(), previous->second.sourceFile.filename().string());
          } else {
            loadedOrder.push_back(key);
          }
          loadedProfiles.insert_or_assign(key, std::move(resolved));
          ++loadedCount;
        }
      }

      {
        std::scoped_lock lock{ mutex_ };
        profiles_ = std::move(loadedProfiles);
        profileOrder_ = std::move(loadedOrder);
        ++revision_;
      }

      logger::info(
        "Firebird: scanned {} JSON file(s), activated {} projectile profile(s), skipped {} unresolved",
        files.size(),
        loadedCount,
        unresolvedCount);
    }

    void ReloadAll()
    {
      LoadIni();
      LoadJsonProfiles();
    }

    // Must be called on the main thread (e.g. via SKSE TaskInterface).
    bool ApplyProfileConfig(RE::FormID projectileFormId, Config::ProjectileProfile updated)
    {
      std::scoped_lock lock{ mutex_ };
      const auto it = profiles_.find(projectileFormId);
      if (it == profiles_.end()) {
        return false;
      }

      auto& resolved = it->second;
      updated.projectile = resolved.config.projectile;
      if (updated.ghostTrail.poolSlots > limits_.slotsPerProjectile) {
        updated.ghostTrail.poolSlots = limits_.slotsPerProjectile;
      }
      if (updated.fireTrail.enabled && resolved.fireTrailSpellFormId == 0) {
        if (updated.fireTrail.spell) {
          if (auto* dataHandler = RE::TESDataHandler::GetSingleton()) {
            resolved.fireTrailSpellFormId = ResolveFireTrailSpell(
              dataHandler,
              *updated.fireTrail.spell,
              resolved.projectileFormId,
              true);
          }
        }
        if (resolved.fireTrailSpellFormId == 0) {
          updated.fireTrail.enabled = false;
        }
      }

      resolved.SetConfig(std::move(updated));
      ++revision_;
      return true;
    }

    // Must be called on the main thread (e.g. via SKSE TaskInterface).
    void ApplyGlobalLimits(const Config::GlobalLimits& updated)
    {
      std::scoped_lock lock{ mutex_ };
      limits_.maxActiveBirds = std::clamp(updated.maxActiveBirds, 1u, Flight::kMaxActiveBirds);
      limits_.slotsPerProjectile = std::clamp(updated.slotsPerProjectile, 1u, 256u);
      limits_.totalSlots = std::clamp(updated.totalSlots, 1u, 2048u);
      limits_.clonesPerFrame = std::clamp(updated.clonesPerFrame, 1u, 32u);
      limits_.cloneBudgetMs = std::clamp(updated.cloneBudgetMs, 1.0f, 100.0f);
      limits_.idlePoolSeconds = std::clamp(updated.idlePoolSeconds, 1.0f, 3600.0f);
      limits_.verboseLog = updated.verboseLog;

      for (auto& [_, prof] : profiles_) {
        if (prof.config.ghostTrail.poolSlots > limits_.slotsPerProjectile) {
          prof.config.ghostTrail.poolSlots = limits_.slotsPerProjectile;
        }
      }
      ++revision_;
    }

    bool SaveProfileToDisk(RE::FormID projectileFormId) const
    {
      std::filesystem::path targetFile;
      std::vector<Config::ProjectileProfile> activeInFile;
      {
        std::scoped_lock lock{ mutex_ };
        const auto it = profiles_.find(projectileFormId);
        if (it == profiles_.end() || it->second.sourceFile.empty()) {
          return false;
        }
        targetFile = it->second.sourceFile;
        for (const auto id : profileOrder_) {
          if (const auto pit = profiles_.find(id); pit != profiles_.end() && pit->second.sourceFile == targetFile) {
            activeInFile.push_back(pit->second.config);
          }
        }
      }

      // Preserve any unresolved profiles that may share the same JSON file.
      std::vector<Config::ProjectileProfile> merged;
      {
        std::ifstream existing(targetFile, std::ios::binary);
        if (existing) {
          const std::string text(
            (std::istreambuf_iterator<char>(existing)),
            std::istreambuf_iterator<char>());
          if (auto parsed = Config::ParseProfilesJson(text)) {
            merged = std::move(*parsed);
          }
        }
      }

      if (merged.empty()) {
        merged = std::move(activeInFile);
      } else {
        for (const auto& updated : activeInFile) {
          bool replaced = false;
          for (auto& entry : merged) {
            if (entry.projectile == updated.projectile) {
              entry = updated;
              replaced = true;
              break;
            }
          }
          if (!replaced) {
            merged.push_back(updated);
          }
        }
      }

      std::error_code ec;
      if (targetFile.has_parent_path()) {
        std::filesystem::create_directories(targetFile.parent_path(), ec);
      }

      const std::string serialized = Config::SerializeProfilesJson(merged);
      std::ofstream out(targetFile, std::ios::binary | std::ios::trunc);
      if (!out) {
        logger::error("Firebird: failed to write profile JSON '{}'", targetFile.string());
        return false;
      }
      out.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
      if (!out.good()) {
        logger::error("Firebird: write error saving '{}'", targetFile.string());
        return false;
      }
      logger::info("Firebird: saved {} profile(s) to '{}'", merged.size(), targetFile.filename().string());
      return true;
    }

    bool SaveIniToDisk() const
    {
      Config::GlobalLimits copy{};
      {
        std::scoped_lock lock{ mutex_ };
        copy = limits_;
      }

      const auto path = IniPath();
      std::error_code ec;
      if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
      }

      const std::string serialized = Config::SerializeGlobalIni(copy);
      std::ofstream out(path, std::ios::binary | std::ios::trunc);
      if (!out) {
        logger::error("Firebird: failed to write '{}'", path.string());
        return false;
      }
      out.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
      if (!out.good()) {
        logger::error("Firebird: write error saving '{}'", path.string());
        return false;
      }
      logger::info("Firebird: saved global limits to '{}'", path.filename().string());
      return true;
    }

    // Lock-free hint updated when the player casts a tracked bird so SKSE Menu Framework
    // automatically focuses the profile of the bird currently being tested.
    void RecordLastCast(RE::FormID projectileBaseId) const noexcept
    {
      if (projectileBaseId != 0) {
        lastCastProjectileId_.store(projectileBaseId, std::memory_order_relaxed);
      }
    }

    [[nodiscard]] RE::FormID LastCastProjectileId() const noexcept
    {
      return lastCastProjectileId_.load(std::memory_order_relaxed);
    }

    // Thread-safe copy for ImGui / SKSE Menu Framework UI rendering.
    [[nodiscard]] SettingsSnapshot Snapshot() const
    {
      std::scoped_lock lock{ mutex_ };
      SettingsSnapshot snap{};
      snap.limits = limits_;
      snap.revision = revision_;
      snap.profiles.reserve(profileOrder_.size());
      for (const auto id : profileOrder_) {
        if (const auto it = profiles_.find(id); it != profiles_.end()) {
          snap.profiles.push_back(ProfileSnapshotEntry{
            .projectileFormId = it->second.projectileFormId,
            .displayName = it->second.displayName,
            .sourceFileName = it->second.sourceFile.filename().string(),
            .hasValidFireTrailSpell = it->second.fireTrailSpellFormId != 0,
            .config = it->second.config
          });
        }
      }
      return snap;
    }

    [[nodiscard]] std::uint64_t Revision() const noexcept
    {
      std::scoped_lock lock{ mutex_ };
      return revision_;
    }

    // Main-thread accessors (never race with main-thread AddTask mutators).
    [[nodiscard]] const Config::GlobalLimits& Limits() const noexcept
    {
      return limits_;
    }

    [[nodiscard]] const ResolvedProfile* FindProfile(RE::FormID projectileBaseId) const noexcept
    {
      const auto it = profiles_.find(projectileBaseId);
      return it != profiles_.end() ? &it->second : nullptr;
    }

    [[nodiscard]] std::size_t ProfileCount() const noexcept
    {
      return profiles_.size();
    }

  private:
    static RE::FormID ResolveFireTrailSpell(
      RE::TESDataHandler*     dataHandler,
      const Config::FormSpec& spellSpec,
      RE::FormID              projectileFormId,
      bool                    warnIfMissing)
    {
      auto* spellForm = dataHandler->LookupForm<RE::SpellItem>(spellSpec.localFormId, spellSpec.plugin);
      if (!spellForm) {
        if (warnIfMissing) {
          logger::warn(
            "Firebird: fireTrail spell '{}|0x{:06X}' not found for projectile {:08X}; fireTrail disabled",
            spellSpec.plugin,
            spellSpec.localFormId,
            projectileFormId);
        }
        return 0;
      }
      const auto* avEffect = spellForm->GetAVEffect();
      if (!avEffect || !avEffect->data.projectileBase) {
        if (warnIfMissing) {
          logger::warn(
            "Firebird: fireTrail spell {:08X} lacks a projectile base; fireTrail disabled",
            spellForm->GetFormID());
        }
        return 0;
      }
      return spellForm->GetFormID();
    }

    mutable std::mutex                              mutex_;
    Config::GlobalLimits                            limits_{};
    std::unordered_map<RE::FormID, ResolvedProfile> profiles_;
    std::vector<RE::FormID>                         profileOrder_;
    std::uint64_t                                   revision_{ 0 };
    mutable std::atomic<RE::FormID>                 lastCastProjectileId_{ 0 };
  };
}
