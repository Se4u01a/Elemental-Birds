module;

#include "PCH.h"

export module Firebird.GuardianRuntime;
import Firebird.Guardian;
import Firebird.ProjectileRuntime;
import Firebird.Settings;

export namespace Firebird
{
  class GuardianRuntime
  {
  public:
    void Reset()
    {
      cadences_.clear();
      scan_ = 0;
      untilScan_ = 0.0f;
    }

    void Update(float delta, const GuardianBindings& bindings, ProjectileRuntime& projectiles)
    {
      if (!std::isfinite(delta) || delta <= 0.0f ||
          std::ranges::none_of(bindings, [](const GuardianBinding& binding) {
            return binding.effect != nullptr && binding.attack != nullptr;
          })) {
        return;
      }

      untilScan_ -= delta;
      if (untilScan_ > 0.0f) {
        return;
      }
      untilScan_ = kScanInterval;
      ++scan_;

      std::vector<SpawnRequest> requests;
      if (auto* player = RE::PlayerCharacter::GetSingleton()) {
        CollectDue(*player, bindings, requests);
      }
      if (auto* processes = RE::ProcessLists::GetSingleton()) {
        processes->ForEachHighActor([&](RE::Actor* actor) {
          if (!actor->IsPlayerRef()) {
            CollectDue(*actor, bindings, requests);
          }
          return RE::BSContainer::ForEachResult::kContinue;
        });
      }
      std::erase_if(cadences_, [&](const auto& entry) { return entry.second.lastScan != scan_; });

      // Launch only after both the actor and active effect visitors have returned.
      for (const auto& request : requests) {
        if (request.bindingIndex < bindings.size()) {
          if (const auto caster = request.caster.get()) {
            projectiles.LaunchGuardian(*caster, bindings[request.bindingIndex]);
          }
        }
      }
    }

  private:
    static constexpr float kScanInterval = 0.125f;

    struct EffectClock
    {
      std::uint16_t id{};
      float         elapsed{};
    };

    class FindEffects final : public RE::MagicTarget::ForEachActiveEffectVisitor
    {
    public:
      explicit FindEffects(const GuardianBindings& bindings) :
        bindings_(bindings),
        active(bindings.size())
      {}

      RE::BSContainer::ForEachResult Accept(RE::ActiveEffect* effect) override
      {
        if (!effect || effect->flags.any(RE::ActiveEffect::Flag::kInactive, RE::ActiveEffect::Flag::kDispelled) ||
            !std::isfinite(effect->elapsedSeconds) || !(effect->elapsedSeconds < effect->duration)) {
          return RE::BSContainer::ForEachResult::kContinue;
        }
        const auto* base = effect->GetBaseObject();
        if (!base) {
          return RE::BSContainer::ForEachResult::kContinue;
        }
        for (std::size_t i = 0; i < bindings_.size(); ++i) {
          if (bindings_[i].effect == base && (!active[i] || effect->elapsedSeconds < active[i]->elapsed)) {
            active[i] = EffectClock{ effect->usUniqueID, effect->elapsedSeconds };
          }
        }
        return RE::BSContainer::ForEachResult::kContinue;
      }

      std::vector<std::optional<EffectClock>> active{};

    private:
      const GuardianBindings& bindings_;
    };

    struct CasterCadences
    {
      std::unordered_map<RE::FormID, Guardian::Cadence> effects{};
      std::uint64_t                                     lastScan{};
    };

    struct SpawnRequest
    {
      RE::ActorHandle caster{};
      std::size_t     bindingIndex{};
    };

    void CollectDue(RE::Actor& caster, const GuardianBindings& bindings, std::vector<SpawnRequest>& requests)
    {
      const auto* cell = caster.GetParentCell();
      if (!cell || !cell->IsAttached() || caster.IsDisabled() || caster.IsDeleted() || caster.IsDead()) {
        return;
      }

      auto* target = caster.GetMagicTarget();
      if (!target) {
        return;
      }
      FindEffects visitor(bindings);
      target->VisitEffects(visitor);
      if (std::ranges::none_of(visitor.active, [](const auto& effect) { return effect.has_value(); })) {
        return;
      }

      const auto handle = caster.GetHandle();
      if (!handle) {
        return;
      }
      auto& clocks = cadences_[handle.native_handle()];
      clocks.lastScan = scan_;
      for (std::size_t i = 0; i < bindings.size(); ++i) {
        const auto* eff = bindings[i].effect;
        if (!eff) {
          continue;
        }
        const RE::FormID effId = eff->GetFormID();
        if (const auto& active = visitor.active[i]) {
          auto& cadence = clocks.effects[effId];
          if (cadence.Advance(active->id, active->elapsed, bindings[i].spawnInterval)) {
            requests.push_back({ handle, i });
          }
        } else {
          clocks.effects.erase(effId);
        }
      }
    }

    std::unordered_map<std::uint32_t, CasterCadences> cadences_;
    std::uint64_t scan_{};
    float untilScan_{};
  };
}
