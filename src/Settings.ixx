module;

#include "PCH.h"

export module Firebird.Settings;
import Firebird.Config;

export namespace Firebird
{
  struct ResolvedProfile
  {
    RE::FormID                projectileFormId{};
    RE::FormID                fireTrailSpellFormId{};
    Config::ProjectileProfile config{};
  };

  class SettingsStore
  {
  public:
    void LoadIni()
    {
      limits_ = {};
      const auto path = std::filesystem::path{ "Data/SKSE/Plugins/Firebird.ini" };
      std::error_code ec;
      if (!std::filesystem::exists(path, ec)) {
        if (ec) {
          logger::warn("Firebird: INI existence check failed: {}", ec.message());
        } else {
          logger::info("Firebird: Firebird.ini not found, using defaults");
        }
        return;
      }

      std::ifstream input(path, std::ios::binary);
      if (!input) {
        logger::warn("Firebird: cannot open Firebird.ini, using defaults");
        return;
      }

      const std::string content(
        (std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>());
      const auto parsed = Config::ParseGlobalIni(content);
      limits_ = parsed.limits;
      for (const auto& warning : parsed.warnings) {
        logger::warn("Firebird: {}", warning);
      }

#ifndef FIREBIRD_DIAGNOSTICS
      if (limits_.verboseLog) {
        logger::warn("Firebird: VerboseLog=1 requires a diagnostics-enabled build");
      }
#endif
      logger::info(
        "Firebird: limits loaded (MaxActiveBirds={}, SlotsPerProjectile={}, TotalSlots={}, ClonesPerFrame={}, CloneBudgetMs={:.0f}, IdlePoolSeconds={:.0f})",
        limits_.maxActiveBirds,
        limits_.slotsPerProjectile,
        limits_.totalSlots,
        limits_.clonesPerFrame,
        limits_.cloneBudgetMs,
        limits_.idlePoolSeconds);
    }

    void LoadJsonProfiles()
    {
      profiles_.clear();
      const auto* dataHandler = RE::TESDataHandler::GetSingleton();
      if (!dataHandler) {
        logger::error("Firebird: TESDataHandler unavailable during DataLoaded");
        return;
      }

      const auto dir = std::filesystem::path{ "Data/SKSE/Plugins/Firebird" };
      std::error_code ec;
      if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        logger::info("Firebird: profile directory '{}' not present", dir.string());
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

      std::size_t loadedCount = 0;
      std::size_t unresolvedCount = 0;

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
          auto* projForm = const_cast<RE::TESDataHandler*>(dataHandler)
                             ->LookupForm<RE::BGSProjectile>(profile.projectile.localFormId, profile.projectile.plugin);
          if (!projForm) {
            ++unresolvedCount;
            logger::info(
              "Firebird: skipping unresolved projectile '{}|0x{:06X}' from '{}'",
              profile.projectile.plugin,
              profile.projectile.localFormId,
              file.filename().string());
            continue;
          }

          ResolvedProfile resolved{};
          resolved.projectileFormId = projForm->GetFormID();
          resolved.config = std::move(profile);

          if (resolved.config.fireTrail.enabled && resolved.config.fireTrail.spell) {
            const auto& spellSpec = *resolved.config.fireTrail.spell;
            auto* spellForm = const_cast<RE::TESDataHandler*>(dataHandler)
                                ->LookupForm<RE::SpellItem>(spellSpec.localFormId, spellSpec.plugin);
            if (!spellForm) {
              logger::warn(
                "Firebird: fireTrail spell '{}|0x{:06X}' not found for projectile {:08X}; fireTrail disabled",
                spellSpec.plugin,
                spellSpec.localFormId,
                resolved.projectileFormId);
              resolved.config.fireTrail.enabled = false;
            } else {
              const auto* avEffect = spellForm->GetAVEffect();
              if (!avEffect || !avEffect->data.projectileBase) {
                logger::warn(
                  "Firebird: fireTrail spell {:08X} lacks a projectile base; fireTrail disabled",
                  spellForm->GetFormID());
                resolved.config.fireTrail.enabled = false;
              } else {
                resolved.fireTrailSpellFormId = spellForm->GetFormID();
              }
            }
          }

          // Clamp per-profile pool slots to global SlotsPerProjectile limit.
          if (resolved.config.ghostTrail.poolSlots > limits_.slotsPerProjectile) {
            resolved.config.ghostTrail.poolSlots = limits_.slotsPerProjectile;
          }

          const RE::FormID key = resolved.projectileFormId;
          profiles_.insert_or_assign(key, std::move(resolved));
          ++loadedCount;
        }
      }

      logger::info(
        "Firebird: scanned {} JSON file(s), activated {} projectile profile(s), skipped {} unresolved",
        files.size(),
        loadedCount,
        unresolvedCount);
    }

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
    Config::GlobalLimits                          limits_{};
    std::unordered_map<RE::FormID, ResolvedProfile> profiles_;
  };
}
