module;

#include "PCH.h"
#include "GuardianForms.h"
#include "ProfileFile.h"
#include <atomic>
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
    RE::FormID                perchDetonateSpellFormId{};
    RE::FormID                perchDetonateExplosionFormId{};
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
    std::vector<SpellMenu::Entry>     spells{};
    std::uint64_t                     revision{ 0 };
  };

  struct GuardianBinding
  {
    RE::EffectSetting*   effect{};
    RE::SpellItem*       attack{};
    RE::SpellItem*       enhancement{};
    RE::BGSProjectile*   projectile{};
    RE::TESGlobal*       quotaGlobal{};
    float                spawnInterval{ Guardian::kSpawnInterval };
    float                enemyRadius{ Guardian::kEnemyRadius };
    std::optional<float> orbitRadius{};
    std::optional<float> waitingSpeed{};
    std::optional<float> outdoorHeight{};
    std::optional<float> indoorHeight{};
    bool                 fromRuntimeApi{ false };
  };

  using GuardianBindings = std::vector<GuardianBinding>;

  struct RuntimeMutationResult
  {
    bool        ok{ false };
    bool        formNotFound{ false };
    std::string error{};
  };

  enum class SaveProfileStatus : std::uint8_t
  {
    Saved = 0,
    Failed,
    Conflict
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

    void SetSessionScope(bool inPlayableSession) noexcept
    {
      sessionScoped_ = inPlayableSession;
    }

    [[nodiscard]] bool IsSessionScoped() const noexcept
    {
      return sessionScoped_;
    }

    void ResetSessionRegistrations()
    {
      if (sessionProfileBackups_.empty() && sessionGuardianBackups_.empty()) {
        return;
      }

      auto* dataHandler = RE::TESDataHandler::GetSingleton();
      {
        std::scoped_lock lock{ mutex_ };
        for (auto& [projId, backup] : sessionProfileBackups_) {
          if (backup) {
            if (!profiles_.contains(projId)) {
              profileOrder_.push_back(projId);
            }
            profiles_.insert_or_assign(projId, std::move(*backup));
          } else {
            profiles_.erase(projId);
            std::erase(profileOrder_, projId);
          }
        }
        sessionProfileBackups_.clear();

        for (const auto& [effectId, backup] : sessionGuardianBackups_) {
          if (backup) {
            UpsertGuardian(guardianBindings_, *backup);
          } else {
            std::erase_if(guardianBindings_, [effectId](const GuardianBinding& b) {
              return b.effect && b.effect->GetFormID() == effectId;
            });
          }
        }
        sessionGuardianBackups_.clear();

        spells_ = BuildSpellCatalog(dataHandler, profiles_, guardianBindings_);
        ++revision_;
      }
      RefreshBirdLimitCache();
      logger::info("Firebird: reverted session-scoped runtime profile/guardian registrations");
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
      RefreshBirdLimitCache();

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

      GuardianBindings loadedGuardians;
      loadedGuardians.reserve(GuardianForms::kSpells.size());
      for (const auto& builtin : GuardianForms::kSpells) {
        GuardianBinding entry{};
        entry.projectile = dataHandler->LookupForm<RE::BGSProjectile>(builtin.projectile, GuardianForms::kPlugin);
        loadedGuardians.push_back(entry);
      }

      const auto dir = ProfilesDir();
      std::error_code ec;
      if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        logger::info("Firebird: profile directory '{}' not present", dir.string());
        {
          std::scoped_lock lock{ mutex_ };
          sessionProfileBackups_.clear();
          sessionGuardianBackups_.clear();
          guardianBindings_ = std::move(loadedGuardians);
          profiles_.clear();
          profileOrder_.clear();
          spells_.clear();
          ++revision_;
        }
        RefreshBirdLimitCache();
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
      std::vector<std::pair<std::filesystem::path, Config::GuardianProfile>> jsonGuardians;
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

        auto parsed = Config::ParseProfileBundleJson(text);
        if (!parsed) {
          logger::error(
            "Firebird: failed to parse '{}' ({}:{}): {}",
            file.filename().string(),
            parsed.error().line,
            parsed.error().column,
            parsed.error().message);
          continue;
        }

        for (auto& profile : parsed->projectiles) {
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
          if (resolved.config.perch.detonateSpell) {
            resolved.perchDetonateSpellFormId = ResolvePerchDetonateSpell(
              dataHandler,
              *resolved.config.perch.detonateSpell,
              resolved.projectileFormId,
              resolved.config.perch.params.enabled);
          }
          if (resolved.config.perch.detonateExplosion) {
            resolved.perchDetonateExplosionFormId = ResolvePerchDetonateExplosion(
              dataHandler,
              *resolved.config.perch.detonateExplosion,
              resolved.projectileFormId,
              resolved.config.perch.params.enabled);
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

        for (auto& g : parsed->guardians) {
          jsonGuardians.emplace_back(file, std::move(g));
        }
      }

      if (!loadedProfiles.empty()) {
        for (std::size_t i = 0; i < GuardianForms::kSpells.size(); ++i) {
          const auto& binding = GuardianForms::kSpells[i];
          auto& guardian = loadedGuardians[i];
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
          guardian.enhancement = enhancement;
        }

        for (const auto& [file, gCfg] : jsonGuardians) {
          auto* effect = dataHandler->LookupForm<RE::EffectSetting>(
            gCfg.enhancementEffect.localFormId, gCfg.enhancementEffect.plugin);
          auto* attack = dataHandler->LookupForm<RE::SpellItem>(
            gCfg.attackSpell.localFormId, gCfg.attackSpell.plugin);
          if (!effect || effect->IsDeleted() || !attack || attack->IsDeleted()) {
            ++unresolvedCount;
            logger::info("Firebird: skipping unresolved guardian from '{}'", file.filename().string());
            continue;
          }
          RE::SpellItem* enhancement = nullptr;
          if (gCfg.enhancementSpell) {
            enhancement = dataHandler->LookupForm<RE::SpellItem>(
              gCfg.enhancementSpell->localFormId, gCfg.enhancementSpell->plugin);
            if (!enhancement || enhancement->IsDeleted()) {
              enhancement = nullptr;
            }
          }
          RE::BGSProjectile* dedicatedProj = nullptr;
          if (gCfg.guardianProjectile) {
            dedicatedProj = dataHandler->LookupForm<RE::BGSProjectile>(
              gCfg.guardianProjectile->localFormId, gCfg.guardianProjectile->plugin);
            if (!dedicatedProj || dedicatedProj->IsDeleted() || !dedicatedProj->IsMissile()) {
              logger::warn("Firebird: skipping guardian with invalid guardianProjectile in '{}'",
                file.filename().string());
              continue;
            }
          }
          RE::TESGlobal* quotaGlobal = nullptr;
          if (gCfg.quotaGlobal) {
            quotaGlobal = dataHandler->LookupForm<RE::TESGlobal>(
              gCfg.quotaGlobal->localFormId, gCfg.quotaGlobal->plugin);
          }
          const auto* attackEffect = attack->GetAVEffect();
          const auto* attackProj = attackEffect ? attackEffect->data.projectileBase : nullptr;
          if (!attackProj || !loadedProfiles.contains(attackProj->GetFormID())) {
            ++unresolvedCount;
            logger::info("Firebird: skipping guardian in '{}' because attack projectile has no active profile",
              file.filename().string());
            continue;
          }

          GuardianBinding resolved{};
          resolved.effect = effect;
          resolved.attack = attack;
          resolved.enhancement = enhancement;
          resolved.projectile = dedicatedProj;
          resolved.quotaGlobal = quotaGlobal;
          resolved.spawnInterval = gCfg.spawnInterval;
          resolved.enemyRadius = gCfg.enemyRadius;
          resolved.orbitRadius = gCfg.orbitRadius;
          resolved.waitingSpeed = gCfg.waitingSpeed;
          resolved.outdoorHeight = gCfg.outdoorHeight;
          resolved.indoorHeight = gCfg.indoorHeight;
          UpsertGuardian(loadedGuardians, resolved);
        }
      }

      auto spells = BuildSpellCatalog(dataHandler, loadedProfiles, loadedGuardians);
      logger::info(
        "Firebird: scanned {} JSON file(s), activated {} projectile profile(s), {} guardian binding(s), indexed {} spell entries, skipped {} unresolved",
        files.size(),
        loadedProfiles.size(),
        CountActiveGuardians(loadedGuardians),
        spells.size(),
        unresolvedCount);

      {
        std::scoped_lock lock{ mutex_ };
        sessionProfileBackups_.clear();
        sessionGuardianBackups_.clear();
        guardianBindings_ = std::move(loadedGuardians);
        profiles_ = std::move(loadedProfiles);
        profileOrder_ = std::move(loadedOrder);
        spells_ = std::move(spells);
        ++revision_;
      }
      RefreshBirdLimitCache();
    }

    void ReloadAll()
    {
      LoadIni();
      LoadJsonProfiles();
    }

    // Main-thread runtime API: register or replace a projectile profile directly from JSON.
    RuntimeMutationResult RegisterRuntimeProfileJson(RE::FormID projectileFormId, std::string_view jsonText)
    {
      auto* projForm = RE::TESForm::LookupByID<RE::BGSProjectile>(projectileFormId);
      if (!projForm || projForm->IsDeleted() || !projForm->IsMissile()) {
        return { false, true, "projectile FormID not found or is not an active missile" };
      }

      Config::FormSpec fallbackSpec = MakeFormSpecFromForm(projForm);
      auto parsed = Config::ParseSingleProfileJson(jsonText, fallbackSpec);
      if (!parsed) {
        return { false, false, parsed.error().message };
      }
      if (parsed->projectile.plugin.empty() || parsed->projectile.localFormId == 0) {
        parsed->projectile = fallbackSpec;
      }

      ResolvedProfile resolved(std::move(*parsed));
      resolved.projectileFormId = projectileFormId;
      resolved.sourceFile = "<runtime API>";

      auto* dataHandler = RE::TESDataHandler::GetSingleton();
      if (resolved.config.fireTrail.spell && dataHandler) {
        resolved.fireTrailSpellFormId = ResolveFireTrailSpell(
          dataHandler,
          *resolved.config.fireTrail.spell,
          projectileFormId,
          resolved.config.fireTrail.enabled);
        if (resolved.config.fireTrail.enabled && resolved.fireTrailSpellFormId == 0) {
          resolved.config.fireTrail.enabled = false;
        }
      }
      if (resolved.config.perch.detonateSpell && dataHandler) {
        resolved.perchDetonateSpellFormId = ResolvePerchDetonateSpell(
          dataHandler,
          *resolved.config.perch.detonateSpell,
          projectileFormId,
          resolved.config.perch.params.enabled);
      }
      if (resolved.config.perch.detonateExplosion && dataHandler) {
        resolved.perchDetonateExplosionFormId = ResolvePerchDetonateExplosion(
          dataHandler,
          *resolved.config.perch.detonateExplosion,
          projectileFormId,
          resolved.config.perch.params.enabled);
      }

      {
        std::scoped_lock lock{ mutex_ };
        RecordSessionProfileBackupLocked(projectileFormId);
        if (resolved.config.ghostTrail.poolSlots > limits_.slotsPerProjectile) {
          resolved.config.ghostTrail.poolSlots = limits_.slotsPerProjectile;
        }
        if (!profiles_.contains(projectileFormId)) {
          profileOrder_.push_back(projectileFormId);
        }
        profiles_.insert_or_assign(projectileFormId, std::move(resolved));
        spells_ = BuildSpellCatalog(dataHandler, profiles_, guardianBindings_);
        ++revision_;
      }
      logger::info("Firebird: registered runtime profile for PROJ {:08X}", projectileFormId);
      return { true, false, {} };
    }

    // Main-thread runtime API: merge a partial JSON patch onto an already registered profile.
    RuntimeMutationResult PatchRuntimeProfileJson(RE::FormID projectileFormId, std::string_view patchJson)
    {
      auto* dataHandler = RE::TESDataHandler::GetSingleton();
      const auto it = profiles_.find(projectileFormId);
      if (it == profiles_.end()) {
        return { false, true, "projectile profile is not registered" };
      }

      auto patched = Config::PatchSingleProfileJson(it->second.config, patchJson);
      if (!patched) {
        return { false, false, patched.error().message };
      }
      patched->projectile = it->second.config.projectile;

      RE::FormID fireTrailId = it->second.fireTrailSpellFormId;
      if (patched->fireTrail.spell && dataHandler) {
        fireTrailId = ResolveFireTrailSpell(
          dataHandler,
          *patched->fireTrail.spell,
          projectileFormId,
          patched->fireTrail.enabled);
        if (patched->fireTrail.enabled && fireTrailId == 0) {
          patched->fireTrail.enabled = false;
        }
      } else if (!patched->fireTrail.spell) {
        fireTrailId = 0;
        patched->fireTrail.enabled = false;
      }

      RE::FormID perchSpellId = it->second.perchDetonateSpellFormId;
      if (patched->perch.detonateSpell && dataHandler) {
        perchSpellId = ResolvePerchDetonateSpell(
          dataHandler,
          *patched->perch.detonateSpell,
          projectileFormId,
          patched->perch.params.enabled);
      } else if (!patched->perch.detonateSpell) {
        perchSpellId = 0;
      }

      RE::FormID perchExplId = it->second.perchDetonateExplosionFormId;
      if (patched->perch.detonateExplosion && dataHandler) {
        perchExplId = ResolvePerchDetonateExplosion(
          dataHandler,
          *patched->perch.detonateExplosion,
          projectileFormId,
          patched->perch.params.enabled);
      } else if (!patched->perch.detonateExplosion) {
        perchExplId = 0;
      }

      {
        std::scoped_lock lock{ mutex_ };
        RecordSessionProfileBackupLocked(projectileFormId);
        if (patched->ghostTrail.poolSlots > limits_.slotsPerProjectile) {
          patched->ghostTrail.poolSlots = limits_.slotsPerProjectile;
        }
        it->second.fireTrailSpellFormId = fireTrailId;
        it->second.perchDetonateSpellFormId = perchSpellId;
        it->second.perchDetonateExplosionFormId = perchExplId;
        it->second.SetConfig(std::move(*patched));
        ++revision_;
      }
      return { true, false, {} };
    }

    // Main-thread runtime API: remove a registered projectile profile.
    bool UnregisterRuntimeProfile(RE::FormID projectileFormId)
    {
      auto* dataHandler = RE::TESDataHandler::GetSingleton();
      std::scoped_lock lock{ mutex_ };
      if (!profiles_.contains(projectileFormId)) {
        return false;
      }
      RecordSessionProfileBackupLocked(projectileFormId);
      profiles_.erase(projectileFormId);
      std::erase(profileOrder_, projectileFormId);
      spells_ = BuildSpellCatalog(dataHandler, profiles_, guardianBindings_);
      ++revision_;
      logger::info("Firebird: unregistered profile for PROJ {:08X}", projectileFormId);
      return true;
    }

    [[nodiscard]] bool HasProfile(RE::FormID projectileFormId) const noexcept
    {
      std::scoped_lock lock{ mutex_ };
      return profiles_.contains(projectileFormId);
    }

    [[nodiscard]] std::optional<std::string> ExportProfileJson(RE::FormID projectileFormId) const
    {
      std::scoped_lock lock{ mutex_ };
      const auto it = profiles_.find(projectileFormId);
      if (it == profiles_.end()) {
        return std::nullopt;
      }
      return Config::SerializeSingleProfileJson(it->second.config);
    }

    // Main-thread runtime API: register or replace a dynamic guardian binding.
    RuntimeMutationResult RegisterRuntimeGuardian(
      RE::FormID enhancementEffectId,
      RE::FormID attackSpellId,
      RE::FormID enhancementSpellId,
      RE::FormID guardianProjectileId,
      RE::FormID quotaGlobalId,
      float      spawnIntervalSec,
      float      enemyRadius)
    {
      const float interval = spawnIntervalSec <= 0.0f ? Guardian::kSpawnInterval : spawnIntervalSec;
      const float radius = enemyRadius < 0.0f ? Guardian::kEnemyRadius : enemyRadius;
      if (!std::isfinite(interval) || interval < Guardian::kMinSpawnInterval || interval > Guardian::kMaxSpawnInterval) {
        return { false, false, "spawnIntervalSec out of range [0.1, 300.0]" };
      }
      if (!std::isfinite(radius) || radius < 0.0f || radius > Guardian::kMaxEnemyRadius) {
        return { false, false, "enemyRadius out of range [0.0, 30000.0]" };
      }

      auto* effect = RE::TESForm::LookupByID<RE::EffectSetting>(enhancementEffectId);
      auto* attack = RE::TESForm::LookupByID<RE::SpellItem>(attackSpellId);
      if (!effect || effect->IsDeleted() || !attack || attack->IsDeleted()) {
        return { false, true, "enhancementEffectId or attackSpellId not found" };
      }

      RE::SpellItem* enhancement = nullptr;
      if (enhancementSpellId != 0) {
        enhancement = RE::TESForm::LookupByID<RE::SpellItem>(enhancementSpellId);
        if (!enhancement || enhancement->IsDeleted()) {
          return { false, true, "enhancementSpellId not found" };
        }
      }

      RE::BGSProjectile* dedicatedProj = nullptr;
      if (guardianProjectileId != 0) {
        dedicatedProj = RE::TESForm::LookupByID<RE::BGSProjectile>(guardianProjectileId);
        if (!dedicatedProj || dedicatedProj->IsDeleted() || !dedicatedProj->IsMissile()) {
          return { false, true, "guardianProjectileId not found or not a missile" };
        }
      }

      RE::TESGlobal* quotaGlobal = nullptr;
      if (quotaGlobalId != 0) {
        quotaGlobal = RE::TESForm::LookupByID<RE::TESGlobal>(quotaGlobalId);
        if (!quotaGlobal || quotaGlobal->IsDeleted()) {
          return { false, true, "quotaGlobalId not found" };
        }
      }

      const auto* attackEffect = attack->GetAVEffect();
      if (!attackEffect || !attackEffect->data.projectileBase) {
        return { false, false, "attackSpell lacks a projectile base" };
      }

      GuardianBinding binding{};
      binding.effect = effect;
      binding.attack = attack;
      binding.enhancement = enhancement;
      binding.projectile = dedicatedProj;
      binding.quotaGlobal = quotaGlobal;
      binding.spawnInterval = interval;
      binding.enemyRadius = radius;
      binding.fromRuntimeApi = true;

      auto* dataHandler = RE::TESDataHandler::GetSingleton();
      {
        std::scoped_lock lock{ mutex_ };
        RecordSessionGuardianBackupLocked(enhancementEffectId);
        UpsertGuardian(guardianBindings_, binding);
        spells_ = BuildSpellCatalog(dataHandler, profiles_, guardianBindings_);
        ++revision_;
      }
      logger::info("Firebird: registered runtime guardian for MGEF {:08X} -> SPEL {:08X}",
        enhancementEffectId, attackSpellId);
      return { true, false, {} };
    }

    // Main-thread runtime API: remove a guardian binding by its enhancement MGEF FormID.
    bool UnregisterRuntimeGuardian(RE::FormID enhancementEffectId)
    {
      auto* dataHandler = RE::TESDataHandler::GetSingleton();
      std::scoped_lock lock{ mutex_ };
      const bool exists = std::ranges::any_of(guardianBindings_, [enhancementEffectId](const GuardianBinding& b) {
        return b.effect && b.effect->GetFormID() == enhancementEffectId;
      });
      if (!exists) {
        return false;
      }
      RecordSessionGuardianBackupLocked(enhancementEffectId);
      std::erase_if(guardianBindings_, [&](const GuardianBinding& b) {
        return b.effect && b.effect->GetFormID() == enhancementEffectId;
      });
      spells_ = BuildSpellCatalog(dataHandler, profiles_, guardianBindings_);
      ++revision_;
      logger::info("Firebird: unregistered guardian for MGEF {:08X}", enhancementEffectId);
      return true;
    }

    // Called on the main thread. Publish edits only after the selected profile has been saved.
    // Checks expectedRevision when provided so a stale UI draft never silently overwrites newer runtime edits.
    SaveProfileStatus SaveProfileConfig(
      RE::FormID                   projectileFormId,
      Config::ProjectileProfile    updated,
      std::optional<std::uint64_t> expectedRevision = std::nullopt)
    {
      if (expectedRevision && *expectedRevision != revision_) {
        logger::warn(
          "Firebird: rejected stale profile save for PROJ {:08X} (draft rev={}, current rev={})",
          projectileFormId,
          *expectedRevision,
          revision_);
        return SaveProfileStatus::Conflict;
      }

      const auto it = profiles_.find(projectileFormId);
      if (it == profiles_.end()) {
        return SaveProfileStatus::Failed;
      }

      auto& resolved = it->second;
      updated.projectile = resolved.config.projectile;
      updated.fireTrail.spell = resolved.config.fireTrail.spell;
      updated.fireTrail.enabled = updated.fireTrail.enabled && resolved.fireTrailSpellFormId != 0;
      updated.perch.detonateSpell = resolved.config.perch.detonateSpell;
      updated.perch.detonateExplosion = resolved.config.perch.detonateExplosion;
      updated.ghostTrail.poolSlots = std::min(updated.ghostTrail.poolSlots, limits_.slotsPerProjectile);

      const auto& file = resolved.sourceFile;
      if (file.empty() || file == "<runtime API>") {
        std::scoped_lock lock{ mutex_ };
        resolved.SetConfig(std::move(updated));
        ++revision_;
        logger::info("Firebird: applied in-memory edit to runtime PROJ {:08X}", projectileFormId);
        return SaveProfileStatus::Saved;
      }

      std::ifstream input(file, std::ios::binary);
      if (!input) {
        logger::error("Firebird: cannot open profile '{}' for editing", file.string());
        return SaveProfileStatus::Failed;
      }
      const std::string text{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
      input.close();
      const auto serialized = Config::UpdateProfileJson(text, updated);
      if (!serialized) {
        logger::error("Firebird: cannot save '{}': {}", file.string(), serialized.error().message);
        return SaveProfileStatus::Failed;
      }
      if (const auto error = ProfileFile::Replace(file, *serialized)) {
        logger::error("Firebird: cannot replace '{}' with saved profile: {}", file.string(), error.message());
        return SaveProfileStatus::Failed;
      }

      {
        std::scoped_lock lock{ mutex_ };
        resolved.SetConfig(std::move(updated));
        ++revision_;
      }
      logger::info("Firebird: saved PROJ {:08X} to '{}'", projectileFormId, file.filename().string());
      return SaveProfileStatus::Saved;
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

    // Thread-safe atomic snapshot for cross-thread API queries (e.g. Papyrus VM / worker threads).
    [[nodiscard]] std::uint32_t CachedBirdLimit() const noexcept
    {
      return cachedBirdLimit_.load(std::memory_order_acquire);
    }

    // Main-thread refresher for CachedBirdLimit().
    void RefreshBirdLimitCache() noexcept
    {
      cachedBirdLimit_.store(BirdLimit(), std::memory_order_release);
    }

    // Main-thread accessors (never race with main-thread AddTask mutators).
    [[nodiscard]] const Config::GlobalLimits& Limits() const noexcept
    {
      return limits_;
    }

    [[nodiscard]] std::uint32_t BirdLimitFor(const RE::TESGlobal* customGlobal) const noexcept
    {
      const auto* glob = customGlobal ? customGlobal : birdLimit_;
      const auto global = glob ? std::optional{ glob->value } : std::nullopt;
      return Guardian::EffectiveBirdLimit(global, limits_.maxPlayerPatrols, limits_.maxActiveBirds);
    }

    [[nodiscard]] std::uint32_t BirdLimitForId(RE::FormID quotaGlobalId) const noexcept
    {
      if (quotaGlobalId == 0) {
        return BirdLimit();
      }
      auto* glob = RE::TESForm::LookupByID<RE::TESGlobal>(quotaGlobalId);
      if (glob && !glob->IsDeleted()) {
        return BirdLimitFor(glob);
      }
      return BirdLimit();
    }

    [[nodiscard]] std::uint32_t BirdLimit() const noexcept
    {
      return BirdLimitFor(nullptr);
    }

    [[nodiscard]] const GuardianBindings& Guardians() const noexcept
    {
      return guardianBindings_;
    }

    [[nodiscard]] const std::unordered_map<RE::FormID, ResolvedProfile>& Profiles() const noexcept
    {
      return profiles_;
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

    void RefreshSpellCatalog()
    {
      auto* dataHandler = RE::TESDataHandler::GetSingleton();
      std::scoped_lock lock{ mutex_ };
      spells_ = BuildSpellCatalog(dataHandler, profiles_, guardianBindings_);
      ++revision_;
    }

  private:
    void RecordSessionProfileBackupLocked(RE::FormID projectileFormId)
    {
      if (!sessionScoped_ || sessionProfileBackups_.contains(projectileFormId)) {
        return;
      }
      if (const auto it = profiles_.find(projectileFormId); it != profiles_.end()) {
        sessionProfileBackups_.emplace(projectileFormId, it->second);
      } else {
        sessionProfileBackups_.emplace(projectileFormId, std::nullopt);
      }
    }

    void RecordSessionGuardianBackupLocked(RE::FormID enhancementEffectId)
    {
      if (!sessionScoped_ || sessionGuardianBackups_.contains(enhancementEffectId)) {
        return;
      }
      for (const auto& existing : guardianBindings_) {
        if (existing.effect && existing.effect->GetFormID() == enhancementEffectId) {
          sessionGuardianBackups_.emplace(enhancementEffectId, existing);
          return;
        }
      }
      sessionGuardianBackups_.emplace(enhancementEffectId, std::nullopt);
    }

    static Config::FormSpec MakeFormSpecFromForm(const RE::TESForm* form)
    {
      if (!form) {
        return { "Runtime.esp", 1u };
      }
      if (const auto* file = form->GetFile(0); file && file->fileName[0] != '\0') {
        const RE::FormID raw = form->GetFormID();
        const std::uint32_t local = file->IsLight() ? (raw & 0x00000FFFu) : (raw & 0x00FFFFFFu);
        return { std::string(file->fileName), local != 0 ? local : 1u };
      }
      const std::uint32_t fallbackId = form->GetFormID() & 0x00FFFFFFu;
      return { "Runtime.esp", fallbackId != 0 ? fallbackId : 1u };
    }

    static void UpsertGuardian(GuardianBindings& list, const GuardianBinding& binding)
    {
      if (!binding.effect) {
        return;
      }
      const RE::FormID key = binding.effect->GetFormID();
      for (auto& existing : list) {
        if (existing.effect && existing.effect->GetFormID() == key) {
          existing = binding;
          return;
        }
      }
      list.push_back(binding);
    }

    static std::size_t CountActiveGuardians(const GuardianBindings& list) noexcept
    {
      std::size_t count = 0;
      for (const auto& b : list) {
        if (b.effect && b.attack) {
          ++count;
        }
      }
      return count;
    }

    static std::vector<SpellMenu::Entry> BuildSpellCatalog(
      RE::TESDataHandler*                                    dataHandler,
      const std::unordered_map<RE::FormID, ResolvedProfile>& profiles,
      const GuardianBindings&                                guardians)
    {
      std::vector<SpellMenu::Entry> spells;
      if (!dataHandler || profiles.empty()) {
        return spells;
      }
      for (const auto* spell : dataHandler->GetFormArray<RE::SpellItem>()) {
        if (!spell || spell->IsDeleted()) {
          continue;
        }
        for (const auto* effect : spell->effects) {
          const auto* projectile = effect && effect->baseEffect ? effect->baseEffect->data.projectileBase : nullptr;
          if (projectile && profiles.contains(projectile->GetFormID())) {
            const char* name = spell->GetFullName();
            spells.push_back({ spell->GetFormID(), projectile->GetFormID(), name ? name : "" });
          }
        }
      }
      for (const auto& guardian : guardians) {
        if (!guardian.enhancement || guardian.enhancement->IsDeleted() || !guardian.attack || guardian.attack->IsDeleted()) {
          continue;
        }
        const auto* attackEffect = guardian.attack->GetAVEffect();
        const auto* projectile = attackEffect ? attackEffect->data.projectileBase : nullptr;
        if (projectile && profiles.contains(projectile->GetFormID())) {
          const char* name = guardian.enhancement->GetFullName();
          spells.push_back({ guardian.enhancement->GetFormID(), projectile->GetFormID(), name ? name : "" });
        }
      }
      SpellMenu::Finalize(spells);
      return spells;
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

    static RE::FormID ResolvePerchDetonateSpell(
      RE::TESDataHandler*     dataHandler,
      const Config::FormSpec& spellSpec,
      RE::FormID              projectileFormId,
      bool                    warnIfMissing)
    {
      auto* spellForm = dataHandler->LookupForm<RE::SpellItem>(spellSpec.localFormId, spellSpec.plugin);
      if (!spellForm || spellForm->IsDeleted()) {
        if (warnIfMissing) {
          logger::warn(
            "Firebird: perch detonateSpell '{}|0x{:06X}' not found for projectile {:08X}",
            spellSpec.plugin,
            spellSpec.localFormId,
            projectileFormId);
        }
        return 0;
      }
      return spellForm->GetFormID();
    }

    static RE::FormID ResolvePerchDetonateExplosion(
      RE::TESDataHandler*     dataHandler,
      const Config::FormSpec& explSpec,
      RE::FormID              projectileFormId,
      bool                    warnIfMissing)
    {
      auto* explForm = dataHandler->LookupForm<RE::BGSExplosion>(explSpec.localFormId, explSpec.plugin);
      if (!explForm || explForm->IsDeleted()) {
        if (warnIfMissing) {
          logger::warn(
            "Firebird: perch detonateExplosion '{}|0x{:06X}' not found for projectile {:08X}",
            explSpec.plugin,
            explSpec.localFormId,
            projectileFormId);
        }
        return 0;
      }
      return explForm->GetFormID();
    }

    mutable std::mutex                                                  mutex_;
    Config::GlobalLimits                                                limits_{};
    RE::TESGlobal*                                                      birdLimit_{};
    std::atomic<std::uint32_t>                                          cachedBirdLimit_{ 6u };
    bool                                                                sessionScoped_{ false };
    GuardianBindings                                                    guardianBindings_{};
    std::unordered_map<RE::FormID, ResolvedProfile>                     profiles_;
    std::vector<RE::FormID>                                             profileOrder_;
    std::unordered_map<RE::FormID, std::optional<ResolvedProfile>>      sessionProfileBackups_;
    std::unordered_map<RE::FormID, std::optional<GuardianBinding>>      sessionGuardianBackups_;
    std::vector<SpellMenu::Entry>                                       spells_;
    std::uint64_t                                                       revision_{ 0 };
  };
}
