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

      for (const auto& s : doc.spells) {
        if (const auto r = ApplySpellEdit(s); !r) return r;
      }
      for (const auto& m : doc.magicEffects) {
        if (const auto r = ApplyMagicEffectEdit(m); !r) return r;
      }
      for (const auto& p : doc.projectiles) {
        if (const auto r = ApplyProjectileDataEdit(p); !r) return r;
      }
      for (const auto& e : doc.explosions) {
        if (const auto r = ApplyExplosionDataEdit(e); !r) return r;
      }
      return { Status::Ok, {} };
    }

    Result ApplySpellEdit(const Patch::SpellEdit& edit)
    {
      if (const auto valid = Patch::ValidateSpellEdit(edit); !valid) {
        return { Status::ValidationFailed, valid.error };
      }
      auto* spell = ResolveForm<RE::SpellItem>(edit.target);
      if (!spell || spell->IsDeleted()) {
        return { Status::FormNotFound, "target SpellItem not found" };
      }

      CaptureSpellOriginal(*spell);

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

      for (const auto& efPatch : edit.effects) {
        switch (efPatch.op) {
          case Patch::EffectOp::Modify: {
            if (const auto r = SetSpellEffect(
                  spell->GetFormID(), efPatch.index, efPatch.magnitude, efPatch.area, efPatch.duration, efPatch.cost);
                !r) {
              return r;
            }
            break;
          }
          case Patch::EffectOp::Add: {
            auto* mgef = efPatch.effectForm ? ResolveForm<RE::EffectSetting>(*efPatch.effectForm) : nullptr;
            if (!mgef || mgef->IsDeleted()) {
              return { Status::FormNotFound, "effect MGEF for Add not found" };
            }
            if (const auto r = AddSpellEffect(
                  spell->GetFormID(),
                  mgef->GetFormID(),
                  efPatch.magnitude.value_or(0.0f),
                  efPatch.area.value_or(0u),
                  efPatch.duration.value_or(0u),
                  efPatch.cost.value_or(0.0f),
                  nullptr);
                !r) {
              return r;
            }
            break;
          }
          case Patch::EffectOp::Remove: {
            if (const auto r = RemoveSpellEffect(spell->GetFormID(), efPatch.index); !r) {
              return r;
            }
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
            break;
          }
        }
      }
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
      CaptureSpellOriginal(*spell);

      auto* ef = spell->effects[index];
      if (magnitude) ef->effectItem.magnitude = *magnitude;
      if (area) ef->effectItem.area = *area;
      if (duration) ef->effectItem.duration = *duration;
      if (cost) ef->cost = *cost;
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
      CaptureSpellOriginal(*spell);

      auto* added = new RE::Effect();
      added->baseEffect = mgef;
      added->effectItem.magnitude = magnitude;
      added->effectItem.area = area;
      added->effectItem.duration = duration;
      added->cost = cost;
      ownedEffects_.push_back(added);

      const auto newIndex = static_cast<std::uint32_t>(spell->effects.size());
      spell->effects.push_back(added);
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
      CaptureSpellOriginal(*spell);

      // Erase slot without deleting engine-owned RE::Effect* so active effects never dangle.
      for (std::uint32_t i = index; i + 1 < spell->effects.size(); ++i) {
        spell->effects[i] = spell->effects[i + 1];
      }
      spell->effects.pop_back();
      return { Status::Ok, {} };
    }

    Result ApplyMagicEffectEdit(const Patch::MagicEffectEdit& edit)
    {
      if (const auto valid = Patch::ValidateMagicEffectEdit(edit); !valid) {
        return { Status::ValidationFailed, valid.error };
      }
      auto* mgef = ResolveForm<RE::EffectSetting>(edit.target);
      if (!mgef || mgef->IsDeleted()) {
        return { Status::FormNotFound, "target EffectSetting not found" };
      }
      CaptureMgefOriginal(*mgef);

      if (edit.baseCost) mgef->data.baseCost = *edit.baseCost;
      if (edit.taperWeight) mgef->data.taperWeight = *edit.taperWeight;
      if (edit.taperCurve) mgef->data.taperCurve = *edit.taperCurve;
      if (edit.taperDuration) mgef->data.taperDuration = *edit.taperDuration;
      if (edit.secondAVWeight) mgef->data.secondAVWeight = *edit.secondAVWeight;

      if (edit.projectileBase) {
        if (!edit.projectileBase->IsValid()) {
          mgef->data.projectileBase = nullptr;
        } else {
          auto* proj = ResolveForm<RE::BGSProjectile>(*edit.projectileBase);
          if (!proj || proj->IsDeleted()) {
            return { Status::FormNotFound, "MGEF projectileBase not found" };
          }
          mgef->data.projectileBase = proj;
        }
      }
      if (edit.explosion) {
        if (!edit.explosion->IsValid()) {
          mgef->data.explosion = nullptr;
        } else {
          auto* expl = ResolveForm<RE::BGSExplosion>(*edit.explosion);
          if (!expl || expl->IsDeleted()) {
            return { Status::FormNotFound, "MGEF explosion not found" };
          }
          mgef->data.explosion = expl;
        }
      }
      return { Status::Ok, {} };
    }

    Result ApplyProjectileDataEdit(const Patch::ProjectileDataEdit& edit)
    {
      if (const auto valid = Patch::ValidateProjectileDataEdit(edit); !valid) {
        return { Status::ValidationFailed, valid.error };
      }
      auto* proj = ResolveForm<RE::BGSProjectile>(edit.target);
      if (!proj || proj->IsDeleted()) {
        return { Status::FormNotFound, "target BGSProjectile not found" };
      }
      CaptureProjOriginal(*proj);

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
          auto* expl = ResolveForm<RE::BGSExplosion>(*edit.explosion);
          if (!expl || expl->IsDeleted()) {
            return { Status::FormNotFound, "PROJ explosion not found" };
          }
          proj->data.explosionType = expl;
          proj->data.flags.set(RE::BGSProjectileData::BGSProjectileFlags::kExplosion);
        }
      }
      return { Status::Ok, {} };
    }

    Result ApplyExplosionDataEdit(const Patch::ExplosionDataEdit& edit)
    {
      if (const auto valid = Patch::ValidateExplosionDataEdit(edit); !valid) {
        return { Status::ValidationFailed, valid.error };
      }
      auto* expl = ResolveForm<RE::BGSExplosion>(edit.target);
      if (!expl || expl->IsDeleted()) {
        return { Status::FormNotFound, "target BGSExplosion not found" };
      }
      CaptureExplOriginal(*expl);

      if (edit.radius) expl->data.radius = *edit.radius;
      if (edit.force) expl->data.force = *edit.force;
      if (edit.damage) expl->data.damage = *edit.damage;
      if (edit.imageSpaceRadius) expl->data.imageSpaceRadius = *edit.imageSpaceRadius;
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
      originalSpells_.erase(it);
      return true;
    }

    void ResetAll()
    {
      for (const auto& [id, snap] : originalSpells_) {
        if (auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(id)) {
          RestoreSpell(*spell, snap);
        }
      }
      originalSpells_.clear();

      for (const auto& [id, snap] : originalMgefs_) {
        if (auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(id)) {
          mgef->data.baseCost = snap.baseCost;
          mgef->data.taperWeight = snap.taperWeight;
          mgef->data.taperCurve = snap.taperCurve;
          mgef->data.taperDuration = snap.taperDuration;
          mgef->data.secondAVWeight = snap.secondAVWeight;
          mgef->data.projectileBase = snap.projectileBase;
          mgef->data.explosion = snap.explosion;
        }
      }
      originalMgefs_.clear();

      for (const auto& [id, snap] : originalProjs_) {
        if (auto* proj = RE::TESForm::LookupByID<RE::BGSProjectile>(id)) {
          proj->data.speed = snap.speed;
          proj->data.range = snap.range;
          proj->data.gravity = snap.gravity;
          proj->data.collisionRadius = snap.collisionRadius;
          proj->data.force = snap.force;
          proj->data.fadeOutTime = snap.fadeOutTime;
          proj->data.explosionType = snap.explosionType;
          proj->data.flags = snap.flags;
        }
      }
      originalProjs_.clear();

      for (const auto& [id, snap] : originalExpls_) {
        if (auto* expl = RE::TESForm::LookupByID<RE::BGSExplosion>(id)) {
          expl->data.radius = snap.radius;
          expl->data.force = snap.force;
          expl->data.damage = snap.damage;
          expl->data.imageSpaceRadius = snap.imageSpaceRadius;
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
      float                                                       speed{};
      float                                                       range{};
      float                                                       gravity{};
      float                                                       collisionRadius{};
      float                                                       force{};
      float                                                       fadeOutTime{};
      RE::BGSExplosion*                                           explosionType{};
      REX::EnumSet<RE::BGSProjectileData::BGSProjectileFlags, std::uint16_t> flags{};
    };

    struct OriginalExplState
    {
      float radius{};
      float force{};
      float damage{};
      float imageSpaceRadius{};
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

    void CaptureSpellOriginal(RE::SpellItem& spell)
    {
      if (originalSpells_.contains(spell.GetFormID())) {
        return;
      }
      OriginalSpellState snap{};
      snap.data = spell.data;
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
      originalSpells_.emplace(spell.GetFormID(), std::move(snap));
    }

    static void RestoreSpell(RE::SpellItem& spell, const OriginalSpellState& snap)
    {
      spell.data = snap.data;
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

    void CaptureMgefOriginal(RE::EffectSetting& mgef)
    {
      if (originalMgefs_.contains(mgef.GetFormID())) {
        return;
      }
      originalMgefs_.emplace(mgef.GetFormID(), OriginalMgefState{
        .baseCost = mgef.data.baseCost,
        .taperWeight = mgef.data.taperWeight,
        .taperCurve = mgef.data.taperCurve,
        .taperDuration = mgef.data.taperDuration,
        .secondAVWeight = mgef.data.secondAVWeight,
        .projectileBase = mgef.data.projectileBase,
        .explosion = mgef.data.explosion
      });
    }

    void CaptureProjOriginal(RE::BGSProjectile& proj)
    {
      if (originalProjs_.contains(proj.GetFormID())) {
        return;
      }
      originalProjs_.emplace(proj.GetFormID(), OriginalProjState{
        .speed = proj.data.speed,
        .range = proj.data.range,
        .gravity = proj.data.gravity,
        .collisionRadius = proj.data.collisionRadius,
        .force = proj.data.force,
        .fadeOutTime = proj.data.fadeOutTime,
        .explosionType = proj.data.explosionType,
        .flags = proj.data.flags
      });
    }

    void CaptureExplOriginal(RE::BGSExplosion& expl)
    {
      if (originalExpls_.contains(expl.GetFormID())) {
        return;
      }
      originalExpls_.emplace(expl.GetFormID(), OriginalExplState{
        .radius = expl.data.radius,
        .force = expl.data.force,
        .damage = expl.data.damage,
        .imageSpaceRadius = expl.data.imageSpaceRadius
      });
    }

    std::unordered_map<RE::FormID, OriginalSpellState> originalSpells_;
    std::unordered_map<RE::FormID, OriginalMgefState>  originalMgefs_;
    std::unordered_map<RE::FormID, OriginalProjState>  originalProjs_;
    std::unordered_map<RE::FormID, OriginalExplState>  originalExpls_;
    std::vector<RE::Effect*>                           ownedEffects_;
  };
}
