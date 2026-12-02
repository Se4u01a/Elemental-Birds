module;

#include "PCH.h"

export module Firebird.Targeting;
import Firebird.Config;
import Firebird.FlightMath;

export namespace Firebird::Targeting
{
  inline bool CasterMatchesFilter(const RE::Actor* caster, Config::CasterFilter filter) noexcept
  {
    switch (filter) {
      case Config::CasterFilter::Both:
        return true;
      case Config::CasterFilter::Player:
        return caster != nullptr && caster->IsPlayerRef();
      case Config::CasterFilter::NPC:
        return caster != nullptr && !caster->IsPlayerRef();
    }
    return false;
  }

  inline bool IsHostileRelation(RE::Actor* candidate, RE::Actor* caster)
  {
    if (!candidate || !caster) {
      return false;
    }

    if (caster->IsPlayerRef()) {
      if (candidate->IsPlayerTeammate() || candidate->IsCommandedActor()) {
        return false;
      }
      if (candidate->IsHostileToActor(caster)) {
        return true;
      }
      const auto combatTarget = candidate->GetActorRuntimeData().currentCombatTarget.get();
      return combatTarget && combatTarget.get() == caster;
    }

    const auto casterTarget = caster->GetActorRuntimeData().currentCombatTarget.get();
    if (casterTarget && casterTarget.get() == candidate) {
      return true;
    }
    return candidate->IsHostileToActor(caster);
  }

  inline bool IsValidTarget(
    RE::Actor*          candidate,
    RE::Actor*          caster,
    Config::TargetMode  mode,
    const RE::NiPoint3& origin,
    float               searchRadiusSq)
  {
    if (!candidate || candidate->IsDisabled() || candidate->IsDeleted() || candidate->IsDead()) {
      return false;
    }
    if (caster && candidate->GetFormID() == caster->GetFormID()) {
      return false;
    }
    if (!candidate->Get3D(false)) {
      return false;
    }
    if (origin.GetSquaredDistance(candidate->GetPosition()) > searchRadiusSq) {
      return false;
    }
    if (mode == Config::TargetMode::NearestHostile) {
      return IsHostileRelation(candidate, caster);
    }
    return true;
  }

  inline Flight::Vec3 ComputeAimPoint(RE::Actor* target)
  {
    if (!target) {
      return {};
    }

    if (auto* root = target->Get3D(false)) {
      static const RE::BSFixedString kSpineBone("NPC Spine2");
      if (auto* spine = root->GetObjectByName(kSpineBone)) {
        const auto& pos = spine->world.translate;
        if (std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z)) {
          return { pos.x, pos.y, pos.z };
        }
      }
    }

    const auto pos = target->GetPosition();
    const float rawHeight = target->GetHeight();
    const float height = rawHeight > 10.0f ? rawHeight : 120.0f;
    return { pos.x, pos.y, pos.z + height * 0.6f };
  }

  inline RE::ActorHandle FindTarget(
    RE::Projectile*    projectile,
    RE::Actor*         caster,
    Config::TargetMode mode,
    float              searchRadius)
  {
    if (!projectile || searchRadius <= 0.0f) {
      return {};
    }

    auto* tes = RE::TES::GetSingleton();
    if (!tes) {
      return {};
    }

    const auto origin = projectile->GetPosition();
    const float radiusSq = searchRadius * searchRadius;

    // Fast path for NPC casters already locked onto a valid combat target.
    if (caster && !caster->IsPlayerRef()) {
      if (const auto combatTarget = caster->GetActorRuntimeData().currentCombatTarget.get()) {
        if (IsValidTarget(combatTarget.get(), caster, mode, origin, radiusSq)) {
          return combatTarget->GetHandle();
        }
      }
    }

    RE::Actor* bestTarget = nullptr;
    float bestDistSq = radiusSq;

    tes->ForEachReferenceInRange(projectile, searchRadius, [&](RE::TESObjectREFR* ref) {
      if (!ref || ref->GetFormType() != RE::FormType::ActorCharacter) {
        return RE::BSContainer::ForEachResult::kContinue;
      }
      auto* actor = ref->As<RE::Actor>();
      if (!IsValidTarget(actor, caster, mode, origin, bestDistSq)) {
        return RE::BSContainer::ForEachResult::kContinue;
      }
      const float distSq = origin.GetSquaredDistance(actor->GetPosition());
      if (distSq < bestDistSq) {
        bestDistSq = distSq;
        bestTarget = actor;
      }
      return RE::BSContainer::ForEachResult::kContinue;
    });

    return bestTarget ? bestTarget->GetHandle() : RE::ActorHandle{};
  }
}
