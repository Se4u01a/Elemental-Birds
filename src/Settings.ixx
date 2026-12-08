module;

#include "PCH.h"
#include "GuardianForms.h"
#include <mutex>

export module Firebird.Settings;
import Firebird.Config;
import Firebird.FlightMath;
import Firebird.Guardian;
import Firebird.SpellMenu;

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
    std::string               sourceFileName{};
    bool                      hasValidFireTrailSpell{ false };
    Config::ProjectileProfile config{};
  };

  struct SettingsSnapshot
  {
    Config::GlobalLimits              limits{};
    std::vector<ProfileSnapshotEntry> profiles{};
    std::vector<SpellMenu::Entry>      spells{};
    std::uint64_t                     revision{ 0 };
  };

  struct GuardianBinding
  {
    RE::EffectSetting* effect{};
    RE::SpellItem* attack{};
    RE::BGSProjectile* projectile{};
  };

  using GuardianBindings = std::array<GuardianBinding, GuardianForms::kSpells.size()>;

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
        "Firebird: limits loaded (MaxActiveBirds={}, MaxPlayerPatrols={}, SlotsPerProjectile={}, TotalSlots={}, ClonesPerFrame={}, CloneBudgetMs={:.0f}, IdlePoolSeconds={:.0f})",
        loaded.maxActiveBirds,
        loaded.maxPlayerPatrols,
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

      birdLimit_ = dataHandler->LookupForm<RE::TESGlobal>(GuardianForms::kBirdLimit, GuardianForms::kPlugin);
      guardianBindings_ = {};
      for (std::size_t i = 0; i < GuardianForms::kSpells.size(); ++i) {
        guardianBindings_[i].projectile = dataHandler->LookupForm<RE::BGSProjectile>(
          GuardianForms::kSpells[i].projectile, GuardianForms::kPlugin);
      }
      const auto dir = ProfilesDir();
      std::error_code ec;
      if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        logger::info("Firebird: profile directory '{}' not present", dir.string());
        std::scoped_lock lock{ mutex_ };
        profiles_.clear();
        profileOrder_.clear();
        spells_.clear();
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

          if (projForm->IsDeleted() || !projForm->IsMissile()) {
            ++unresolvedCount;
            logger::warn("Firebird: skipping inactive or non-missile PROJ '{}' from '{}'",
              Config::FormatFormSpec(profile.projectile), file.filename().string());
            continue;
          }

          ResolvedProfile resolved(std::move(profile));
          resolved.projectileFormId = projForm->GetFormID();
          resolved.sourceFile = file;
          const std::string specStr = Config::FormatFormSpec(resolved.config.projectile);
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
        }
      }

      std::vector<SpellMenu::Entry> spells;
      if (!loadedProfiles.empty()) {
        for (const auto* spell : dataHandler->GetFormArray<RE::SpellItem>()) {
          if (!spell || spell->IsDeleted()) {
            continue;
          }
          for (const auto* effect : spell->effects) {
            const auto* projectile = effect && effect->baseEffect ? effect->baseEffect->data.projectileBase : nullptr;
            if (projectile && loadedProfiles.contains(projectile->GetFormID())) {
              const char* name = spell->GetFullName();
              spells.push_back({ spell->GetFormID(), projectile->GetFormID(), name ? name : "" });
            }
          }
        }
        for (std::size_t i = 0; i < GuardianForms::kSpells.size(); ++i) {
          const auto& binding = GuardianForms::kSpells[i];
          auto& guardian = guardianBindings_[i];
          auto* enhancement = dataHandler->LookupForm<RE::SpellItem>(binding.enhancement, GuardianForms::kPlugin);
          auto* effect = dataHandler->LookupForm<RE::EffectSetting>(binding.effect, GuardianForms::kPlugin);
          auto* attack = dataHandler->LookupForm<RE::SpellItem>(binding.attack, GuardianForms::kPlugin);
          const auto* attackEffect = attack ? attack->GetAVEffect() : nullptr;
          const auto* projectile = attackEffect ? attackEffect->data.projectileBase : nullptr;
          if (!enhancement || enhancement->IsDeleted() || !effect || effect->IsDeleted() ||
              !attack || attack->IsDeleted() || !guardian.projectile || guardian.projectile->IsDeleted() ||
              !projectile || !loadedProfiles.contains(projectile->GetFormID())) {
            continue;
          }
          guardian.effect = effect;
          guardian.attack = attack;
          const char* name = enhancement->GetFullName();
          spells.push_back({ enhancement->GetFormID(), projectile->GetFormID(), name ? name : "" });
        }
      }
      SpellMenu::Finalize(spells);
      logger::info(
        "Firebird: scanned {} JSON file(s), activated {} projectile profile(s), indexed {} spell entries, skipped {} unresolved",
        files.size(), loadedProfiles.size(), spells.size(), unresolvedCount);

      {
        std::scoped_lock lock{ mutex_ };
        profiles_ = std::move(loadedProfiles);
        profileOrder_ = std::move(loadedOrder);
        spells_ = std::move(spells);
        ++revision_;
      }
    }

    void ReloadAll()
    {
      LoadIni();
      LoadJsonProfiles();
    }

    // Called on the main thread. Publish edits only after the selected profile has been saved.
    bool SaveProfileConfig(RE::FormID projectileFormId, Config::ProjectileProfile updated)
    {
      const auto it = profiles_.find(projectileFormId);
      if (it == profiles_.end()) {
        return false;
      }

      auto& resolved = it->second;
      updated.projectile = resolved.config.projectile;
      updated.fireTrail.spell = resolved.config.fireTrail.spell;
      updated.fireTrail.enabled = updated.fireTrail.enabled && resolved.fireTrailSpellFormId != 0;
      updated.ghostTrail.poolSlots = std::min(updated.ghostTrail.poolSlots, limits_.slotsPerProjectile);

      const auto& file = resolved.sourceFile;
      std::ifstream input(file, std::ios::binary);
      if (!input) {
        logger::error("Firebird: cannot open profile '{}' for editing", file.string());
        return false;
      }
      const std::string text{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
      input.close();
      const auto serialized = Config::UpdateProfileJson(text, updated);
      if (!serialized) {
        logger::error("Firebird: cannot save '{}': {}", file.string(), serialized.error().message);
        return false;
      }
      if (!ReplaceProfileFile(file, *serialized)) {
        return false;
      }

      {
        std::scoped_lock lock{ mutex_ };
        resolved.SetConfig(std::move(updated));
        ++revision_;
      }
      logger::info("Firebird: saved PROJ {:08X} to '{}'", projectileFormId, file.filename().string());
      return true;
    }

    // Thread-safe copy for ImGui / SKSE Menu Framework UI rendering.
    [[nodiscard]] SettingsSnapshot Snapshot() const
    {
      std::scoped_lock lock{ mutex_ };
      SettingsSnapshot snap{};
      snap.limits = limits_;
      snap.revision = revision_;
      snap.spells = spells_;
      snap.profiles.reserve(profileOrder_.size());
      for (const auto id : profileOrder_) {
        if (const auto it = profiles_.find(id); it != profiles_.end()) {
          snap.profiles.push_back(ProfileSnapshotEntry{
            .projectileFormId = it->second.projectileFormId,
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

    [[nodiscard]] std::uint32_t BirdLimit() const noexcept
    {
      const auto global = birdLimit_ ? std::optional{ birdLimit_->value } : std::nullopt;
      return Guardian::EffectiveBirdLimit(global, limits_.maxPlayerPatrols, limits_.maxActiveBirds);
    }

    [[nodiscard]] const GuardianBindings& Guardians() const noexcept
    {
      return guardianBindings_;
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
    static bool ReplaceProfileFile(const std::filesystem::path& file, std::string_view text)
    {
      auto temp = file;
      temp += ".firebird.tmp";
      std::ofstream out(temp, std::ios::binary | std::ios::trunc);
      out.write(text.data(), static_cast<std::streamsize>(text.size()));
      out.close();

      std::error_code ec;
      if (out) {
        std::filesystem::rename(temp, file, ec);
        if (!ec) {
          return true;
        }
      }
      logger::error("Firebird: cannot replace '{}' with saved profile: {}", file.string(),
        ec ? ec.message() : "temporary write failed");
      std::filesystem::remove(temp, ec);
      return false;
    }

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
    RE::TESGlobal*                                  birdLimit_{};
    GuardianBindings                                guardianBindings_{};
    std::unordered_map<RE::FormID, ResolvedProfile> profiles_;
    std::vector<RE::FormID>                         profileOrder_;
    std::vector<SpellMenu::Entry>                   spells_;
    std::uint64_t                                   revision_{ 0 };
  };
}
