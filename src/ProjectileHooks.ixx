module;

#include "PCH.h"

export module Firebird.ProjectileHooks;
import Firebird.ProjectileModes;

export namespace Firebird::ProjectileHooks
{
  namespace detail
  {
    Flight::ProjectileModeSnapshot modes;
    bool                           installed{ false };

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

    struct CanReorient
    {
      static bool Thunk(RE::Projectile* a_this)
      {
        if (a_this && modes.FindGravityScale(a_this->GetFormID())) {
          return true;
        }
        return original(a_this);
      }

      static inline REL::Relocation<decltype(Thunk)> original;
    };
  }  // namespace detail

  inline void PublishModes(std::span<const Flight::ProjectileMode> entries) noexcept
  {
    detail::modes.Publish(entries);
  }

  inline bool Install()
  {
    if (detail::installed) {
      return true;
    }

    // Verified against CommonLibSSE-NG Projectile.h / MissileProjectile.h:
    // VR shifts Projectile virtual slots by +1 relative to SE/AE.
    const std::size_t gravityIdx = REL::Module::IsVR() ? 0xB6u : 0xB5u;
    const std::size_t reorientIdx = REL::Module::IsVR() ? 0xC4u : 0xC3u;

    REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_MissileProjectile[0] };
    detail::GetGravity::original = vtable.write_vfunc(gravityIdx, detail::GetGravity::Thunk);
    detail::CanReorient::original = vtable.write_vfunc(reorientIdx, detail::CanReorient::Thunk);

    detail::installed = true;
    logger::info(
      "Firebird: MissileProjectile read-only hooks installed (GetGravity=0x{:X}, CanReorient=0x{:X}); flight runs on the main thread",
      gravityIdx,
      reorientIdx);
    return true;
  }
}
