module;

#include "PCH.h"

export module Firebird.ProjectileHooks;
import Firebird.BirdRuntime;

export namespace Firebird::ProjectileHooks
{
  namespace detail
  {
    BirdRuntime* boundRuntime{ nullptr };
    bool         installed{ false };

    struct UpdateImpl
    {
      static void Thunk(RE::Projectile* a_this, float a_delta)
      {
        if (boundRuntime && a_this) {
          boundRuntime->OnProjectileUpdate(a_this, a_delta);
        }
        original(a_this, a_delta);
      }

      static inline REL::Relocation<decltype(Thunk)> original;
    };

    struct GetGravity
    {
      static float Thunk(RE::Projectile* a_this)
      {
        const float gravity = original(a_this);
        if (boundRuntime && a_this && boundRuntime->IsTracked(a_this)) {
          return gravity * boundRuntime->GravityScale(a_this);
        }
        return gravity;
      }

      static inline REL::Relocation<decltype(Thunk)> original;
    };

    struct CanReorient
    {
      static bool Thunk(RE::Projectile* a_this)
      {
        if (boundRuntime && a_this && boundRuntime->IsTracked(a_this)) {
          return true;
        }
        return original(a_this);
      }

      static inline REL::Relocation<decltype(Thunk)> original;
    };
  }  // namespace detail

  inline bool Install(BirdRuntime& runtime)
  {
    detail::boundRuntime = &runtime;
    if (detail::installed) {
      return true;
    }

    // Verified against CommonLibSSE-NG Projectile.h / MissileProjectile.h:
    // VR shifts Projectile virtual slots by +1 relative to SE/AE.
    const std::size_t updateIdx = REL::Module::IsVR() ? 0xACu : 0xABu;
    const std::size_t gravityIdx = REL::Module::IsVR() ? 0xB6u : 0xB5u;
    const std::size_t reorientIdx = REL::Module::IsVR() ? 0xC4u : 0xC3u;

    REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_MissileProjectile[0] };
    detail::UpdateImpl::original = vtable.write_vfunc(updateIdx, detail::UpdateImpl::Thunk);
    detail::GetGravity::original = vtable.write_vfunc(gravityIdx, detail::GetGravity::Thunk);
    detail::CanReorient::original = vtable.write_vfunc(reorientIdx, detail::CanReorient::Thunk);

    detail::installed = true;
    logger::info(
      "Firebird: MissileProjectile vtable hooks installed (UpdateImpl=0x{:X}, GetGravity=0x{:X}, CanReorient=0x{:X})",
      updateIdx,
      gravityIdx,
      reorientIdx);
    return true;
  }

  inline void Unbind() noexcept
  {
    detail::boundRuntime = nullptr;
  }
}
