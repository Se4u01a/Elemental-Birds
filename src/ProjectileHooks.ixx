module;

#include "PCH.h"

export module Firebird.ProjectileHooks;
import Firebird.ProjectileModes;

namespace Firebird::ProjectileHooks::detail
{
  Flight::ProjectileModeSnapshot modes;
  bool                           installed{ false };

  void EnsureActorCauseImpl(
    RE::TESObjectREFR& target,
    RE::TESObjectREFR* preferredSource,
    RE::Actor&         caster) noexcept
  {
    if (target.GetActorCause() != nullptr) {
      return;
    }
    if (preferredSource) {
      if (auto* sourceCause = preferredSource->GetActorCause()) {
        target.SetActorCause(sourceCause);
        return;
      }
    }
    if (auto* casterCause = caster.GetActorCause()) {
      target.SetActorCause(casterCause);
      return;
    }
    if (auto* created = RE::malloc<RE::ActorCause>()) {
      created->actor = caster.GetHandle();
      created->origin = caster.GetPosition();
      created->actorCauseID = static_cast<std::uint32_t>(-1);
      created->refCount = 0;
      target.SetActorCause(created);
      if (created->GetRefCount() == 0) {
        RE::free(created);
      }
    }
  }

  struct GetGravity
  {
    static float Thunk(RE::Projectile* a_this)
    {
      const float gravity = original(a_this);
      const auto scale = a_this ? modes.FindGravityScale(a_this->GetFormID()) : std::nullopt;
      return scale ? gravity * *scale : gravity;
    }

    static inline REL::Relocation<decltype(Thunk)> original;
  };

  struct HandleHits
  {
    static bool Thunk(RE::Projectile* a_this, RE::hkpCollidable* a_collidable)
    {
      if (a_this) {
        if (const auto mode = modes.FindMode(a_this->GetFormID())) {
          if (mode->ignoreCollisions) {
            // Verified in SkyrimSE.exe (0x7525E5): returning true tells Projectile::UpdateImpl
            // that no killing impact occurred, so the missile continues flying uninterrupted.
            return true;
          }
        } else if (const auto* base = a_this->GetProjectileBase()) {
          // P2-01: Pre-tracking grace window so newly launched missiles with ignoreCollisionUntilImpact
          // or perch mode cannot detonate on frame 0 before FrameUpdate tracks them and publishes modes.
          const auto& rt = a_this->GetProjectileRuntimeData();
          if (std::isfinite(rt.livingTime) && rt.livingTime < 0.25f) {
            const auto shooterRef = rt.shooter.get();
            const bool shooterIsPlayer = shooterRef && shooterRef->IsPlayerRef();
            if (modes.ShouldIgnoreInitialCollision(base->GetFormID(), shooterIsPlayer)) {
              return true;
            }
          }
        }
      }
      return original(a_this, a_collidable);
    }

    static inline REL::Relocation<decltype(Thunk)> original;
  };

  struct CanReorient
  {
    static bool Thunk(RE::Projectile* a_this)
    {
      if (a_this && modes.FindMode(a_this->GetFormID())) {
        return true;
      }
      return original(a_this);
    }

    static inline REL::Relocation<decltype(Thunk)> original;
  };

  struct HazardInitialize
  {
    static void Thunk(RE::Hazard* a_this)
    {
      original(a_this);
      if (a_this && !a_this->GetActorCause()) {
        if (const auto owner = a_this->GetHazardRuntimeData().ownerActor.get()) {
          EnsureActorCauseImpl(*a_this, nullptr, *owner);
        }
      }
    }

    static inline REL::Relocation<decltype(Thunk)> original;
  };
}  // namespace Firebird::ProjectileHooks::detail

export namespace Firebird::ProjectileHooks
{
  void PublishModes(std::span<const Flight::ProjectileMode> entries) noexcept
  {
    detail::modes.Publish(entries);
  }

  void PublishInitialSuppress(std::span<const Flight::InitialSuppressRule> rules) noexcept
  {
    detail::modes.PublishInitialSuppress(rules);
  }

  void EnsureActorCause(
    RE::TESObjectREFR& target,
    RE::TESObjectREFR* preferredSource,
    RE::Actor&         caster) noexcept
  {
    detail::EnsureActorCauseImpl(target, preferredSource, caster);
  }

  bool Install()
  {
    if (detail::installed) {
      return true;
    }

    // Verified against CommonLibSSE-NG Projectile.h / MissileProjectile.h / Hazard.cpp
    // and SkyrimSE.exe 1.5.97 vtables: VR shifts virtual slots past 0x85 by +1 relative to SE/AE.
    const std::size_t gravityIdx = REL::Module::IsVR() ? 0xB6u : 0xB5u;
    const std::size_t handleHitsIdx = REL::Module::IsVR() ? 0xBFu : 0xBEu;
    const std::size_t reorientIdx = REL::Module::IsVR() ? 0xC4u : 0xC3u;
    const std::size_t hazardInitIdx = REL::Module::IsVR() ? 0xA3u : 0xA2u;

    REL::Relocation<std::uintptr_t> missileVtable{ RE::VTABLE_MissileProjectile[0] };
    detail::GetGravity::original = missileVtable.write_vfunc(gravityIdx, detail::GetGravity::Thunk);
    detail::HandleHits::original = missileVtable.write_vfunc(handleHitsIdx, detail::HandleHits::Thunk);
    detail::CanReorient::original = missileVtable.write_vfunc(reorientIdx, detail::CanReorient::Thunk);

    REL::Relocation<std::uintptr_t> hazardVtable{ RE::VTABLE_Hazard[0] };
    detail::HazardInitialize::original = hazardVtable.write_vfunc(hazardInitIdx, detail::HazardInitialize::Thunk);

    detail::installed = true;
    logger::info(
      "Firebird: MissileProjectile/Hazard hooks installed (GetGravity=0x{:X}, HandleHits=0x{:X}, CanReorient=0x{:X}, HazardInit=0x{:X})",
      gravityIdx,
      handleHitsIdx,
      reorientIdx,
      hazardInitIdx);
    return true;
  }
}
