module;

#include "PCH.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

export module Firebird.SpellEditor;
import Firebird.SpellPatch;

export namespace Firebird
{
  // Main-thread-only reversible live editor for loaded Skyrim SPEL / MGEF / PROJ / EXPL forms.
  // Snapshots untouched form data before first mutation so ResetSpell() / ResetAll() / ReloadAll()
  // cleanly restore original state without dangling RE::Effect* pointers.
  // Supports atomic multi-form transactions (P1-06) and session-scoped edits reset on save switch (P1-07).
  class SpellEditor
  {
  public:
    enum class Status : std::uint8_t
    {
      Ok = 0,
      InvalidArgument,
      FormNotFound,
      ValidationFailed,
      OutOfRange
    };

    struct Result
    {
      Status      status{ Status::Ok };
      std::string error{};

      [[nodiscard]] bool Ok() const noexcept { return status == Status::Ok; }
      [[nodiscard]] explicit operator bool() const noexcept { return Ok(); }
    };

    static std::filesystem::path PatchesDir()
    {
      return std::filesystem::path{ "Data/SKSE/Plugins/Firebird/patches" };
    }

    ~SpellEditor()
    {
      Shutdown();
    }

    void SetSessionScope(bool inPlayableSession) noexcept
    {
      sessionScoped_ = inPlayableSession;
    }

    [[nodiscard]] bool IsSessionScoped() const noexcept
    {
      return sessionScoped_;
    }

    void ResetSessionEdits()
    {
      for (const auto& [id, snap] : sessionSpells_) {
        if (auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(id)) {
          RestoreSpell(*spell, snap);
        }
      }
      sessionSpells_.clear();

      for (const auto& [id, snap] : sessionMgefs_) {
        if (auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(id)) {
          RestoreMgef(*mgef, snap);
        }
      }
      sessionMgefs_.clear();

      for (const auto& [id, snap] : sessionProjs_) {
        if (auto* proj = RE::TESForm::LookupByID<RE::BGSProjectile>(id)) {
          RestoreProj(*proj, snap);
        }
      }
      sessionProjs_.clear();

      for (const auto& [id, snap] : sessionExpls_) {
        if (auto* expl = RE::TESForm::LookupByID<RE::BGSExplosion>(id)) {
          RestoreExpl(*expl, snap);
        }
      }
      sessionExpls_.clear();
    }

    void Shutdown()
    {
      ResetAll();
      for (auto* ef : ownedEffects_) {
        delete ef;
      }
      ownedEffects_.clear();
    }

    void LoadPatchDirectory()
    {
      const auto dir = PatchesDir();
      std::error_code ec;
      if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        return;
      }

      std::vector<std::filesystem::path> files;
      for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
          logger::warn("Firebird: error iterating patches dir '{}': {}", dir.string(), ec.message());
          break;
        }
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
          files.push_back(entry.path());
        }
      }
      std::sort(files.begin(), files.end());

      const bool prevSessionScope = sessionScoped_;
      sessionScoped_ = false;
      std::size_t appliedFiles = 0;
      for (const auto& file : files) {
        std::ifstream input(file, std::ios::binary);
        if (!input) {
          logger::warn("Firebird: cannot open patch file '{}'", file.string());
          continue;
        }
        const std::string text(
          (std::istreambuf_iterator<char>(input)),
          std::istreambuf_iterator<char>());
        const auto res = ApplyPatchJson(text);
        if (!res) {
          logger::error("Firebird: patch file '{}' failed: {}", file.filename().string(), res.error);
        } else {
          ++appliedFiles;
        }
      }
      sessionScoped_ = prevSessionScope;
      if (!files.empty()) {
        logger::info("Firebird: processed {} patch file(s), applied {}", files.size(), appliedFiles);
      }
    }

    Result ApplyPatchJson(std::string_view jsonText)
    {
      const auto parsed = Patch::ParsePatchDocumentJson(jsonText);
      if (!parsed) {
        return { Status::ValidationFailed, parsed.error };
      }
      return ApplyPatchDocument(*parsed.document);
    }

    Result ApplyPatchDocument(const Patch::PatchDocument& doc)
    {
      if (const auto valid = Patch::ValidatePatchDocument(doc); !valid) {
        return { Status::ValidationFailed, valid.error };
      }

      // Phase 1: Pre-resolve every referenced form and simulate effect-list mutations before touching any form.
      std::unordered_map<RE::FormID, std::vector<bool>> simSpellEffects;
      for (const auto& s : doc.spells) {
        if (const auto r = PreValidateSpellEdit(s, simSpellEffects); !r) {
          return r;
        }
      }
      for (const auto& m : doc.magicEffects) {
        if (const auto r = PreValidateMagicEffectEdit(m); !r) {
          return r;
        }
      }
      for (const auto& p : doc.projectiles) {
        if (const auto r = PreValidateProjectileDataEdit(p); !r) {
          return r;
        }
      }
      for (const auto& e : doc.explosions) {
        if (const auto r = PreValidateExplosionDataEdit(e); !r) {
          return r;
        }
      }

      // Phase 2: Apply under transaction rollback guard so any unexpected failure leaves zero partial mutations.
      TransactionGuard tx(*this);
      for (const auto& s : doc.spells) {
        if (const auto r = ApplySpellEditUnchecked(s, &tx); !r) {
          tx.Rollback();
          return r;
        }
      }
      for (const auto& m : doc.magicEffects) {
        if (const auto r = ApplyMagicEffectEditUnchecked(m, &tx); !r) {
          tx.Rollback();
          return r;
        }
      }
      for (const auto& p : doc.projectiles) {
        if (const auto r = ApplyProjectileDataEditUnchecked(p, &tx); !r) {
          tx.Rollback();
          return r;
        }
      }
      for (const auto& e : doc.explosions) {
        if (const auto r = ApplyExplosionDataEditUnchecked(e, &tx); !r) {
          tx.Rollback();
          return r;
        }
      }
      tx.Commit();
      return { Status::Ok, {} };
    }

    Result ApplySpellEdit(const Patch::SpellEdit& edit)
    {
      if (const auto valid = Patch::ValidateSpellEdit(edit); !valid) {
        return { Status::ValidationFailed, valid.error };
      }
      std::unordered_map<RE::FormID, std::vector<bool>> simSpellEffects;
      if (const auto r = PreValidateSpellEdit(edit, simSpellEffects); !r) {
        return r;
      }
      TransactionGuard tx(*this);
      const auto r = ApplySpellEditUnchecked(edit, &tx);
      if (!r) {
        tx.Rollback();
        return r;
      }
      tx.Commit();
      return { Status::Ok, {} };
    }

    Result SetSpellEffect(
      RE::FormID                   spellId,
      std::uint32_t                index,
      std::optional<float>         magnitude,
      std::optional<std::uint32_t> area,
      std::optional<std::uint32_t> duration,
      std::optional<float>         cost)
    {
      Patch::EffectPatch check{};
      check.op = Patch::EffectOp::Modify;
      check.index = index;
      check.magnitude = magnitude;
      check.area = area;
      check.duration = duration;
      check.cost = cost;
      if (const auto valid = Patch::ValidateEffectPatch(check); !valid) {
        return { Status::ValidationFailed, valid.error };
      }

      auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(spellId);
      if (!spell || spell->IsDeleted()) {
        return { Status::FormNotFound, "SpellItem not found" };
      }
      if (index >= spell->effects.size() || !spell->effects[index]) {
        return { Status::OutOfRange, "effect index out of range" };
      }
      CaptureSpellBeforeMutate(*spell, nullptr);

      auto* ef = spell->effects[index];
      if (magnitude) ef->effectItem.magnitude = *magnitude;
      if (area) ef->effectItem.area = *area;
      if (duration) ef->effectItem.duration = *duration;
      if (cost) ef->cost = *cost;
      RefreshSpellHostility(*spell);
      return { Status::Ok, {} };
    }

    Result AddSpellEffect(
      RE::FormID     spellId,
      RE::FormID     mgefId,
      float          magnitude,
      std::uint32_t  area,
      std::uint32_t  duration,
      float          cost,
      std::uint32_t* outIndex)
    {
      Patch::EffectPatch check{};
      check.op = Patch::EffectOp::Add;
      check.effectForm = Patch::FormRef{ {}, mgefId };
      check.magnitude = magnitude;
      check.area = area;
      check.duration = duration;
      check.cost = cost;
      if (const auto valid = Patch::ValidateEffectPatch(check); !valid) {
        return { Status::ValidationFailed, valid.error };
      }

      auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(spellId);
      auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(mgefId);
      if (!spell || spell->IsDeleted() || !mgef || mgef->IsDeleted()) {
        return { Status::FormNotFound, "SpellItem or EffectSetting not found" };
      }
      CaptureSpellBeforeMutate(*spell, nullptr);

      auto* added = new RE::Effect();
      added->baseEffect = mgef;
      added->effectItem.magnitude = magnitude;
      added->effectItem.area = area;
      added->effectItem.duration = duration;
      added->cost = cost;
      ownedEffects_.push_back(added);

      const auto newIndex = static_cast<std::uint32_t>(spell->effects.size());
      spell->effects.push_back(added);
      RefreshSpellHostility(*spell);
      if (outIndex) {
        *outIndex = newIndex;
      }
      return { Status::Ok, {} };
    }

    Result RemoveSpellEffect(RE::FormID spellId, std::uint32_t index)
    {
      auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(spellId);
      if (!spell || spell->IsDeleted()) {
        return { Status::FormNotFound, "SpellItem not found" };
      }
      if (index >= spell->effects.size()) {
        return { Status::OutOfRange, "effect index out of range" };
      }
      CaptureSpellBeforeMutate(*spell, nullptr);

      // Erase slot without deleting engine-owned RE::Effect* so active effects never dangle.
      for (std::uint32_t i = index; i + 1 < spell->effects.size(); ++i) {
        spell->effects[i] = spell->effects[i + 1];
      }
      spell->effects.pop_back();
      RefreshSpellHostility(*spell);
      return { Status::Ok, {} };
    }

    Result ApplyMagicEffectEdit(const Patch::MagicEffectEdit& edit)
    {
      if (const auto valid = Patch::ValidateMagicEffectEdit(edit); !valid) {
        return { Status::ValidationFailed, valid.error };
      }
      if (const auto r = PreValidateMagicEffectEdit(edit); !r) {
        return r;
      }
      TransactionGuard tx(*this);
      const auto r = ApplyMagicEffectEditUnchecked(edit, &tx);
      if (!r) {
        tx.Rollback();
        return r;
      }
      tx.Commit();
      return { Status::Ok, {} };
    }

    Result ApplyProjectileDataEdit(const Patch::ProjectileDataEdit& edit)
    {
      if (const auto valid = Patch::ValidateProjectileDataEdit(edit); !valid) {
        return { Status::ValidationFailed, valid.error };
      }
      if (const auto r = PreValidateProjectileDataEdit(edit); !r) {
        return r;
      }
      TransactionGuard tx(*this);
      const auto r = ApplyProjectileDataEditUnchecked(edit, &tx);
      if (!r) {
        tx.Rollback();
        return r;
      }
      tx.Commit();
      return { Status::Ok, {} };
    }

    Result ApplyExplosionDataEdit(const Patch::ExplosionDataEdit& edit)
    {
      if (const auto valid = Patch::ValidateExplosionDataEdit(edit); !valid) {
        return { Status::ValidationFailed, valid.error };
      }
      if (const auto r = PreValidateExplosionDataEdit(edit); !r) {
        return r;
      }
      TransactionGuard tx(*this);
      const auto r = ApplyExplosionDataEditUnchecked(edit, &tx);
      if (!r) {
        tx.Rollback();
        return r;
      }
      tx.Commit();
      return { Status::Ok, {} };
    }

    bool ResetSpell(RE::FormID spellId)
    {
      const auto it = originalSpells_.find(spellId);
      if (it == originalSpells_.end()) {
        return false;
      }
      if (auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(spellId)) {
        RestoreSpell(*spell, it->second);
      }
      sessionSpells_.erase(spellId);
      originalSpells_.erase(it);
      return true;
    }

    void ResetAll()
    {
      sessionSpells_.clear();
      sessionMgefs_.clear();
      sessionProjs_.clear();
      sessionExpls_.clear();

      for (const auto& [id, snap] : originalSpells_) {
        if (auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(id)) {
          RestoreSpell(*spell, snap);
        }
      }
      originalSpells_.clear();

      for (const auto& [id, snap] : originalMgefs_) {
        if (auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(id)) {
          RestoreMgef(*mgef, snap);
        }
      }
      originalMgefs_.clear();

      for (const auto& [id, snap] : originalProjs_) {
        if (auto* proj = RE::TESForm::LookupByID<RE::BGSProjectile>(id)) {
          RestoreProj(*proj, snap);
        }
      }
      originalProjs_.clear();

      for (const auto& [id, snap] : originalExpls_) {
        if (auto* expl = RE::TESForm::LookupByID<RE::BGSExplosion>(id)) {
          RestoreExpl(*expl, snap);
        }
      }
      originalExpls_.clear();
    }

  private:
    struct OriginalEffectEntry
    {
      RE::Effect*        ptr{};
      RE::EffectSetting* baseEffect{};
      float              magnitude{};
      std::uint32_t      area{};
      std::uint32_t      duration{};
      float              cost{};
    };

    struct OriginalSpellState
    {
      RE::SpellItem::Data              data{};
      std::int32_t                     hostileCount{};
      RE::EffectSetting*               avEffectSetting{};
      std::vector<OriginalEffectEntry> effects{};
    };

    struct OriginalMgefState
    {
      float              baseCost{};
      float              taperWeight{};
      float              taperCurve{};
      float              taperDuration{};
      float              secondAVWeight{};
      RE::BGSProjectile* projectileBase{};
      RE::BGSExplosion*  explosion{};
    };

    struct OriginalProjState
    {
      float                                                                  speed{};
      float                                                                  range{};
      float                                                                  gravity{};
      float                                                                  collisionRadius{};
      float                                                                  force{};
      float                                                                  fadeOutTime{};
      RE::BGSExplosion*                                                      explosionType{};
      REX::EnumSet<RE::BGSProjectileData::BGSProjectileFlags, std::uint16_t> flags{};
    };

    struct OriginalExplState
    {
      float radius{};
      float force{};
      float damage{};
      float imageSpaceRadius{};
    };

    class TransactionGuard
    {
    public:
      explicit TransactionGuard(SpellEditor& editor) noexcept : editor_(editor) {}

      void RecordSpell(RE::SpellItem& spell)
      {
        const RE::FormID id = spell.GetFormID();
        if (!spells_.contains(id)) {
          spells_.emplace(id, SnapshotSpell(spell));
        }
      }

      void RecordMgef(RE::EffectSetting& mgef)
      {
        const RE::FormID id = mgef.GetFormID();
        if (!mgefs_.contains(id)) {
          mgefs_.emplace(id, SnapshotMgef(mgef));
        }
      }

      void RecordProj(RE::BGSProjectile& proj)
      {
        const RE::FormID id = proj.GetFormID();
        if (!projs_.contains(id)) {
          projs_.emplace(id, SnapshotProj(proj));
        }
      }

      void RecordExpl(RE::BGSExplosion& expl)
      {
        const RE::FormID id = expl.GetFormID();
        if (!expls_.contains(id)) {
          expls_.emplace(id, SnapshotExpl(expl));
        }
      }

      void RecordNewOriginalSpell(RE::FormID id) { addedOrigSpells_.push_back(id); }
      void RecordNewSessionSpell(RE::FormID id) { addedSessSpells_.push_back(id); }
      void RecordNewOriginalMgef(RE::FormID id) { addedOrigMgefs_.push_back(id); }
      void RecordNewSessionMgef(RE::FormID id) { addedSessMgefs_.push_back(id); }
      void RecordNewOriginalProj(RE::FormID id) { addedOrigProjs_.push_back(id); }
      void RecordNewSessionProj(RE::FormID id) { addedSessProjs_.push_back(id); }
      void RecordNewOriginalExpl(RE::FormID id) { addedOrigExpls_.push_back(id); }
      void RecordNewSessionExpl(RE::FormID id) { addedSessExpls_.push_back(id); }

      void Commit() noexcept { committed_ = true; }

      void Rollback() noexcept
      {
        if (committed_) {
          return;
        }
        for (const auto& [id, snap] : spells_) {
          if (auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(id)) {
            RestoreSpell(*spell, snap);
          }
        }
        for (const auto& [id, snap] : mgefs_) {
          if (auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(id)) {
            RestoreMgef(*mgef, snap);
          }
        }
        for (const auto& [id, snap] : projs_) {
          if (auto* proj = RE::TESForm::LookupByID<RE::BGSProjectile>(id)) {
            RestoreProj(*proj, snap);
          }
        }
        for (const auto& [id, snap] : expls_) {
          if (auto* expl = RE::TESForm::LookupByID<RE::BGSExplosion>(id)) {
            RestoreExpl(*expl, snap);
          }
        }
        for (const auto id : addedOrigSpells_) editor_.originalSpells_.erase(id);
        for (const auto id : addedSessSpells_) editor_.sessionSpells_.erase(id);
        for (const auto id : addedOrigMgefs_) editor_.originalMgefs_.erase(id);
        for (const auto id : addedSessMgefs_) editor_.sessionMgefs_.erase(id);
        for (const auto id : addedOrigProjs_) editor_.originalProjs_.erase(id);
        for (const auto id : addedSessProjs_) editor_.sessionProjs_.erase(id);
        for (const auto id : addedOrigExpls_) editor_.originalExpls_.erase(id);
        for (const auto id : addedSessExpls_) editor_.sessionExpls_.erase(id);
        committed_ = true;
      }

      ~TransactionGuard()
      {
        if (!committed_) {
          Rollback();
        }
      }

    private:
      SpellEditor&                                       editor_;
      bool                                               committed_{ false };
      std::unordered_map<RE::FormID, OriginalSpellState> spells_;
      std::unordered_map<RE::FormID, OriginalMgefState>  mgefs_;
      std::unordered_map<RE::FormID, OriginalProjState>  projs_;
      std::unordered_map<RE::FormID, OriginalExplState>  expls_;
      std::vector<RE::FormID>                            addedOrigSpells_;
      std::vector<RE::FormID>                            addedSessSpells_;
      std::vector<RE::FormID>                            addedOrigMgefs_;
      std::vector<RE::FormID>                            addedSessMgefs_;
      std::vector<RE::FormID>                            addedOrigProjs_;
      std::vector<RE::FormID>                            addedSessProjs_;
      std::vector<RE::FormID>                            addedOrigExpls_;
      std::vector<RE::FormID>                            addedSessExpls_;
    };

    template <class EnumSetT, class FlagT>
    static void SetFlag(EnumSetT& flags, FlagT bit, bool enabled) noexcept
    {
      if (enabled) {
        flags.set(bit);
      } else {
        flags.reset(bit);
      }
    }

    template <class FormT>
    static FormT* ResolveForm(const Patch::FormRef& ref)
    {
      if (!ref.IsValid()) {
        return nullptr;
      }
      if (ref.IsRuntimeId()) {
        return RE::TESForm::LookupByID<FormT>(ref.formId);
      }
      auto* handler = RE::TESDataHandler::GetSingleton();
      return handler ? handler->LookupForm<FormT>(ref.formId, ref.plugin) : nullptr;
    }

    static void RefreshSpellHostility(RE::SpellItem& spell) noexcept
    {
      std::int32_t hostile = 0;
      for (const auto* ef : spell.effects) {
        if (ef && ef->baseEffect && ef->baseEffect->IsHostile()) {
          ++hostile;
        }
      }
      spell.hostileCount = hostile;
      if (auto* costliest = spell.GetCostliestEffectItem()) {
        spell.avEffectSetting = costliest->baseEffect;
      } else if (!spell.effects.empty() && spell.effects[0]) {
        spell.avEffectSetting = spell.effects[0]->baseEffect;
      } else {
        spell.avEffectSetting = nullptr;
      }
    }

    static Result PreValidateSpellEdit(
      const Patch::SpellEdit&                            edit,
      std::unordered_map<RE::FormID, std::vector<bool>>& simSpellEffects)
    {
      auto* spell = ResolveForm<RE::SpellItem>(edit.target);
      if (!spell || spell->IsDeleted()) {
        return { Status::FormNotFound, "target SpellItem not found" };
      }
      auto [it, inserted] = simSpellEffects.try_emplace(spell->GetFormID());
      auto& slots = it->second;
      if (inserted) {
        slots.reserve(spell->effects.size());
        for (const auto* ef : spell->effects) {
          slots.push_back(ef != nullptr);
        }
      }

      for (const auto& efPatch : edit.effects) {
        switch (efPatch.op) {
          case Patch::EffectOp::Modify:
            if (efPatch.index >= slots.size() || !slots[efPatch.index]) {
              return { Status::OutOfRange, "effect index out of range" };
            }
            break;
          case Patch::EffectOp::Add: {
            auto* mgef = efPatch.effectForm ? ResolveForm<RE::EffectSetting>(*efPatch.effectForm) : nullptr;
            if (!mgef || mgef->IsDeleted()) {
              return { Status::FormNotFound, "effect MGEF for Add not found" };
            }
            slots.push_back(true);
            break;
          }
          case Patch::EffectOp::Remove:
            if (efPatch.index >= slots.size()) {
              return { Status::OutOfRange, "effect index out of range" };
            }
            slots.erase(slots.begin() + static_cast<std::ptrdiff_t>(efPatch.index));
            break;
          case Patch::EffectOp::ReplaceBase: {
            if (efPatch.index >= slots.size() || !slots[efPatch.index]) {
              return { Status::OutOfRange, "effect index out of range for ReplaceBase" };
            }
            auto* mgef = efPatch.effectForm ? ResolveForm<RE::EffectSetting>(*efPatch.effectForm) : nullptr;
            if (!mgef || mgef->IsDeleted()) {
              return { Status::FormNotFound, "replacement MGEF not found" };
            }
            break;
          }
        }
      }
      return { Status::Ok, {} };
    }

    static Result PreValidateMagicEffectEdit(const Patch::MagicEffectEdit& edit)
    {
      auto* mgef = ResolveForm<RE::EffectSetting>(edit.target);
      if (!mgef || mgef->IsDeleted()) {
        return { Status::FormNotFound, "target EffectSetting not found" };
      }
      if (edit.projectileBase && edit.projectileBase->IsValid()) {
        auto* proj = ResolveForm<RE::BGSProjectile>(*edit.projectileBase);
        if (!proj || proj->IsDeleted()) {
          return { Status::FormNotFound, "MGEF projectileBase not found" };
        }
      }
      if (edit.explosion && edit.explosion->IsValid()) {
        auto* expl = ResolveForm<RE::BGSExplosion>(*edit.explosion);
        if (!expl || expl->IsDeleted()) {
          return { Status::FormNotFound, "MGEF explosion not found" };
        }
      }
      return { Status::Ok, {} };
    }

    static Result PreValidateProjectileDataEdit(const Patch::ProjectileDataEdit& edit)
    {
      auto* proj = ResolveForm<RE::BGSProjectile>(edit.target);
      if (!proj || proj->IsDeleted()) {
        return { Status::FormNotFound, "target BGSProjectile not found" };
      }
      if (edit.explosion && edit.explosion->IsValid()) {
        auto* expl = ResolveForm<RE::BGSExplosion>(*edit.explosion);
        if (!expl || expl->IsDeleted()) {
          return { Status::FormNotFound, "PROJ explosion not found" };
        }
      }
      return { Status::Ok, {} };
    }

    static Result PreValidateExplosionDataEdit(const Patch::ExplosionDataEdit& edit)
    {
      auto* expl = ResolveForm<RE::BGSExplosion>(edit.target);
      if (!expl || expl->IsDeleted()) {
        return { Status::FormNotFound, "target BGSExplosion not found" };
      }
      return { Status::Ok, {} };
    }

    Result ApplySpellEditUnchecked(const Patch::SpellEdit& edit, TransactionGuard* tx)
    {
      auto* spell = ResolveForm<RE::SpellItem>(edit.target);
      if (!spell || spell->IsDeleted()) {
        return { Status::FormNotFound, "target SpellItem not found" };
      }
      CaptureSpellBeforeMutate(*spell, tx);

      if (edit.costOverride) {
        spell->data.costOverride = *edit.costOverride;
        spell->data.flags.set(RE::SpellItem::SpellFlag::kCostOverride);
      }
      if (edit.chargeTime) {
        spell->data.chargeTime = *edit.chargeTime;
      }
      if (edit.castDuration) {
        spell->data.castDuration = *edit.castDuration;
      }
      if (edit.range) {
        spell->data.range = *edit.range;
      }
      if (edit.ignoreResistance) {
        SetFlag(spell->data.flags, RE::SpellItem::SpellFlag::kIgnoreResistance, *edit.ignoreResistance);
      }
      if (edit.noAbsorb) {
        SetFlag(spell->data.flags, RE::SpellItem::SpellFlag::kNoAbsorb, *edit.noAbsorb);
      }
      if (edit.noDualCastMods) {
        SetFlag(spell->data.flags, RE::SpellItem::SpellFlag::kNoDualCastMods, *edit.noDualCastMods);
      }

      bool effectsTouched = false;
      for (const auto& efPatch : edit.effects) {
        switch (efPatch.op) {
          case Patch::EffectOp::Modify: {
            if (efPatch.index >= spell->effects.size() || !spell->effects[efPatch.index]) {
              return { Status::OutOfRange, "effect index out of range" };
            }
            auto* ef = spell->effects[efPatch.index];
            if (efPatch.magnitude) ef->effectItem.magnitude = *efPatch.magnitude;
            if (efPatch.area) ef->effectItem.area = *efPatch.area;
            if (efPatch.duration) ef->effectItem.duration = *efPatch.duration;
            if (efPatch.cost) ef->cost = *efPatch.cost;
            effectsTouched = true;
            break;
          }
          case Patch::EffectOp::Add: {
            auto* mgef = efPatch.effectForm ? ResolveForm<RE::EffectSetting>(*efPatch.effectForm) : nullptr;
            if (!mgef || mgef->IsDeleted()) {
              return { Status::FormNotFound, "effect MGEF for Add not found" };
            }
            auto* added = new RE::Effect();
            added->baseEffect = mgef;
            added->effectItem.magnitude = efPatch.magnitude.value_or(0.0f);
            added->effectItem.area = efPatch.area.value_or(0u);
            added->effectItem.duration = efPatch.duration.value_or(0u);
            added->cost = efPatch.cost.value_or(0.0f);
            ownedEffects_.push_back(added);
            spell->effects.push_back(added);
            effectsTouched = true;
            break;
          }
          case Patch::EffectOp::Remove: {
            if (efPatch.index >= spell->effects.size()) {
              return { Status::OutOfRange, "effect index out of range" };
            }
            for (std::uint32_t i = efPatch.index; i + 1 < spell->effects.size(); ++i) {
              spell->effects[i] = spell->effects[i + 1];
            }
            spell->effects.pop_back();
            effectsTouched = true;
            break;
          }
          case Patch::EffectOp::ReplaceBase: {
            if (efPatch.index >= spell->effects.size() || !spell->effects[efPatch.index]) {
              return { Status::OutOfRange, "effect index out of range for ReplaceBase" };
            }
            auto* mgef = efPatch.effectForm ? ResolveForm<RE::EffectSetting>(*efPatch.effectForm) : nullptr;
            if (!mgef || mgef->IsDeleted()) {
              return { Status::FormNotFound, "replacement MGEF not found" };
            }
            auto* ef = spell->effects[efPatch.index];
            ef->baseEffect = mgef;
            if (efPatch.magnitude) ef->effectItem.magnitude = *efPatch.magnitude;
            if (efPatch.area) ef->effectItem.area = *efPatch.area;
            if (efPatch.duration) ef->effectItem.duration = *efPatch.duration;
            if (efPatch.cost) ef->cost = *efPatch.cost;
            effectsTouched = true;
            break;
          }
        }
      }
      if (effectsTouched) {
        RefreshSpellHostility(*spell);
      }
      return { Status::Ok, {} };
    }

    Result ApplyMagicEffectEditUnchecked(const Patch::MagicEffectEdit& edit, TransactionGuard* tx)
    {
      auto* mgef = ResolveForm<RE::EffectSetting>(edit.target);
      if (!mgef || mgef->IsDeleted()) {
        return { Status::FormNotFound, "target EffectSetting not found" };
      }

      RE::BGSProjectile* resolvedProj = nullptr;
      if (edit.projectileBase && edit.projectileBase->IsValid()) {
        resolvedProj = ResolveForm<RE::BGSProjectile>(*edit.projectileBase);
        if (!resolvedProj || resolvedProj->IsDeleted()) {
          return { Status::FormNotFound, "MGEF projectileBase not found" };
        }
      }
      RE::BGSExplosion* resolvedExpl = nullptr;
      if (edit.explosion && edit.explosion->IsValid()) {
        resolvedExpl = ResolveForm<RE::BGSExplosion>(*edit.explosion);
        if (!resolvedExpl || resolvedExpl->IsDeleted()) {
          return { Status::FormNotFound, "MGEF explosion not found" };
        }
      }

      CaptureMgefBeforeMutate(*mgef, tx);

      if (edit.baseCost) mgef->data.baseCost = *edit.baseCost;
      if (edit.taperWeight) mgef->data.taperWeight = *edit.taperWeight;
      if (edit.taperCurve) mgef->data.taperCurve = *edit.taperCurve;
      if (edit.taperDuration) mgef->data.taperDuration = *edit.taperDuration;
      if (edit.secondAVWeight) mgef->data.secondAVWeight = *edit.secondAVWeight;
      if (edit.projectileBase) {
        mgef->data.projectileBase = edit.projectileBase->IsValid() ? resolvedProj : nullptr;
      }
      if (edit.explosion) {
        mgef->data.explosion = edit.explosion->IsValid() ? resolvedExpl : nullptr;
      }
      return { Status::Ok, {} };
    }

    Result ApplyProjectileDataEditUnchecked(const Patch::ProjectileDataEdit& edit, TransactionGuard* tx)
    {
      auto* proj = ResolveForm<RE::BGSProjectile>(edit.target);
      if (!proj || proj->IsDeleted()) {
        return { Status::FormNotFound, "target BGSProjectile not found" };
      }

      RE::BGSExplosion* resolvedExpl = nullptr;
      if (edit.explosion && edit.explosion->IsValid()) {
        resolvedExpl = ResolveForm<RE::BGSExplosion>(*edit.explosion);
        if (!resolvedExpl || resolvedExpl->IsDeleted()) {
          return { Status::FormNotFound, "PROJ explosion not found" };
        }
      }

      CaptureProjBeforeMutate(*proj, tx);

      if (edit.speed) proj->data.speed = *edit.speed;
      if (edit.range) proj->data.range = *edit.range;
      if (edit.gravity) proj->data.gravity = *edit.gravity;
      if (edit.collisionRadius) proj->data.collisionRadius = *edit.collisionRadius;
      if (edit.force) proj->data.force = *edit.force;
      if (edit.fadeOutTime) proj->data.fadeOutTime = *edit.fadeOutTime;
      if (edit.explosion) {
        if (!edit.explosion->IsValid()) {
          proj->data.explosionType = nullptr;
          proj->data.flags.reset(RE::BGSProjectileData::BGSProjectileFlags::kExplosion);
        } else {
          proj->data.explosionType = resolvedExpl;
          proj->data.flags.set(RE::BGSProjectileData::BGSProjectileFlags::kExplosion);
        }
      }
      return { Status::Ok, {} };
    }

    Result ApplyExplosionDataEditUnchecked(const Patch::ExplosionDataEdit& edit, TransactionGuard* tx)
    {
      auto* expl = ResolveForm<RE::BGSExplosion>(edit.target);
      if (!expl || expl->IsDeleted()) {
        return { Status::FormNotFound, "target BGSExplosion not found" };
      }

      CaptureExplBeforeMutate(*expl, tx);

      if (edit.radius) expl->data.radius = *edit.radius;
      if (edit.force) expl->data.force = *edit.force;
      if (edit.damage) expl->data.damage = *edit.damage;
      if (edit.imageSpaceRadius) expl->data.imageSpaceRadius = *edit.imageSpaceRadius;
      return { Status::Ok, {} };
    }

    static OriginalSpellState SnapshotSpell(RE::SpellItem& spell)
    {
      OriginalSpellState snap{};
      snap.data = spell.data;
      snap.hostileCount = spell.hostileCount;
      snap.avEffectSetting = spell.avEffectSetting;
      snap.effects.reserve(spell.effects.size());
      for (auto* ef : spell.effects) {
        if (ef) {
          snap.effects.push_back(OriginalEffectEntry{
            .ptr = ef,
            .baseEffect = ef->baseEffect,
            .magnitude = ef->effectItem.magnitude,
            .area = ef->effectItem.area,
            .duration = ef->effectItem.duration,
            .cost = ef->cost
          });
        }
      }
      return snap;
    }

    static OriginalMgefState SnapshotMgef(const RE::EffectSetting& mgef) noexcept
    {
      return OriginalMgefState{
        .baseCost = mgef.data.baseCost,
        .taperWeight = mgef.data.taperWeight,
        .taperCurve = mgef.data.taperCurve,
        .taperDuration = mgef.data.taperDuration,
        .secondAVWeight = mgef.data.secondAVWeight,
        .projectileBase = mgef.data.projectileBase,
        .explosion = mgef.data.explosion
      };
    }

    static OriginalProjState SnapshotProj(const RE::BGSProjectile& proj) noexcept
    {
      return OriginalProjState{
        .speed = proj.data.speed,
        .range = proj.data.range,
        .gravity = proj.data.gravity,
        .collisionRadius = proj.data.collisionRadius,
        .force = proj.data.force,
        .fadeOutTime = proj.data.fadeOutTime,
        .explosionType = proj.data.explosionType,
        .flags = proj.data.flags
      };
    }

    static OriginalExplState SnapshotExpl(const RE::BGSExplosion& expl) noexcept
    {
      return OriginalExplState{
        .radius = expl.data.radius,
        .force = expl.data.force,
        .damage = expl.data.damage,
        .imageSpaceRadius = expl.data.imageSpaceRadius
      };
    }

    void CaptureSpellBeforeMutate(RE::SpellItem& spell, TransactionGuard* tx)
    {
      if (tx) {
        tx->RecordSpell(spell);
      }
      const RE::FormID id = spell.GetFormID();
      if (!originalSpells_.contains(id)) {
        originalSpells_.emplace(id, SnapshotSpell(spell));
        if (tx) {
          tx->RecordNewOriginalSpell(id);
        }
      }
      if (sessionScoped_ && !sessionSpells_.contains(id)) {
        sessionSpells_.emplace(id, SnapshotSpell(spell));
        if (tx) {
          tx->RecordNewSessionSpell(id);
        }
      }
    }

    void CaptureMgefBeforeMutate(RE::EffectSetting& mgef, TransactionGuard* tx)
    {
      if (tx) {
        tx->RecordMgef(mgef);
      }
      const RE::FormID id = mgef.GetFormID();
      if (!originalMgefs_.contains(id)) {
        originalMgefs_.emplace(id, SnapshotMgef(mgef));
        if (tx) {
          tx->RecordNewOriginalMgef(id);
        }
      }
      if (sessionScoped_ && !sessionMgefs_.contains(id)) {
        sessionMgefs_.emplace(id, SnapshotMgef(mgef));
        if (tx) {
          tx->RecordNewSessionMgef(id);
        }
      }
    }

    void CaptureProjBeforeMutate(RE::BGSProjectile& proj, TransactionGuard* tx)
    {
      if (tx) {
        tx->RecordProj(proj);
      }
      const RE::FormID id = proj.GetFormID();
      if (!originalProjs_.contains(id)) {
        originalProjs_.emplace(id, SnapshotProj(proj));
        if (tx) {
          tx->RecordNewOriginalProj(id);
        }
      }
      if (sessionScoped_ && !sessionProjs_.contains(id)) {
        sessionProjs_.emplace(id, SnapshotProj(proj));
        if (tx) {
          tx->RecordNewSessionProj(id);
        }
      }
    }

    void CaptureExplBeforeMutate(RE::BGSExplosion& expl, TransactionGuard* tx)
    {
      if (tx) {
        tx->RecordExpl(expl);
      }
      const RE::FormID id = expl.GetFormID();
      if (!originalExpls_.contains(id)) {
        originalExpls_.emplace(id, SnapshotExpl(expl));
        if (tx) {
          tx->RecordNewOriginalExpl(id);
        }
      }
      if (sessionScoped_ && !sessionExpls_.contains(id)) {
        sessionExpls_.emplace(id, SnapshotExpl(expl));
        if (tx) {
          tx->RecordNewSessionExpl(id);
        }
      }
    }

    static void RestoreSpell(RE::SpellItem& spell, const OriginalSpellState& snap)
    {
      spell.data = snap.data;
      spell.hostileCount = snap.hostileCount;
      spell.avEffectSetting = snap.avEffectSetting;
      spell.effects.clear();
      for (const auto& entry : snap.effects) {
        if (entry.ptr) {
          entry.ptr->baseEffect = entry.baseEffect;
          entry.ptr->effectItem.magnitude = entry.magnitude;
          entry.ptr->effectItem.area = entry.area;
          entry.ptr->effectItem.duration = entry.duration;
          entry.ptr->cost = entry.cost;
          spell.effects.push_back(entry.ptr);
        }
      }
    }

    static void RestoreMgef(RE::EffectSetting& mgef, const OriginalMgefState& snap) noexcept
    {
      mgef.data.baseCost = snap.baseCost;
      mgef.data.taperWeight = snap.taperWeight;
      mgef.data.taperCurve = snap.taperCurve;
      mgef.data.taperDuration = snap.taperDuration;
      mgef.data.secondAVWeight = snap.secondAVWeight;
      mgef.data.projectileBase = snap.projectileBase;
      mgef.data.explosion = snap.explosion;
    }

    static void RestoreProj(RE::BGSProjectile& proj, const OriginalProjState& snap) noexcept
    {
      proj.data.speed = snap.speed;
      proj.data.range = snap.range;
      proj.data.gravity = snap.gravity;
      proj.data.collisionRadius = snap.collisionRadius;
      proj.data.force = snap.force;
      proj.data.fadeOutTime = snap.fadeOutTime;
      proj.data.explosionType = snap.explosionType;
      proj.data.flags = snap.flags;
    }

    static void RestoreExpl(RE::BGSExplosion& expl, const OriginalExplState& snap) noexcept
    {
      expl.data.radius = snap.radius;
      expl.data.force = snap.force;
      expl.data.damage = snap.damage;
      expl.data.imageSpaceRadius = snap.imageSpaceRadius;
    }

    bool                                               sessionScoped_{ false };
    std::unordered_map<RE::FormID, OriginalSpellState> originalSpells_;
    std::unordered_map<RE::FormID, OriginalMgefState>  originalMgefs_;
    std::unordered_map<RE::FormID, OriginalProjState>  originalProjs_;
    std::unordered_map<RE::FormID, OriginalExplState>  originalExpls_;
    std::unordered_map<RE::FormID, OriginalSpellState> sessionSpells_;
    std::unordered_map<RE::FormID, OriginalMgefState>  sessionMgefs_;
    std::unordered_map<RE::FormID, OriginalProjState>  sessionProjs_;
    std::unordered_map<RE::FormID, OriginalExplState>  sessionExpls_;
    std::vector<RE::Effect*>                           ownedEffects_;
  };
}
