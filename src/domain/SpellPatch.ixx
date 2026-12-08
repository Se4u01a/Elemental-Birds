module;

#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

export module Firebird.SpellPatch;
import Firebird.Json;

export namespace Firebird::Patch
{
  inline constexpr float kMaxMagnitude = 100000.0f;
  inline constexpr std::uint32_t kMaxArea = 10000u;
  inline constexpr std::uint32_t kMaxDuration = 86400u;
  inline constexpr std::int32_t kMaxSpellCost = 100000;
  inline constexpr float kMaxChargeTime = 60.0f;
  inline constexpr float kMaxRange = 50000.0f;
  inline constexpr float kMaxSpeed = 20000.0f;
  inline constexpr float kMaxGravity = 20.0f;
  inline constexpr float kMaxForce = 10000.0f;
  inline constexpr float kMaxRadius = 10000.0f;

  struct ValidationResult
  {
    bool        ok{ true };
    std::string error{};

    [[nodiscard]] explicit operator bool() const noexcept { return ok; }

    static ValidationResult Success() { return { true, {} }; }
    static ValidationResult Fail(std::string message) { return { false, std::move(message) }; }
  };

  struct FormRef
  {
    std::string   plugin{};
    std::uint32_t formId{};  // localFormId when plugin is non-empty; full runtime FormID when plugin is empty.

    [[nodiscard]] bool IsValid() const noexcept { return formId != 0; }
    [[nodiscard]] bool IsRuntimeId() const noexcept { return plugin.empty() && formId != 0; }
    bool operator==(const FormRef&) const = default;
  };

  enum class EffectOp : std::uint8_t
  {
    Modify = 0,
    Add,
    Remove,
    ReplaceBase
  };

  struct EffectPatch
  {
    EffectOp                     op{ EffectOp::Modify };
    std::uint32_t                index{};
    std::optional<FormRef>       effectForm{};
    std::optional<float>         magnitude{};
    std::optional<std::uint32_t> area{};
    std::optional<std::uint32_t> duration{};
    std::optional<float>         cost{};
  };

  struct SpellEdit
  {
    FormRef                     target{};
    std::optional<std::int32_t> costOverride{};
    std::optional<float>        chargeTime{};
    std::optional<float>        castDuration{};
    std::optional<float>        range{};
    std::optional<bool>         ignoreResistance{};
    std::optional<bool>         noAbsorb{};
    std::optional<bool>         noDualCastMods{};
    std::vector<EffectPatch>    effects{};
  };

  struct MagicEffectEdit
  {
    FormRef                target{};
    std::optional<float>   baseCost{};
    std::optional<float>   taperWeight{};
    std::optional<float>   taperCurve{};
    std::optional<float>   taperDuration{};
    std::optional<float>   secondAVWeight{};
    std::optional<FormRef> projectileBase{};  // formId == 0 clears projectileBase when set explicitly via null
    std::optional<FormRef> explosion{};
  };

  struct ProjectileDataEdit
  {
    FormRef                target{};
    std::optional<float>   speed{};
    std::optional<float>   range{};
    std::optional<float>   gravity{};
    std::optional<float>   collisionRadius{};
    std::optional<float>   force{};
    std::optional<float>   fadeOutTime{};
    std::optional<FormRef> explosion{};
  };

  struct ExplosionDataEdit
  {
    FormRef              target{};
    std::optional<float> radius{};
    std::optional<float> force{};
    std::optional<float> damage{};
    std::optional<float> imageSpaceRadius{};
  };

  struct PatchDocument
  {
    std::vector<SpellEdit>          spells{};
    std::vector<MagicEffectEdit>    magicEffects{};
    std::vector<ProjectileDataEdit> projectiles{};
    std::vector<ExplosionDataEdit>  explosions{};
  };

  struct ParseResult
  {
    std::optional<PatchDocument> document{};
    std::string                  error{};

    [[nodiscard]] explicit operator bool() const noexcept { return document.has_value(); }
  };

  namespace detail
  {
    inline bool IsFiniteInRange(float value, float minVal, float maxVal) noexcept
    {
      return std::isfinite(value) && value >= minVal && value <= maxVal;
    }

    inline Json::Result<FormRef> ParseFormRefValue(const Json::Value& value, bool allowNullClear = false)
    {
      if (allowNullClear && value.IsNull()) {
        return Json::Result<FormRef>::Ok(FormRef{});
      }
      if (const auto num = value.AsNumber()) {
        if (!std::isfinite(*num) || *num <= 0.0 || *num > 4294967295.0 || std::floor(*num) != *num) {
          return Json::Result<FormRef>::Fail("numeric runtime FormID must be a positive uint32");
        }
        return Json::Result<FormRef>::Ok(FormRef{ {}, static_cast<std::uint32_t>(*num) });
      }
      const auto* str = value.AsString();
      if (!str) {
        return Json::Result<FormRef>::Fail("form reference must be 'Plugin.esp|0xFormID' or uint32");
      }
      const std::string_view spec = *str;
      const auto sep = spec.find('|');
      if (sep == spec.npos) {
        // Require explicit 0x/0X prefix for bare runtime FormID strings so invalid words like "bad" are rejected.
        auto idText = Json::Trim(spec);
        if (idText.size() <= 2 || idText[0] != '0' || (idText[1] != 'x' && idText[1] != 'X')) {
          return Json::Result<FormRef>::Fail("FormRef must be 'Plugin.esp|0xFormID' or '0xFormID'");
        }
        idText.remove_prefix(2);
        std::uint32_t id{};
        const auto [ptr, ec] = std::from_chars(idText.data(), idText.data() + idText.size(), id, 16);
        if (ec != std::errc{} || ptr != idText.data() + idText.size() || id == 0) {
          return Json::Result<FormRef>::Fail("FormRef must be 'Plugin.esp|0xFormID' or '0xFormID'");
        }
        return Json::Result<FormRef>::Ok(FormRef{ {}, id });
      }

      const auto plugin = Json::Trim(spec.substr(0, sep));
      auto idText = Json::Trim(spec.substr(sep + 1));
      if (plugin.empty() ||
          !(Json::EndsWithIgnoreCase(plugin, ".esp") ||
            Json::EndsWithIgnoreCase(plugin, ".esm") ||
            Json::EndsWithIgnoreCase(plugin, ".esl"))) {
        return Json::Result<FormRef>::Fail("FormRef plugin name must end with .esp, .esm, or .esl");
      }
      if (idText.size() >= 2 && idText[0] == '0' && (idText[1] == 'x' || idText[1] == 'X')) {
        idText.remove_prefix(2);
      }
      std::uint32_t localId{};
      const auto [ptr, ec] = std::from_chars(idText.data(), idText.data() + idText.size(), localId, 16);
      if (ec != std::errc{} || ptr != idText.data() + idText.size() || localId == 0 || localId > 0x00FFFFFFu) {
        return Json::Result<FormRef>::Fail("FormRef local FormID must be in 0x000001..0x00FFFFFF");
      }
      return Json::Result<FormRef>::Ok(FormRef{ std::string(plugin), localId });
    }

    inline Json::Result<std::optional<float>> ReadOptFloat(const Json::Object& obj, std::string_view key)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return Json::Result<std::optional<float>>::Ok(std::nullopt);
      }
      const auto num = it->second.AsNumber();
      if (!num || !std::isfinite(*num)) {
        return Json::Result<std::optional<float>>::Fail("field '" + std::string(key) + "' must be a finite number");
      }
      return Json::Result<std::optional<float>>::Ok(static_cast<float>(*num));
    }

    inline Json::Result<std::optional<std::uint32_t>> ReadOptUint(const Json::Object& obj, std::string_view key)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return Json::Result<std::optional<std::uint32_t>>::Ok(std::nullopt);
      }
      const auto num = it->second.AsNumber();
      if (!num || !std::isfinite(*num) || *num < 0.0 || *num > 4294967295.0 || std::floor(*num) != *num) {
        return Json::Result<std::optional<std::uint32_t>>::Fail(
          "field '" + std::string(key) + "' must be a non-negative integer");
      }
      return Json::Result<std::optional<std::uint32_t>>::Ok(static_cast<std::uint32_t>(*num));
    }

    inline Json::Result<std::optional<std::int32_t>> ReadOptInt(const Json::Object& obj, std::string_view key)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return Json::Result<std::optional<std::int32_t>>::Ok(std::nullopt);
      }
      const auto num = it->second.AsNumber();
      if (!num || !std::isfinite(*num) || *num < -2147483648.0 || *num > 2147483647.0 || std::floor(*num) != *num) {
        return Json::Result<std::optional<std::int32_t>>::Fail("field '" + std::string(key) + "' must be an integer");
      }
      return Json::Result<std::optional<std::int32_t>>::Ok(static_cast<std::int32_t>(*num));
    }

    inline Json::Result<std::optional<bool>> ReadOptBool(const Json::Object& obj, std::string_view key)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return Json::Result<std::optional<bool>>::Ok(std::nullopt);
      }
      const auto b = it->second.AsBool();
      if (!b) {
        return Json::Result<std::optional<bool>>::Fail("field '" + std::string(key) + "' must be a boolean");
      }
      return Json::Result<std::optional<bool>>::Ok(*b);
    }
  }  // namespace detail

  [[nodiscard]] inline ValidationResult ValidateEffectPatch(const EffectPatch& patch)
  {
    if ((patch.op == EffectOp::Add || patch.op == EffectOp::ReplaceBase) &&
        (!patch.effectForm || !patch.effectForm->IsValid())) {
      return ValidationResult::Fail("effect Add/ReplaceBase requires a valid magic effect form");
    }
    if (patch.magnitude && !detail::IsFiniteInRange(*patch.magnitude, -kMaxMagnitude, kMaxMagnitude)) {
      return ValidationResult::Fail("effect magnitude out of allowed range");
    }
    if (patch.area && *patch.area > kMaxArea) {
      return ValidationResult::Fail("effect area out of allowed range");
    }
    if (patch.duration && *patch.duration > kMaxDuration) {
      return ValidationResult::Fail("effect duration out of allowed range");
    }
    if (patch.cost && !detail::IsFiniteInRange(*patch.cost, 0.0f, static_cast<float>(kMaxSpellCost))) {
      return ValidationResult::Fail("effect cost out of allowed range");
    }
    return ValidationResult::Success();
  }

  [[nodiscard]] inline ValidationResult ValidateSpellEdit(const SpellEdit& edit)
  {
    if (!edit.target.IsValid()) {
      return ValidationResult::Fail("spell edit requires a valid target spell form");
    }
    if (edit.costOverride && (*edit.costOverride < 0 || *edit.costOverride > kMaxSpellCost)) {
      return ValidationResult::Fail("spell costOverride must be in [0, 100000]");
    }
    if (edit.chargeTime && !detail::IsFiniteInRange(*edit.chargeTime, 0.0f, kMaxChargeTime)) {
      return ValidationResult::Fail("spell chargeTime must be in [0, 60]");
    }
    if (edit.castDuration && !detail::IsFiniteInRange(*edit.castDuration, 0.0f, kMaxChargeTime)) {
      return ValidationResult::Fail("spell castDuration must be in [0, 60]");
    }
    if (edit.range && !detail::IsFiniteInRange(*edit.range, 0.0f, kMaxRange)) {
      return ValidationResult::Fail("spell range must be in [0, 50000]");
    }
    for (const auto& ef : edit.effects) {
      if (auto res = ValidateEffectPatch(ef); !res) {
        return res;
      }
    }
    return ValidationResult::Success();
  }

  [[nodiscard]] inline ValidationResult ValidateMagicEffectEdit(const MagicEffectEdit& edit)
  {
    if (!edit.target.IsValid()) {
      return ValidationResult::Fail("magic effect edit requires a valid target MGEF form");
    }
    if (edit.baseCost && !detail::IsFiniteInRange(*edit.baseCost, 0.0f, static_cast<float>(kMaxSpellCost))) {
      return ValidationResult::Fail("MGEF baseCost out of allowed range");
    }
    if (edit.taperWeight && !detail::IsFiniteInRange(*edit.taperWeight, 0.0f, 100.0f)) {
      return ValidationResult::Fail("MGEF taperWeight out of allowed range");
    }
    if (edit.taperCurve && !detail::IsFiniteInRange(*edit.taperCurve, 0.0f, 100.0f)) {
      return ValidationResult::Fail("MGEF taperCurve out of allowed range");
    }
    if (edit.taperDuration && !detail::IsFiniteInRange(*edit.taperDuration, 0.0f, 3600.0f)) {
      return ValidationResult::Fail("MGEF taperDuration out of allowed range");
    }
    if (edit.secondAVWeight && !detail::IsFiniteInRange(*edit.secondAVWeight, 0.0f, 100.0f)) {
      return ValidationResult::Fail("MGEF secondAVWeight out of allowed range");
    }
    return ValidationResult::Success();
  }

  [[nodiscard]] inline ValidationResult ValidateProjectileDataEdit(const ProjectileDataEdit& edit)
  {
    if (!edit.target.IsValid()) {
      return ValidationResult::Fail("projectile data edit requires a valid target PROJ form");
    }
    if (edit.speed && !detail::IsFiniteInRange(*edit.speed, 1.0f, kMaxSpeed)) {
      return ValidationResult::Fail("PROJ speed must be in [1, 20000]");
    }
    if (edit.range && !detail::IsFiniteInRange(*edit.range, 1.0f, kMaxRange)) {
      return ValidationResult::Fail("PROJ range must be in [1, 50000]");
    }
    if (edit.gravity && !detail::IsFiniteInRange(*edit.gravity, 0.0f, kMaxGravity)) {
      return ValidationResult::Fail("PROJ gravity must be in [0, 20]");
    }
    if (edit.collisionRadius && !detail::IsFiniteInRange(*edit.collisionRadius, 0.0f, 1000.0f)) {
      return ValidationResult::Fail("PROJ collisionRadius must be in [0, 1000]");
    }
    if (edit.force && !detail::IsFiniteInRange(*edit.force, 0.0f, kMaxForce)) {
      return ValidationResult::Fail("PROJ force must be in [0, 10000]");
    }
    if (edit.fadeOutTime && !detail::IsFiniteInRange(*edit.fadeOutTime, 0.0f, 60.0f)) {
      return ValidationResult::Fail("PROJ fadeOutTime must be in [0, 60]");
    }
    return ValidationResult::Success();
  }

  [[nodiscard]] inline ValidationResult ValidateExplosionDataEdit(const ExplosionDataEdit& edit)
  {
    if (!edit.target.IsValid()) {
      return ValidationResult::Fail("explosion data edit requires a valid target EXPL form");
    }
    if (edit.radius && !detail::IsFiniteInRange(*edit.radius, 0.0f, kMaxRadius)) {
      return ValidationResult::Fail("EXPL radius must be in [0, 10000]");
    }
    if (edit.force && !detail::IsFiniteInRange(*edit.force, 0.0f, kMaxForce)) {
      return ValidationResult::Fail("EXPL force must be in [0, 10000]");
    }
    if (edit.damage && !detail::IsFiniteInRange(*edit.damage, 0.0f, kMaxMagnitude)) {
      return ValidationResult::Fail("EXPL damage must be in [0, 100000]");
    }
    if (edit.imageSpaceRadius && !detail::IsFiniteInRange(*edit.imageSpaceRadius, 0.0f, kMaxRadius)) {
      return ValidationResult::Fail("EXPL imageSpaceRadius must be in [0, 10000]");
    }
    return ValidationResult::Success();
  }

  [[nodiscard]] inline ValidationResult ValidatePatchDocument(const PatchDocument& doc)
  {
    for (const auto& s : doc.spells) {
      if (auto r = ValidateSpellEdit(s); !r) return r;
    }
    for (const auto& m : doc.magicEffects) {
      if (auto r = ValidateMagicEffectEdit(m); !r) return r;
    }
    for (const auto& p : doc.projectiles) {
      if (auto r = ValidateProjectileDataEdit(p); !r) return r;
    }
    for (const auto& e : doc.explosions) {
      if (auto r = ValidateExplosionDataEdit(e); !r) return r;
    }
    return ValidationResult::Success();
  }

  [[nodiscard]] inline ParseResult ParsePatchDocumentJson(std::string_view jsonText)
  {
    auto root = Json::Parse(jsonText);
    if (!root) {
      return { std::nullopt, root.error.message };
    }
    const auto* obj = root->AsObject();
    if (!obj) {
      return { std::nullopt, "patch JSON root must be an object" };
    }
    if (const auto ver = obj->find("schemaVersion"); ver != obj->end()) {
      const auto n = ver->second.AsNumber();
      if (!n || (*n != 1.0 && *n != 2.0)) {
        return { std::nullopt, "unsupported patch schemaVersion" };
      }
    }

    PatchDocument doc{};

    if (const auto it = obj->find("spells"); it != obj->end()) {
      const auto* arr = it->second.AsArray();
      if (!arr) return { std::nullopt, "'spells' must be an array" };
      for (const auto& entryVal : *arr) {
        const auto* entry = entryVal.AsObject();
        if (!entry) return { std::nullopt, "each entry in 'spells' must be an object" };
        const auto targetIt = entry->find("target");
        if (targetIt == entry->end()) return { std::nullopt, "spell patch requires 'target'" };
        auto target = detail::ParseFormRefValue(targetIt->second);
        if (!target) return { std::nullopt, target.error.message };

        SpellEdit edit{};
        edit.target = std::move(*target);

        auto cost = detail::ReadOptInt(*entry, "costOverride");
        if (!cost) return { std::nullopt, cost.error.message };
        if (!*cost) {
          cost = detail::ReadOptInt(*entry, "cost");
          if (!cost) return { std::nullopt, cost.error.message };
        }
        auto charge = detail::ReadOptFloat(*entry, "chargeTime");
        if (!charge) return { std::nullopt, charge.error.message };
        auto castDur = detail::ReadOptFloat(*entry, "castDuration");
        if (!castDur) return { std::nullopt, castDur.error.message };
        auto range = detail::ReadOptFloat(*entry, "range");
        if (!range) return { std::nullopt, range.error.message };
        auto ignRes = detail::ReadOptBool(*entry, "ignoreResistance");
        if (!ignRes) return { std::nullopt, ignRes.error.message };
        auto noAbs = detail::ReadOptBool(*entry, "noAbsorb");
        if (!noAbs) return { std::nullopt, noAbs.error.message };
        auto noDual = detail::ReadOptBool(*entry, "noDualCastMods");
        if (!noDual) return { std::nullopt, noDual.error.message };

        edit.costOverride = *cost;
        edit.chargeTime = *charge;
        edit.castDuration = *castDur;
        edit.range = *range;
        edit.ignoreResistance = *ignRes;
        edit.noAbsorb = *noAbs;
        edit.noDualCastMods = *noDual;

        if (const auto efIt = entry->find("effects"); efIt != entry->end()) {
          const auto* efArr = efIt->second.AsArray();
          if (!efArr) return { std::nullopt, "'spells[].effects' must be an array" };
          for (const auto& efVal : *efArr) {
            const auto* efObj = efVal.AsObject();
            if (!efObj) return { std::nullopt, "each spell effect patch must be an object" };
            EffectPatch ep{};
            if (const auto opIt = efObj->find("op"); opIt != efObj->end()) {
              const auto* opStr = opIt->second.AsString();
              if (!opStr) return { std::nullopt, "effect 'op' must be a string" };
              if (*opStr == "modify") ep.op = EffectOp::Modify;
              else if (*opStr == "add") ep.op = EffectOp::Add;
              else if (*opStr == "remove") ep.op = EffectOp::Remove;
              else if (*opStr == "replaceBase") ep.op = EffectOp::ReplaceBase;
              else return { std::nullopt, "unknown effect 'op': " + *opStr };
            }
            auto idx = detail::ReadOptUint(*efObj, "index");
            if (!idx) return { std::nullopt, idx.error.message };
            ep.index = idx->value_or(0u);
            auto mgefIt = efObj->find("effect");
            if (mgefIt == efObj->end()) {
              mgefIt = efObj->find("mgef");
            }
            if (mgefIt != efObj->end()) {
              auto ref = detail::ParseFormRefValue(mgefIt->second);
              if (!ref) return { std::nullopt, ref.error.message };
              ep.effectForm = std::move(*ref);
            }
            auto mag = detail::ReadOptFloat(*efObj, "magnitude");
            if (!mag) return { std::nullopt, mag.error.message };
            auto area = detail::ReadOptUint(*efObj, "area");
            if (!area) return { std::nullopt, area.error.message };
            auto dur = detail::ReadOptUint(*efObj, "duration");
            if (!dur) return { std::nullopt, dur.error.message };
            auto efCost = detail::ReadOptFloat(*efObj, "cost");
            if (!efCost) return { std::nullopt, efCost.error.message };
            ep.magnitude = *mag;
            ep.area = *area;
            ep.duration = *dur;
            ep.cost = *efCost;
            edit.effects.push_back(std::move(ep));
          }
        }
        doc.spells.push_back(std::move(edit));
      }
    }

    if (const auto it = obj->find("magicEffects"); it != obj->end()) {
      const auto* arr = it->second.AsArray();
      if (!arr) return { std::nullopt, "'magicEffects' must be an array" };
      for (const auto& entryVal : *arr) {
        const auto* entry = entryVal.AsObject();
        if (!entry) return { std::nullopt, "each entry in 'magicEffects' must be an object" };
        const auto targetIt = entry->find("target");
        if (targetIt == entry->end()) return { std::nullopt, "magicEffect patch requires 'target'" };
        auto target = detail::ParseFormRefValue(targetIt->second);
        if (!target) return { std::nullopt, target.error.message };

        MagicEffectEdit edit{};
        edit.target = std::move(*target);
        auto baseCost = detail::ReadOptFloat(*entry, "baseCost");
        if (!baseCost) return { std::nullopt, baseCost.error.message };
        auto taperW = detail::ReadOptFloat(*entry, "taperWeight");
        if (!taperW) return { std::nullopt, taperW.error.message };
        auto taperC = detail::ReadOptFloat(*entry, "taperCurve");
        if (!taperC) return { std::nullopt, taperC.error.message };
        auto taperD = detail::ReadOptFloat(*entry, "taperDuration");
        if (!taperD) return { std::nullopt, taperD.error.message };
        auto secW = detail::ReadOptFloat(*entry, "secondAVWeight");
        if (!secW) return { std::nullopt, secW.error.message };
        edit.baseCost = *baseCost;
        edit.taperWeight = *taperW;
        edit.taperCurve = *taperC;
        edit.taperDuration = *taperD;
        edit.secondAVWeight = *secW;

        if (const auto pIt = entry->find("projectile"); pIt != entry->end()) {
          auto ref = detail::ParseFormRefValue(pIt->second, true);
          if (!ref) return { std::nullopt, ref.error.message };
          edit.projectileBase = std::move(*ref);
        }
        if (const auto eIt = entry->find("explosion"); eIt != entry->end()) {
          auto ref = detail::ParseFormRefValue(eIt->second, true);
          if (!ref) return { std::nullopt, ref.error.message };
          edit.explosion = std::move(*ref);
        }
        doc.magicEffects.push_back(std::move(edit));
      }
    }

    if (const auto it = obj->find("projectiles"); it != obj->end()) {
      const auto* arr = it->second.AsArray();
      if (!arr) return { std::nullopt, "'projectiles' must be an array" };
      for (const auto& entryVal : *arr) {
        const auto* entry = entryVal.AsObject();
        if (!entry) return { std::nullopt, "each entry in 'projectiles' must be an object" };
        const auto targetIt = entry->find("target");
        if (targetIt == entry->end()) return { std::nullopt, "projectile data patch requires 'target'" };
        auto target = detail::ParseFormRefValue(targetIt->second);
        if (!target) return { std::nullopt, target.error.message };

        ProjectileDataEdit edit{};
        edit.target = std::move(*target);
        auto speed = detail::ReadOptFloat(*entry, "speed");
        if (!speed) return { std::nullopt, speed.error.message };
        auto range = detail::ReadOptFloat(*entry, "range");
        if (!range) return { std::nullopt, range.error.message };
        auto grav = detail::ReadOptFloat(*entry, "gravity");
        if (!grav) return { std::nullopt, grav.error.message };
        auto col = detail::ReadOptFloat(*entry, "collisionRadius");
        if (!col) return { std::nullopt, col.error.message };
        auto force = detail::ReadOptFloat(*entry, "force");
        if (!force) return { std::nullopt, force.error.message };
        auto fade = detail::ReadOptFloat(*entry, "fadeOutTime");
        if (!fade) return { std::nullopt, fade.error.message };
        edit.speed = *speed;
        edit.range = *range;
        edit.gravity = *grav;
        edit.collisionRadius = *col;
        edit.force = *force;
        edit.fadeOutTime = *fade;
        if (const auto eIt = entry->find("explosion"); eIt != entry->end()) {
          auto ref = detail::ParseFormRefValue(eIt->second, true);
          if (!ref) return { std::nullopt, ref.error.message };
          edit.explosion = std::move(*ref);
        }
        doc.projectiles.push_back(std::move(edit));
      }
    }

    if (const auto it = obj->find("explosions"); it != obj->end()) {
      const auto* arr = it->second.AsArray();
      if (!arr) return { std::nullopt, "'explosions' must be an array" };
      for (const auto& entryVal : *arr) {
        const auto* entry = entryVal.AsObject();
        if (!entry) return { std::nullopt, "each entry in 'explosions' must be an object" };
        const auto targetIt = entry->find("target");
        if (targetIt == entry->end()) return { std::nullopt, "explosion patch requires 'target'" };
        auto target = detail::ParseFormRefValue(targetIt->second);
        if (!target) return { std::nullopt, target.error.message };

        ExplosionDataEdit edit{};
        edit.target = std::move(*target);
        auto radius = detail::ReadOptFloat(*entry, "radius");
        if (!radius) return { std::nullopt, radius.error.message };
        auto force = detail::ReadOptFloat(*entry, "force");
        if (!force) return { std::nullopt, force.error.message };
        auto damage = detail::ReadOptFloat(*entry, "damage");
        if (!damage) return { std::nullopt, damage.error.message };
        auto isRad = detail::ReadOptFloat(*entry, "imageSpaceRadius");
        if (!isRad) return { std::nullopt, isRad.error.message };
        edit.radius = *radius;
        edit.force = *force;
        edit.damage = *damage;
        edit.imageSpaceRadius = *isRad;
        doc.explosions.push_back(std::move(edit));
      }
    }

    if (auto valid = ValidatePatchDocument(doc); !valid) {
      return { std::nullopt, std::move(valid.error) };
    }
    return { std::move(doc), {} };
  }
}
