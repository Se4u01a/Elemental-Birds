module;

#include "PCH.h"
#include "Firebird/FirebirdAPI.h"
#include <Windows.h>
#include <atomic>
#include <cstring>
#include <functional>

export module Firebird.PluginApi;
import Firebird.FlightMath;
import Firebird.ProjectileRuntime;
import Firebird.Settings;
import Firebird.SpellEditor;
import Firebird.SpellPatch;

export namespace Firebird::PluginApi
{
  namespace detail
  {
    struct Host
    {
      SettingsStore*        settings{};
      SpellEditor*          spellEditor{};
      ProjectileRuntime*    projectiles{};
      std::function<void()> reloadAll{};
      std::atomic<DWORD>    mainThreadId{ 0 };
      std::atomic<bool>     ready{ false };
    };

    inline Host g_host{};

    inline void WriteError(char* buf, std::size_t bufSize, std::string_view message) noexcept
    {
      if (!buf || bufSize == 0) {
        return;
      }
      const std::size_t n = std::min(bufSize - 1, message.size());
      if (n > 0) {
        std::memcpy(buf, message.data(), n);
      }
      buf[n] = '\0';
    }

    inline FirebirdResult CheckMainThreadAndReady(char* errBuf = nullptr, std::size_t errBufSize = 0) noexcept
    {
      if (!g_host.ready.load(std::memory_order_acquire) || !g_host.settings || !g_host.spellEditor || !g_host.projectiles) {
        WriteError(errBuf, errBufSize, "Firebird is not ready yet (wait for kDataLoaded)");
        return FirebirdResult_NotReady;
      }
      const DWORD mainTid = g_host.mainThreadId.load(std::memory_order_acquire);
      if (mainTid != 0 && ::GetCurrentThreadId() != mainTid) {
        WriteError(errBuf, errBufSize, "API call requires the main game thread (use SKSE::GetTaskInterface()->AddTask)");
        return FirebirdResult_WrongThread;
      }
      return FirebirdResult_Ok;
    }

    inline FirebirdResult MapEditorStatus(const SpellEditor::Result& res, char* errBuf = nullptr, std::size_t errBufSize = 0) noexcept
    {
      if (res.Ok()) {
        return FirebirdResult_Ok;
      }
      WriteError(errBuf, errBufSize, res.error);
      switch (res.status) {
        case SpellEditor::Status::FormNotFound:
          return FirebirdResult_FormNotFound;
        case SpellEditor::Status::ValidationFailed:
          return FirebirdResult_ValidationFailed;
        case SpellEditor::Status::OutOfRange:
          return FirebirdResult_InvalidArgument;
        default:
          return FirebirdResult_InvalidArgument;
      }
    }

    inline FirebirdResult RegisterProfileJson(
      std::uint32_t projFormId, const char* profileJsonUtf8, char* errBuf, std::size_t errBufSize)
    {
      if (const auto r = CheckMainThreadAndReady(errBuf, errBufSize); r != FirebirdResult_Ok) {
        return r;
      }
      if (projFormId == 0 || !profileJsonUtf8) {
        WriteError(errBuf, errBufSize, "projFormId and profileJsonUtf8 are required");
        return FirebirdResult_InvalidArgument;
      }
      const auto res = g_host.settings->RegisterRuntimeProfileJson(projFormId, profileJsonUtf8);
      if (!res.ok) {
        WriteError(errBuf, errBufSize, res.error);
        return res.formNotFound ? FirebirdResult_FormNotFound : FirebirdResult_ValidationFailed;
      }
      return FirebirdResult_Ok;
    }

    inline FirebirdResult PatchProfileJson(
      std::uint32_t projFormId, const char* patchJsonUtf8, char* errBuf, std::size_t errBufSize)
    {
      if (const auto r = CheckMainThreadAndReady(errBuf, errBufSize); r != FirebirdResult_Ok) {
        return r;
      }
      if (projFormId == 0 || !patchJsonUtf8) {
        WriteError(errBuf, errBufSize, "projFormId and patchJsonUtf8 are required");
        return FirebirdResult_InvalidArgument;
      }
      const auto res = g_host.settings->PatchRuntimeProfileJson(projFormId, patchJsonUtf8);
      if (!res.ok) {
        WriteError(errBuf, errBufSize, res.error);
        return res.formNotFound ? FirebirdResult_NotFound : FirebirdResult_ValidationFailed;
      }
      return FirebirdResult_Ok;
    }

    inline FirebirdResult UnregisterProfile(std::uint32_t projFormId)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (projFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      return g_host.settings->UnregisterRuntimeProfile(projFormId) ? FirebirdResult_Ok : FirebirdResult_NotFound;
    }

    inline std::int32_t HasProfile(std::uint32_t projFormId)
    {
      if (!g_host.ready.load(std::memory_order_acquire) || !g_host.settings || projFormId == 0) {
        return 0;
      }
      return g_host.settings->HasProfile(projFormId) ? 1 : 0;
    }

    inline FirebirdResult ExportProfileJson(
      std::uint32_t projFormId, char* outBuf, std::size_t outBufSize, std::size_t* outWritten)
    {
      if (!g_host.ready.load(std::memory_order_acquire) || !g_host.settings) {
        return FirebirdResult_NotReady;
      }
      if (projFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      const auto json = g_host.settings->ExportProfileJson(projFormId);
      if (!json) {
        return FirebirdResult_NotFound;
      }
      const std::size_t needed = json->size() + 1;
      if (outWritten) {
        *outWritten = json->size();
      }
      if (!outBuf || outBufSize < needed) {
        return FirebirdResult_BufferTooSmall;
      }
      std::memcpy(outBuf, json->data(), json->size());
      outBuf[json->size()] = '\0';
      return FirebirdResult_Ok;
    }

    inline FirebirdResult RegisterGuardian(const FirebirdGuardianDesc* desc)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (!desc || desc->structSize < sizeof(FirebirdGuardianDesc) ||
          desc->enhancementEffectId == 0 || desc->attackSpellId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      const auto res = g_host.settings->RegisterRuntimeGuardian(
        desc->enhancementEffectId,
        desc->attackSpellId,
        desc->enhancementSpellId,
        desc->guardianProjectileId,
        desc->quotaGlobalId,
        desc->spawnIntervalSec,
        desc->enemyRadius);
      if (!res.ok) {
        return res.formNotFound ? FirebirdResult_FormNotFound : FirebirdResult_ValidationFailed;
      }
      return FirebirdResult_Ok;
    }

    inline FirebirdResult UnregisterGuardian(std::uint32_t enhancementEffectId)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (enhancementEffectId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      return g_host.settings->UnregisterRuntimeGuardian(enhancementEffectId)
        ? FirebirdResult_Ok
        : FirebirdResult_NotFound;
    }

    inline FirebirdResult ApplyPatchJson(const char* patchJsonUtf8, char* errBuf, std::size_t errBufSize)
    {
      if (const auto r = CheckMainThreadAndReady(errBuf, errBufSize); r != FirebirdResult_Ok) {
        return r;
      }
      if (!patchJsonUtf8) {
        WriteError(errBuf, errBufSize, "patchJsonUtf8 is null");
        return FirebirdResult_InvalidArgument;
      }
      const auto res = g_host.spellEditor->ApplyPatchJson(patchJsonUtf8);
      if (res.Ok()) {
        g_host.settings->RefreshSpellCatalog();
      }
      return MapEditorStatus(res, errBuf, errBufSize);
    }

    inline FirebirdResult EditSpell(const FirebirdSpellEdit* edit)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (!edit || edit->structSize < sizeof(FirebirdSpellEdit) || edit->spellFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      Patch::SpellEdit patch{};
      patch.target = Patch::FormRef{ {}, edit->spellFormId };
      if ((edit->flags & FirebirdSpellEdit_CostOverride) != 0) patch.costOverride = edit->costOverride;
      if ((edit->flags & FirebirdSpellEdit_ChargeTime) != 0) patch.chargeTime = edit->chargeTime;
      if ((edit->flags & FirebirdSpellEdit_CastDuration) != 0) patch.castDuration = edit->castDuration;
      if ((edit->flags & FirebirdSpellEdit_Range) != 0) patch.range = edit->range;
      if ((edit->flags & FirebirdSpellEdit_IgnoreResistance) != 0) patch.ignoreResistance = edit->ignoreResistance != 0;
      if ((edit->flags & FirebirdSpellEdit_NoAbsorb) != 0) patch.noAbsorb = edit->noAbsorb != 0;
      if ((edit->flags & FirebirdSpellEdit_NoDualCastMods) != 0) patch.noDualCastMods = edit->noDualCastMods != 0;
      return MapEditorStatus(g_host.spellEditor->ApplySpellEdit(patch));
    }

    inline FirebirdResult SetSpellEffect(
      std::uint32_t spellFormId, std::uint32_t effectIndex, const FirebirdEffectValues* values)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (spellFormId == 0 || !values || values->structSize < sizeof(FirebirdEffectValues)) {
        return FirebirdResult_InvalidArgument;
      }
      std::optional<float> mag;
      std::optional<std::uint32_t> area;
      std::optional<std::uint32_t> dur;
      std::optional<float> cost;
      if ((values->flags & FirebirdEffectValue_Magnitude) != 0) mag = values->magnitude;
      if ((values->flags & FirebirdEffectValue_Area) != 0) area = values->area;
      if ((values->flags & FirebirdEffectValue_Duration) != 0) dur = values->duration;
      if ((values->flags & FirebirdEffectValue_Cost) != 0) cost = values->cost;
      return MapEditorStatus(g_host.spellEditor->SetSpellEffect(spellFormId, effectIndex, mag, area, dur, cost));
    }

    inline FirebirdResult AddSpellEffect(
      std::uint32_t               spellFormId,
      std::uint32_t               mgefFormId,
      const FirebirdEffectValues* values,
      std::uint32_t*              outIndex)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (spellFormId == 0 || mgefFormId == 0 || !values || values->structSize < sizeof(FirebirdEffectValues)) {
        return FirebirdResult_InvalidArgument;
      }
      const float mag = (values->flags & FirebirdEffectValue_Magnitude) != 0 ? values->magnitude : 0.0f;
      const std::uint32_t area = (values->flags & FirebirdEffectValue_Area) != 0 ? values->area : 0u;
      const std::uint32_t dur = (values->flags & FirebirdEffectValue_Duration) != 0 ? values->duration : 0u;
      const float cost = (values->flags & FirebirdEffectValue_Cost) != 0 ? values->cost : 0.0f;
      const auto res = g_host.spellEditor->AddSpellEffect(spellFormId, mgefFormId, mag, area, dur, cost, outIndex);
      if (res.Ok()) {
        g_host.settings->RefreshSpellCatalog();
      }
      return MapEditorStatus(res);
    }

    inline FirebirdResult RemoveSpellEffect(std::uint32_t spellFormId, std::uint32_t effectIndex)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (spellFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      const auto res = g_host.spellEditor->RemoveSpellEffect(spellFormId, effectIndex);
      if (res.Ok()) {
        g_host.settings->RefreshSpellCatalog();
      }
      return MapEditorStatus(res);
    }

    inline FirebirdResult EditMagicEffect(const FirebirdMgefEdit* edit)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (!edit || edit->structSize < sizeof(FirebirdMgefEdit) || edit->mgefFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      Patch::MagicEffectEdit patch{};
      patch.target = Patch::FormRef{ {}, edit->mgefFormId };
      if ((edit->flags & FirebirdMgefEdit_BaseCost) != 0) patch.baseCost = edit->baseCost;
      if ((edit->flags & FirebirdMgefEdit_TaperWeight) != 0) patch.taperWeight = edit->taperWeight;
      if ((edit->flags & FirebirdMgefEdit_TaperCurve) != 0) patch.taperCurve = edit->taperCurve;
      if ((edit->flags & FirebirdMgefEdit_TaperDuration) != 0) patch.taperDuration = edit->taperDuration;
      if ((edit->flags & FirebirdMgefEdit_SecondAVWeight) != 0) patch.secondAVWeight = edit->secondAVWeight;
      if ((edit->flags & FirebirdMgefEdit_Projectile) != 0) patch.projectileBase = Patch::FormRef{ {}, edit->projectileFormId };
      if ((edit->flags & FirebirdMgefEdit_Explosion) != 0) patch.explosion = Patch::FormRef{ {}, edit->explosionFormId };
      const auto res = g_host.spellEditor->ApplyMagicEffectEdit(patch);
      if (res.Ok() && (edit->flags & FirebirdMgefEdit_Projectile) != 0) {
        g_host.settings->RefreshSpellCatalog();
      }
      return MapEditorStatus(res);
    }

    inline FirebirdResult EditProjectileData(const FirebirdProjDataEdit* edit)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (!edit || edit->structSize < sizeof(FirebirdProjDataEdit) || edit->projFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      Patch::ProjectileDataEdit patch{};
      patch.target = Patch::FormRef{ {}, edit->projFormId };
      if ((edit->flags & FirebirdProjEdit_Speed) != 0) patch.speed = edit->speed;
      if ((edit->flags & FirebirdProjEdit_Range) != 0) patch.range = edit->range;
      if ((edit->flags & FirebirdProjEdit_Gravity) != 0) patch.gravity = edit->gravity;
      if ((edit->flags & FirebirdProjEdit_CollisionRadius) != 0) patch.collisionRadius = edit->collisionRadius;
      if ((edit->flags & FirebirdProjEdit_Force) != 0) patch.force = edit->force;
      if ((edit->flags & FirebirdProjEdit_FadeOutTime) != 0) patch.fadeOutTime = edit->fadeOutTime;
      if ((edit->flags & FirebirdProjEdit_Explosion) != 0) patch.explosion = Patch::FormRef{ {}, edit->explosionFormId };
      return MapEditorStatus(g_host.spellEditor->ApplyProjectileDataEdit(patch));
    }

    inline FirebirdResult EditExplosionData(const FirebirdExplDataEdit* edit)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (!edit || edit->structSize < sizeof(FirebirdExplDataEdit) || edit->explFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      Patch::ExplosionDataEdit patch{};
      patch.target = Patch::FormRef{ {}, edit->explFormId };
      if ((edit->flags & FirebirdExplEdit_Radius) != 0) patch.radius = edit->radius;
      if ((edit->flags & FirebirdExplEdit_Force) != 0) patch.force = edit->force;
      if ((edit->flags & FirebirdExplEdit_Damage) != 0) patch.damage = edit->damage;
      if ((edit->flags & FirebirdExplEdit_ImageSpaceRadius) != 0) patch.imageSpaceRadius = edit->imageSpaceRadius;
      return MapEditorStatus(g_host.spellEditor->ApplyExplosionDataEdit(patch));
    }

    inline FirebirdResult ResetSpell(std::uint32_t spellFormId)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (spellFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }
      if (!g_host.spellEditor->ResetSpell(spellFormId)) {
        return FirebirdResult_NotFound;
      }
      g_host.settings->RefreshSpellCatalog();
      return FirebirdResult_Ok;
    }

    inline FirebirdResult ResetAllEdits()
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      g_host.spellEditor->ResetAll();
      g_host.settings->RefreshSpellCatalog();
      return FirebirdResult_Ok;
    }

    inline FirebirdResult LaunchGuidedSpell(const FirebirdLaunchRequest* req, std::uint32_t* outProjRefHandle)
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (!req || req->structSize < sizeof(FirebirdLaunchRequest) ||
          req->casterFormId == 0 || req->spellFormId == 0) {
        return FirebirdResult_InvalidArgument;
      }

      auto* caster = RE::TESForm::LookupByID<RE::Actor>(req->casterFormId);
      auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(req->spellFormId);
      if (!caster || !spell || spell->IsDeleted()) {
        return FirebirdResult_FormNotFound;
      }

      GuidedLaunchOptions opts{};
      if (req->forcedTargetFormId != 0) {
        opts.forcedTarget = RE::TESForm::LookupByID<RE::Actor>(req->forcedTargetFormId);
        if (!opts.forcedTarget) {
          return FirebirdResult_FormNotFound;
        }
      }
      if ((req->flags & FirebirdLaunch_Origin) != 0) {
        opts.origin = RE::NiPoint3{ req->originX, req->originY, req->originZ };
      }
      if ((req->flags & FirebirdLaunch_Angles) != 0) {
        opts.angles = RE::Projectile::ProjectileRot{ req->pitchRad, req->yawRad };
      }
      if ((req->flags & FirebirdLaunch_TurnRate) != 0) {
        if (!std::isfinite(req->overrideTurnRateDegPerSec) ||
            req->overrideTurnRateDegPerSec < 5.0f || req->overrideTurnRateDegPerSec > 720.0f) {
          return FirebirdResult_ValidationFailed;
        }
        opts.overrideTurnRateDegPerSec = req->overrideTurnRateDegPerSec;
      }
      if ((req->flags & FirebirdLaunch_Speed) != 0) {
        if (!std::isfinite(req->overrideSpeed) || req->overrideSpeed < 0.0f || req->overrideSpeed > 10000.0f) {
          return FirebirdResult_ValidationFailed;
        }
        opts.overrideSpeed = req->overrideSpeed;
      }
      if ((req->flags & FirebirdLaunch_FlightMode) != 0) {
        switch (req->overrideFlightMode) {
          case FirebirdPlayerFlightMode_Timed:
            opts.overrideFlightMode = Flight::PlayerFlightMode::Timed;
            break;
          case FirebirdPlayerFlightMode_Combat:
            opts.overrideFlightMode = Flight::PlayerFlightMode::Combat;
            break;
          case FirebirdPlayerFlightMode_Patrol:
            opts.overrideFlightMode = Flight::PlayerFlightMode::Patrol;
            break;
          default:
            return FirebirdResult_ValidationFailed;
        }
      }

      std::uint32_t handle = 0;
      const auto status = g_host.projectiles->LaunchGuided(*caster, *spell, opts, handle);
      if (outProjRefHandle) {
        *outProjRefHandle = handle;
      }
      switch (status) {
        case GuidedLaunchStatus::Ok:
          return FirebirdResult_Ok;
        case GuidedLaunchStatus::NotReady:
          return FirebirdResult_NotReady;
        case GuidedLaunchStatus::ProfileNotFound:
          return FirebirdResult_NotFound;
        case GuidedLaunchStatus::CapacityReached:
          return FirebirdResult_CapacityReached;
        default:
          return FirebirdResult_InvalidArgument;
      }
    }

    inline std::uint64_t SubscribeEvents(FirebirdEventCallback callback, void* userData)
    {
      if (!g_host.projectiles || !callback) {
        return 0;
      }
      return g_host.projectiles->SubscribeEvents(callback, userData);
    }

    inline FirebirdResult UnsubscribeEvents(std::uint64_t token)
    {
      if (!g_host.projectiles) {
        return FirebirdResult_NotReady;
      }
      return g_host.projectiles->UnsubscribeEvents(token) ? FirebirdResult_Ok : FirebirdResult_NotFound;
    }

    inline std::uint32_t GetActiveBirdCount()
    {
      if (!g_host.ready.load(std::memory_order_acquire) || !g_host.projectiles) {
        return 0;
      }
      return static_cast<std::uint32_t>(g_host.projectiles->ActiveCount());
    }

    inline std::uint32_t GetBirdLimit()
    {
      if (!g_host.ready.load(std::memory_order_acquire) || !g_host.settings) {
        return 0;
      }
      return g_host.settings->BirdLimit();
    }

    inline FirebirdResult ReloadAll()
    {
      if (const auto r = CheckMainThreadAndReady(); r != FirebirdResult_Ok) {
        return r;
      }
      if (g_host.reloadAll) {
        g_host.reloadAll();
      } else {
        g_host.settings->ReloadAll();
      }
      return FirebirdResult_Ok;
    }

    inline const FirebirdApiV1 g_table{
      .structSize = sizeof(FirebirdApiV1),
      .apiVersion = FIREBIRD_API_VERSION,
      .pluginVersion = "0.2.0",
      .RegisterProfileJson = &RegisterProfileJson,
      .PatchProfileJson = &PatchProfileJson,
      .UnregisterProfile = &UnregisterProfile,
      .HasProfile = &HasProfile,
      .ExportProfileJson = &ExportProfileJson,
      .RegisterGuardian = &RegisterGuardian,
      .UnregisterGuardian = &UnregisterGuardian,
      .ApplyPatchJson = &ApplyPatchJson,
      .EditSpell = &EditSpell,
      .SetSpellEffect = &SetSpellEffect,
      .AddSpellEffect = &AddSpellEffect,
      .RemoveSpellEffect = &RemoveSpellEffect,
      .EditMagicEffect = &EditMagicEffect,
      .EditProjectileData = &EditProjectileData,
      .EditExplosionData = &EditExplosionData,
      .ResetSpell = &ResetSpell,
      .ResetAllEdits = &ResetAllEdits,
      .LaunchGuidedSpell = &LaunchGuidedSpell,
      .SubscribeEvents = &SubscribeEvents,
      .UnsubscribeEvents = &UnsubscribeEvents,
      .GetActiveBirdCount = &GetActiveBirdCount,
      .GetBirdLimit = &GetBirdLimit,
      .ReloadAll = &ReloadAll
    };
  }  // namespace detail

  inline void Bind(
    SettingsStore&        settings,
    SpellEditor&          spellEditor,
    ProjectileRuntime&    projectiles,
    std::function<void()> reloadAll)
  {
    detail::g_host.settings = &settings;
    detail::g_host.spellEditor = &spellEditor;
    detail::g_host.projectiles = &projectiles;
    detail::g_host.reloadAll = std::move(reloadAll);
    detail::g_host.mainThreadId.store(::GetCurrentThreadId(), std::memory_order_release);
  }

  inline void MarkReady() noexcept
  {
    detail::g_host.mainThreadId.store(::GetCurrentThreadId(), std::memory_order_release);
    detail::g_host.ready.store(true, std::memory_order_release);
  }

  inline void Unbind() noexcept
  {
    detail::g_host.ready.store(false, std::memory_order_release);
    if (detail::g_host.projectiles) {
      detail::g_host.projectiles->ClearEventSubscribers();
    }
    detail::g_host.settings = nullptr;
    detail::g_host.spellEditor = nullptr;
    detail::g_host.projectiles = nullptr;
    detail::g_host.reloadAll = {};
  }

  [[nodiscard]] inline const FirebirdApiV1* GetTable() noexcept
  {
    return &detail::g_table;
  }

  inline void HandleExternalMessage(SKSE::MessagingInterface::Message* msg) noexcept
  {
    if (!msg || msg->type != FIREBIRD_MSG_REQUEST_API || !msg->data || msg->dataLen < sizeof(FirebirdApiRequest)) {
      return;
    }
    auto* req = static_cast<FirebirdApiRequest*>(msg->data);
    if (req->structSize >= sizeof(FirebirdApiRequest) && req->requestedVersion == FIREBIRD_API_VERSION) {
      req->api = GetTable();
      logger::info("Firebird: served FirebirdApiV1 to plugin '{}'", msg->sender ? msg->sender : "<unknown>");
    }
  }
}
