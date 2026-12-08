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
    RE::Actor*         candidate,
    RE::Actor*         caster,
    Config::TargetMode mode)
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
    if (mode == Config::TargetMode::NearestHostile) {
      return IsHostileRelation(candidate, caster);
    }
    return true;
  }

  inline bool IsValidTarget(
    RE::Actor*          candidate,
    RE::Actor*          caster,
    Config::TargetMode  mode,
    const RE::NiPoint3& origin,
    float               searchRadiusSq)
  {
    return candidate && origin.GetSquaredDistance(candidate->GetPosition()) <= searchRadiusSq &&
      IsValidTarget(candidate, caster, mode);
  }

  inline bool SharesLoadedArea(const RE::TESObjectREFR& first, const RE::TESObjectREFR& second)
  {
    const auto* firstCell = first.GetParentCell();
    const auto* secondCell = second.GetParentCell();
    if (!firstCell || !secondCell) {
      return false;
    }
    if (firstCell == secondCell) {
      return true;
    }
    const auto* world = first.GetWorldspace();
    return world && world == second.GetWorldspace();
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

  template <class AcceptFn>
  inline RE::ActorHandle FindTargetFiltered(
    RE::Projectile*     projectile,
    RE::Actor*          caster,
    Config::TargetMode  mode,
    float               searchRadius,
    const Flight::Vec3& forwardDir,
    AcceptFn&&          acceptCandidate)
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
        if (IsValidTarget(combatTarget.get(), caster, mode, origin, radiusSq) &&
            acceptCandidate(*combatTarget)) {
          return combatTarget->GetHandle();
        }
      }
    }

    const Flight::Vec3 unitFwd =
      forwardDir.Normalized().value_or(Flight::DirectionFromAngles(projectile->data.angle.z, projectile->data.angle.x));

    RE::Actor* bestTarget = nullptr;
    Flight::TargetScore bestScore{};

    tes->ForEachReferenceInRange(projectile, searchRadius, [&](RE::TESObjectREFR* ref) {
      if (!ref || ref->GetFormType() != RE::FormType::ActorCharacter) {
        return RE::BSContainer::ForEachResult::kContinue;
      }
      auto* actor = ref->As<RE::Actor>();
      if (!IsValidTarget(actor, caster, mode, origin, radiusSq) || !acceptCandidate(*actor)) {
        return RE::BSContainer::ForEachResult::kContinue;
      }

      const auto actorPos = actor->GetPosition();
      const float distSq = origin.GetSquaredDistance(actorPos);
      const Flight::Vec3 delta{
        actorPos.x - origin.x,
        actorPos.y - origin.y,
        actorPos.z - origin.z
      };
      const auto toActor = delta.Normalized();
      const float forwardDot = toActor ? unitFwd.Dot(*toActor) : 1.0f;

      const bool inCombat = actor->IsInCombat();
      const bool hostileToCaster = IsHostileRelation(actor, caster);
      const auto combatTarget = actor->GetActorRuntimeData().currentCombatTarget.get();
      const bool targetingCaster =
        (combatTarget && combatTarget.get() == caster) ||
        (caster && caster->IsPlayerRef() && actor->IsAngryWithPlayer());

      const auto score = Flight::ScoreTargetCandidate(Flight::TargetCandidateInfo{
        .distance = std::sqrt(std::max(0.0f, distSq)),
        .forwardDot = forwardDot,
        .inCombat = inCombat,
        .hostileToCaster = hostileToCaster,
        .targetingCaster = targetingCaster
      });

      if (!bestTarget || score.IsBetterThan(bestScore)) {
        bestScore = score;
        bestTarget = actor;
      }
      return RE::BSContainer::ForEachResult::kContinue;
    });

    return bestTarget ? bestTarget->GetHandle() : RE::ActorHandle{};
  }

  inline RE::ActorHandle FindTarget(
    RE::Projectile*     projectile,
    RE::Actor*          caster,
    Config::TargetMode  mode,
    float               searchRadius,
    const Flight::Vec3& forwardDir = {})
  {
    return FindTargetFiltered(
      projectile,
      caster,
      mode,
      searchRadius,
      forwardDir,
      [](const RE::Actor&) noexcept { return true; });
  }

  inline RE::ActorHandle FindNearestHostile(RE::Actor& caster, std::optional<float> radius = std::nullopt)
  {
    auto* tes = RE::TES::GetSingleton();
    if (!tes) {
      return {};
    }

    const auto origin = caster.GetPosition();
    float closestDistanceSq = radius ? *radius * *radius : std::numeric_limits<float>::infinity();
    RE::Actor* closest = nullptr;
    const auto consider = [&](RE::TESObjectREFR* ref) {
      if (!ref || ref->GetFormType() != RE::FormType::ActorCharacter) {
        return RE::BSContainer::ForEachResult::kContinue;
      }

      auto* actor = ref->As<RE::Actor>();
      if (!actor) {
        return RE::BSContainer::ForEachResult::kContinue;
      }
      const float distanceSq = origin.GetSquaredDistance(actor->GetPosition());
      if (std::isfinite(distanceSq) && distanceSq <= closestDistanceSq &&
          (!closest || distanceSq < closestDistanceSq) &&
          IsValidTarget(actor, &caster, Config::TargetMode::NearestHostile) &&
          SharesLoadedArea(caster, *actor)) {
        closest = actor;
        closestDistanceSq = distanceSq;
      }
      return RE::BSContainer::ForEachResult::kContinue;
    };
    if (radius) {
      tes->ForEachReferenceInRange(&caster, *radius, consider);
    } else {
      tes->ForEachReference(consider);
    }

    return closest ? closest->GetHandle() : RE::ActorHandle{};
  }
}
