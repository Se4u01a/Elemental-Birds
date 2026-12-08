module;

#include "PCH.h"
#include "Firebird/FirebirdAPI.h"

export module Firebird.PapyrusApi;
import Firebird.PluginApi;

export namespace Firebird::PapyrusApi
{
  namespace detail
  {
    constexpr std::string_view kScriptName = "FirebirdAPI";

    inline bool QueueMainThread(std::function<void(const FirebirdApiV1*)> task)
    {
      auto* tasks = SKSE::GetTaskInterface();
      if (!tasks) {
        return false;
      }
      const std::uint64_t generation = PluginApi::SessionGeneration();
      tasks->AddTask([fn = std::move(task), generation]() {
        if (PluginApi::SessionGeneration() != generation) {
          return;
        }
        const auto* api = PluginApi::GetTable();
        if (api) {
          fn(api);
        }
      });
      return true;
    }

    inline std::int32_t GetApiVersion(RE::StaticFunctionTag*)
    {
      return static_cast<std::int32_t>(FIREBIRD_API_VERSION);
    }

    inline std::int32_t GetActiveBirdCount(RE::StaticFunctionTag*)
    {
      const auto* api = PluginApi::GetTable();
      return api ? static_cast<std::int32_t>(api->GetActiveBirdCount()) : 0;
    }

    inline std::int32_t GetBirdLimit(RE::StaticFunctionTag*)
    {
      const auto* api = PluginApi::GetTable();
      return api ? static_cast<std::int32_t>(api->GetBirdLimit()) : 0;
    }

    inline bool HasProfile(RE::StaticFunctionTag*, RE::BGSProjectile* proj)
    {
      const auto* api = PluginApi::GetTable();
      return api && proj && api->HasProfile(proj->GetFormID()) != 0;
    }

    inline bool RegisterProfileJson(RE::StaticFunctionTag*, RE::BGSProjectile* proj, std::string json)
    {
      if (!proj || json.empty()) {
        return false;
      }
      const RE::FormID id = proj->GetFormID();
      return QueueMainThread([id, payload = std::move(json)](const FirebirdApiV1* api) {
        char err[256]{};
        const auto res = api->RegisterProfileJson(id, payload.c_str(), err, sizeof(err));
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus RegisterProfileJson({:08X}) failed ({}): {}", id, static_cast<int>(res), err);
        }
      });
    }

    inline bool PatchProfileJson(RE::StaticFunctionTag*, RE::BGSProjectile* proj, std::string json)
    {
      if (!proj || json.empty()) {
        return false;
      }
      const RE::FormID id = proj->GetFormID();
      return QueueMainThread([id, payload = std::move(json)](const FirebirdApiV1* api) {
        char err[256]{};
        const auto res = api->PatchProfileJson(id, payload.c_str(), err, sizeof(err));
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus PatchProfileJson({:08X}) failed ({}): {}", id, static_cast<int>(res), err);
        }
      });
    }

    inline bool UnregisterProfile(RE::StaticFunctionTag*, RE::BGSProjectile* proj)
    {
      if (!proj) {
        return false;
      }
      const RE::FormID id = proj->GetFormID();
      return QueueMainThread([id](const FirebirdApiV1* api) {
        (void)api->UnregisterProfile(id);
      });
    }

    inline bool RegisterGuardian(
      RE::StaticFunctionTag*,
      RE::EffectSetting* enhancementEffect,
      RE::SpellItem*     attackSpell,
      RE::SpellItem*     enhancementSpell,
      RE::BGSProjectile* guardianProjectile,
      RE::TESGlobal*     quotaGlobal,
      float              spawnInterval,
      float              enemyRadius)
    {
      if (!enhancementEffect || !attackSpell) {
        return false;
      }
      FirebirdGuardianDesc desc{};
      desc.structSize = sizeof(FirebirdGuardianDesc);
      desc.enhancementEffectId = enhancementEffect->GetFormID();
      desc.attackSpellId = attackSpell->GetFormID();
      desc.enhancementSpellId = enhancementSpell ? enhancementSpell->GetFormID() : 0u;
      desc.guardianProjectileId = guardianProjectile ? guardianProjectile->GetFormID() : 0u;
      desc.quotaGlobalId = quotaGlobal ? quotaGlobal->GetFormID() : 0u;
      desc.spawnIntervalSec = spawnInterval;
      desc.enemyRadius = enemyRadius;
      return QueueMainThread([desc](const FirebirdApiV1* api) {
        const auto res = api->RegisterGuardian(&desc);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus RegisterGuardian({:08X}) failed ({})",
            desc.enhancementEffectId, static_cast<int>(res));
        }
      });
    }

    inline bool UnregisterGuardian(RE::StaticFunctionTag*, RE::EffectSetting* enhancementEffect)
    {
      if (!enhancementEffect) {
        return false;
      }
      const RE::FormID id = enhancementEffect->GetFormID();
      return QueueMainThread([id](const FirebirdApiV1* api) {
        (void)api->UnregisterGuardian(id);
      });
    }

    inline bool ApplyPatchJson(RE::StaticFunctionTag*, std::string patchJson)
    {
      if (patchJson.empty()) {
        return false;
      }
      return QueueMainThread([payload = std::move(patchJson)](const FirebirdApiV1* api) {
        char err[256]{};
        const auto res = api->ApplyPatchJson(payload.c_str(), err, sizeof(err));
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus ApplyPatchJson failed ({}): {}", static_cast<int>(res), err);
        }
      });
    }

    inline bool SetSpellEffect(
      RE::StaticFunctionTag*,
      RE::SpellItem* spell,
      std::int32_t   effectIndex,
      float          magnitude,
      std::int32_t   area,
      std::int32_t   duration)
    {
      if (!spell || effectIndex < 0) {
        return false;
      }
      const RE::FormID spellId = spell->GetFormID();
      const auto index = static_cast<std::uint32_t>(effectIndex);
      FirebirdEffectValues vals{};
      vals.structSize = sizeof(FirebirdEffectValues);
      vals.flags = FirebirdEffectValue_Magnitude;
      vals.magnitude = magnitude;
      if (area >= 0) {
        vals.flags |= FirebirdEffectValue_Area;
        vals.area = static_cast<std::uint32_t>(area);
      }
      if (duration >= 0) {
        vals.flags |= FirebirdEffectValue_Duration;
        vals.duration = static_cast<std::uint32_t>(duration);
      }
      return QueueMainThread([spellId, index, vals](const FirebirdApiV1* api) {
        const auto res = api->SetSpellEffect(spellId, index, &vals);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus SetSpellEffect({:08X}[{}]) failed ({})",
            spellId, index, static_cast<int>(res));
        }
      });
    }

    inline bool AddSpellEffect(
      RE::StaticFunctionTag*,
      RE::SpellItem*     spell,
      RE::EffectSetting* effect,
      float              magnitude,
      std::int32_t       area,
      std::int32_t       duration)
    {
      if (!spell || !effect || area < 0 || duration < 0) {
        return false;
      }
      const RE::FormID spellId = spell->GetFormID();
      const RE::FormID mgefId = effect->GetFormID();
      FirebirdEffectValues vals{};
      vals.structSize = sizeof(FirebirdEffectValues);
      vals.flags = FirebirdEffectValue_Magnitude | FirebirdEffectValue_Area | FirebirdEffectValue_Duration;
      vals.magnitude = magnitude;
      vals.area = static_cast<std::uint32_t>(area);
      vals.duration = static_cast<std::uint32_t>(duration);
      return QueueMainThread([spellId, mgefId, vals](const FirebirdApiV1* api) {
        const auto res = api->AddSpellEffect(spellId, mgefId, &vals, nullptr);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus AddSpellEffect({:08X} + {:08X}) failed ({})",
            spellId, mgefId, static_cast<int>(res));
        }
      });
    }

    inline bool RemoveSpellEffect(RE::StaticFunctionTag*, RE::SpellItem* spell, std::int32_t effectIndex)
    {
      if (!spell || effectIndex < 0) {
        return false;
      }
      const RE::FormID spellId = spell->GetFormID();
      const auto index = static_cast<std::uint32_t>(effectIndex);
      return QueueMainThread([spellId, index](const FirebirdApiV1* api) {
        const auto res = api->RemoveSpellEffect(spellId, index);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus RemoveSpellEffect({:08X}[{}]) failed ({})",
            spellId, index, static_cast<int>(res));
        }
      });
    }

    inline bool SetSpellCostOverride(RE::StaticFunctionTag*, RE::SpellItem* spell, std::int32_t cost)
    {
      if (!spell || cost < 0) {
        return false;
      }
      FirebirdSpellEdit edit{};
      edit.structSize = sizeof(FirebirdSpellEdit);
      edit.spellFormId = spell->GetFormID();
      edit.flags = FirebirdSpellEdit_CostOverride;
      edit.costOverride = cost;
      return QueueMainThread([edit](const FirebirdApiV1* api) {
        const auto res = api->EditSpell(&edit);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus SetSpellCostOverride({:08X}) failed ({})",
            edit.spellFormId, static_cast<int>(res));
        }
      });
    }

    inline bool SetMagicEffectProjectile(RE::StaticFunctionTag*, RE::EffectSetting* effect, RE::BGSProjectile* proj)
    {
      if (!effect) {
        return false;
      }
      FirebirdMgefEdit edit{};
      edit.structSize = sizeof(FirebirdMgefEdit);
      edit.mgefFormId = effect->GetFormID();
      edit.flags = FirebirdMgefEdit_Projectile;
      edit.projectileFormId = proj ? proj->GetFormID() : 0u;
      return QueueMainThread([edit](const FirebirdApiV1* api) {
        const auto res = api->EditMagicEffect(&edit);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus SetMagicEffectProjectile({:08X}) failed ({})",
            edit.mgefFormId, static_cast<int>(res));
        }
      });
    }

    inline bool SetProjectileSpeed(RE::StaticFunctionTag*, RE::BGSProjectile* proj, float speed)
    {
      if (!proj) {
        return false;
      }
      FirebirdProjDataEdit edit{};
      edit.structSize = sizeof(FirebirdProjDataEdit);
      edit.projFormId = proj->GetFormID();
      edit.flags = FirebirdProjEdit_Speed;
      edit.speed = speed;
      return QueueMainThread([edit](const FirebirdApiV1* api) {
        const auto res = api->EditProjectileData(&edit);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus SetProjectileSpeed({:08X}) failed ({})",
            edit.projFormId, static_cast<int>(res));
        }
      });
    }

    inline bool SetExplosionRadius(RE::StaticFunctionTag*, RE::BGSExplosion* expl, float radius, float damage)
    {
      if (!expl) {
        return false;
      }
      FirebirdExplDataEdit edit{};
      edit.structSize = sizeof(FirebirdExplDataEdit);
      edit.explFormId = expl->GetFormID();
      edit.flags = FirebirdExplEdit_Radius;
      edit.radius = radius;
      if (damage >= 0.0f) {
        edit.flags |= FirebirdExplEdit_Damage;
        edit.damage = damage;
      }
      return QueueMainThread([edit](const FirebirdApiV1* api) {
        const auto res = api->EditExplosionData(&edit);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus SetExplosionRadius({:08X}) failed ({})",
            edit.explFormId, static_cast<int>(res));
        }
      });
    }

    inline bool ResetSpell(RE::StaticFunctionTag*, RE::SpellItem* spell)
    {
      if (!spell) {
        return false;
      }
      const RE::FormID id = spell->GetFormID();
      return QueueMainThread([id](const FirebirdApiV1* api) {
        (void)api->ResetSpell(id);
      });
    }

    inline bool ResetAllEdits(RE::StaticFunctionTag*)
    {
      return QueueMainThread([](const FirebirdApiV1* api) {
        (void)api->ResetAllEdits();
      });
    }

    inline bool LaunchGuidedSpell(
      RE::StaticFunctionTag*,
      RE::Actor*     caster,
      RE::SpellItem* spell,
      RE::Actor*     forcedTarget,
      float          turnRateDegPerSec,
      float          speed,
      std::int32_t   flightMode)
    {
      if (!caster || !spell) {
        return false;
      }
      FirebirdLaunchRequest req{};
      req.structSize = sizeof(FirebirdLaunchRequest);
      req.casterFormId = caster->GetFormID();
      req.spellFormId = spell->GetFormID();
      req.forcedTargetFormId = forcedTarget ? forcedTarget->GetFormID() : 0u;
      if (turnRateDegPerSec > 0.0f) {
        req.flags |= FirebirdLaunch_TurnRate;
        req.overrideTurnRateDegPerSec = turnRateDegPerSec;
      }
      if (speed >= 0.0f) {
        req.flags |= FirebirdLaunch_Speed;
        req.overrideSpeed = speed;
      }
      if (flightMode >= 0) {
        req.flags |= FirebirdLaunch_FlightMode;
        req.overrideFlightMode = static_cast<std::uint32_t>(flightMode);
      }
      return QueueMainThread([req](const FirebirdApiV1* api) {
        std::uint32_t handle = 0;
        const auto res = api->LaunchGuidedSpell(&req, &handle);
        if (res != FirebirdResult_Ok) {
          logger::warn("Firebird Papyrus LaunchGuidedSpell(spell={:08X}) failed ({})",
            req.spellFormId, static_cast<int>(res));
        }
      });
    }

    inline bool ReloadAll(RE::StaticFunctionTag*)
    {
      return QueueMainThread([](const FirebirdApiV1* api) {
        (void)api->ReloadAll();
      });
    }

    inline bool RegisterAll(RE::BSScript::IVirtualMachine* vm)
    {
      if (!vm) {
        return false;
      }
      vm->RegisterFunction("GetApiVersion", kScriptName, &GetApiVersion);
      vm->RegisterFunction("GetActiveBirdCount", kScriptName, &GetActiveBirdCount);
      vm->RegisterFunction("GetBirdLimit", kScriptName, &GetBirdLimit);
      vm->RegisterFunction("HasProfile", kScriptName, &HasProfile);
      vm->RegisterFunction("RegisterProfileJson", kScriptName, &RegisterProfileJson);
      vm->RegisterFunction("PatchProfileJson", kScriptName, &PatchProfileJson);
      vm->RegisterFunction("UnregisterProfile", kScriptName, &UnregisterProfile);
      vm->RegisterFunction("RegisterGuardian", kScriptName, &RegisterGuardian);
      vm->RegisterFunction("UnregisterGuardian", kScriptName, &UnregisterGuardian);
      vm->RegisterFunction("ApplyPatchJson", kScriptName, &ApplyPatchJson);
      vm->RegisterFunction("SetSpellEffect", kScriptName, &SetSpellEffect);
      vm->RegisterFunction("AddSpellEffect", kScriptName, &AddSpellEffect);
      vm->RegisterFunction("RemoveSpellEffect", kScriptName, &RemoveSpellEffect);
      vm->RegisterFunction("SetSpellCostOverride", kScriptName, &SetSpellCostOverride);
      vm->RegisterFunction("SetMagicEffectProjectile", kScriptName, &SetMagicEffectProjectile);
      vm->RegisterFunction("SetProjectileSpeed", kScriptName, &SetProjectileSpeed);
      vm->RegisterFunction("SetExplosionRadius", kScriptName, &SetExplosionRadius);
      vm->RegisterFunction("ResetSpell", kScriptName, &ResetSpell);
      vm->RegisterFunction("ResetAllEdits", kScriptName, &ResetAllEdits);
      vm->RegisterFunction("LaunchGuidedSpell", kScriptName, &LaunchGuidedSpell);
      vm->RegisterFunction("ReloadAll", kScriptName, &ReloadAll);
      logger::info("Firebird: registered Papyrus native API on script '{}'", kScriptName);
      return true;
    }
  }  // namespace detail

  inline bool Register()
  {
    const auto* papyrus = SKSE::GetPapyrusInterface();
    if (!papyrus) {
      logger::warn("Firebird: SKSE Papyrus interface unavailable");
      return false;
    }
    return papyrus->Register(&detail::RegisterAll);
  }
}
