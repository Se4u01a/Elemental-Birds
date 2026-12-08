module;

#include "PCH.h"
#include "Firebird/FirebirdAPI.h"
#include <atomic>

export module Firebird.ProjectileRuntime;
import Firebird.Config;
import Firebird.Coverage;
import Firebird.EventBus;
import Firebird.FlightMath;
import Firebird.Guardian;
import Firebird.Navigation;
import Firebird.ObstacleAvoidance;
import Firebird.ProjectileAnimation;
import Firebird.ProjectileHooks;
import Firebird.ProjectileModes;
import Firebird.Settings;
import Firebird.SilhouettePool;
import Firebird.Swarm;
import Firebird.Targeting;

export namespace Firebird
{
  enum class GuidedLaunchStatus : std::uint8_t
  {
    Ok = 0,
    NotReady,
    InvalidArgument,
    ProfileNotFound,
    CapacityReached,
    LaunchFailed
  };

  struct GuidedLaunchOptions
  {
    RE::Actor*                                   forcedTarget{};
    std::optional<RE::NiPoint3>                  origin{};
    std::optional<RE::Projectile::ProjectileRot> angles{};
    std::optional<float>                         overrideTurnRateDegPerSec{};
    std::optional<float>                         overrideSpeed{};
    std::optional<Flight::PlayerFlightMode>      overrideFlightMode{};
  };

  // Game-thread owner of all profile-bound missile instances, deferred FireTrail drops,
  // swarm sibling spawns, perched detonation groups, and deferred projectile kills.
  // Never retains raw RE::Projectile*, RE::Actor*, or ResolvedProfile* pointers across frames.
  class ProjectileRuntime
  {
  public:
    explicit ProjectileRuntime(const SettingsStore& settings) noexcept : settings_(settings) {}

    void SetOperational(bool operational) noexcept
    {
      operational_ = operational;
    }

    void SyncInitialSuppressRules(bool force = false) noexcept
    {
      const auto rev = settings_.Revision();
      if (!force && publishedInitialSuppressRev_ == rev) {
        return;
      }

      std::size_t count = 0;
      const auto mapCaster = [](Config::CasterFilter filter) noexcept {
        switch (filter) {
          case Config::CasterFilter::Player:
            return Flight::InitialSuppressCaster::Player;
          case Config::CasterFilter::NPC:
            return Flight::InitialSuppressCaster::NPC;
          default:
            return Flight::InitialSuppressCaster::Both;
        }
      };
      const auto addRule = [&](RE::FormID baseId, Flight::InitialSuppressCaster caster) noexcept {
        if (baseId == 0) {
          return;
        }
        for (std::size_t i = 0; i < count; ++i) {
          if (initialSuppressRules_[i].baseFormId == baseId) {
            if (initialSuppressRules_[i].casterFilter != caster) {
              initialSuppressRules_[i].casterFilter = Flight::InitialSuppressCaster::Both;
            }
            initialSuppressRules_[i].ignoreCollisions = true;
            return;
          }
        }
        if (count < initialSuppressRules_.size()) {
          initialSuppressRules_[count++] = Flight::InitialSuppressRule{ baseId, caster, true };
        }
      };

      for (const auto& [baseId, prof] : settings_.Profiles()) {
        if (prof.config.flight.ignoreCollisionUntilImpact || prof.config.perch.params.enabled) {
          addRule(baseId, mapCaster(prof.config.casterFilter));
        }
      }
      for (const auto& guardian : settings_.Guardians()) {
        if (!guardian.projectile || !guardian.attack) {
          continue;
        }
        const auto* attackEffect = guardian.attack->GetAVEffect();
        const auto* attackBase = attackEffect ? attackEffect->data.projectileBase : nullptr;
        const auto* prof = attackBase ? settings_.FindProfile(attackBase->GetFormID()) : nullptr;
        if (prof && (prof->config.flight.ignoreCollisionUntilImpact || prof->config.perch.params.enabled)) {
          addRule(guardian.projectile->GetFormID(), mapCaster(prof->config.casterFilter));
        }
      }

      ProjectileHooks::PublishInitialSuppress(
        std::span<const Flight::InitialSuppressRule>(initialSuppressRules_.data(), count));
      publishedInitialSuppressRev_ = rev;
    }

    void ClearInitialSuppressRules() noexcept
    {
      publishedInitialSuppressRev_ = 0u;
      ProjectileHooks::PublishInitialSuppress({});
    }

    void Reset()
    {
      for (auto& [_, bird] : birds_) {
        RestoreBaseMeshVisibility(bird);
        RestoreProjectileRange(bird);
        EmitBirdEvent(bird, nullptr, FirebirdEventType_Finished, FirebirdFinishReason_SessionReset);
        if (bird.guardianEffect != 0 || bird.perchManaged) {
          pendingKills_.push_back(bird.projectileHandle);
        }
      }
      for (const auto& pending : pendingGuardians_) {
        pendingKills_.push_back(pending.projectile);
      }
      for (const auto& [_, handle] : swarmBurstHandled_) {
        pendingKills_.push_back(handle);
      }
      QueueUntrackedPerchProjectilesForCleanup();
      FlushExpiredKills();
      birds_.clear();
      SyncActiveCount();
      pendingGuardians_.clear();
      pendingGuided_.clear();
      pendingSwarmBursts_.clear();
      pendingSwarmSiblings_.clear();
      swarmBurstHandled_.clear();
      swarmEngageDispatchCooldown_.clear();
      perchGroups_.clear();
      pendingDetonations_.clear();
      pendingDrops_.clear();
      frameProjectiles_.clear();
      reportedPatrolCapacity_ = false;
      eventBus_.Flush();
    }

    std::uint64_t SubscribeEvents(FirebirdEventCallback callback, void* userData)
    {
      return eventBus_.Subscribe(callback, userData);
    }

    bool UnsubscribeEvents(std::uint64_t token)
    {
      return eventBus_.Unsubscribe(token);
    }

    void ClearEventSubscribers()
    {
      eventBus_.ClearSubscribers();
      eventBus_.DiscardQueued();
    }

    void UpdateFrame(float delta, double gameTime, Silhouettes::SilhouettePoolManager& silhouettes,
      bool captureSilhouettes)
    {
      SyncInitialSuppressRules();
      PruneInvalid();
      PrunePendingGuardians();
      PrunePendingGuided();
      PrunePendingSwarmSiblings();
      EnforceBirdLimit();
      UpdateFlight(delta);
      FlushSwarmBursts();
      UpdatePerchGroups(delta);
      FlushPerchDetonations();
      ProjectileHooks::PublishModes(CollectProjectileModes(projectileModes_));
      FlushFireTrail();
      FlushExpiredKills();
      UpdateNavigation(delta);
      AnimateProjectiles(delta);
      if (captureSilhouettes) {
        silhouettes.Tick(gameTime, settings_.Limits().idlePoolSeconds);
        EmitGhostTrails(silhouettes, gameTime);
      } else {
        for (auto& [_, bird] : birds_) {
          RestoreBaseMeshVisibility(bird);
        }
      }
      SyncActiveCount();
      eventBus_.Flush();
    }

    GuidedLaunchStatus LaunchGuided(
      RE::Actor&                 caster,
      RE::SpellItem&             spell,
      const GuidedLaunchOptions& options,
      std::uint32_t&             outProjHandle)
    {
      outProjHandle = 0;
      if (!operational_) {
        return GuidedLaunchStatus::NotReady;
      }
      const auto* cell = caster.GetParentCell();
      if (!cell || !cell->IsAttached() || caster.IsDisabled() || caster.IsDeleted() || caster.IsDead()) {
        return GuidedLaunchStatus::InvalidArgument;
      }
      const auto* effect = spell.GetAVEffect();
      const auto* base = effect ? effect->data.projectileBase : nullptr;
      if (!base || base->IsDeleted() || !base->IsMissile()) {
        return GuidedLaunchStatus::InvalidArgument;
      }
      if (!settings_.FindProfile(base->GetFormID())) {
        return GuidedLaunchStatus::ProfileNotFound;
      }
      if (birds_.size() + pendingGuardians_.size() + pendingGuided_.size() >= settings_.Limits().maxActiveBirds) {
        return GuidedLaunchStatus::CapacityReached;
      }

      RE::NiPoint3 origin{};
      if (options.origin) {
        origin = *options.origin;
      } else {
        origin = caster.GetPosition();
        const float height = caster.GetHeight();
        origin.z += std::isfinite(height) ? std::clamp(height * 0.75f, 60.0f, 140.0f) : 100.0f;
      }
      if (!std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z)) {
        return GuidedLaunchStatus::InvalidArgument;
      }

      RE::Projectile::ProjectileRot angles{};
      if (options.angles) {
        angles = *options.angles;
      } else if (options.forcedTarget) {
        const auto aim = Targeting::ComputeAimPoint(options.forcedTarget);
        const Flight::Vec3 dir{ aim.x - origin.x, aim.y - origin.y, aim.z - origin.z };
        if (const auto unit = dir.Normalized()) {
          const auto euler = Flight::AnglesFromDirection(*unit);
          angles = { euler.pitch, euler.yaw };
        } else {
          angles = { IsOutdoors(caster) ? -0.15f : 0.0f, caster.GetAngle().z };
        }
      } else {
        angles = { IsOutdoors(caster) ? -0.15f : 0.0f, caster.GetAngle().z };
      }
      if (!std::isfinite(angles.x) || !std::isfinite(angles.z)) {
        return GuidedLaunchStatus::InvalidArgument;
      }

      RE::Projectile::LaunchData launch{ &caster, origin, angles, &spell };
      RE::ProjectileHandle launched{};
      RE::Projectile::Launch(&launched, launch);
      if (!launched) {
        return GuidedLaunchStatus::LaunchFailed;
      }
      if (const auto launchedProj = launched.get()) {
        ProjectileHooks::EnsureActorCause(*launchedProj, nullptr, caster);
      }

      PendingGuidedLaunch pending{};
      pending.projectile = launched;
      pending.caster = caster.GetHandle();
      if (options.forcedTarget) {
        pending.forcedTarget = options.forcedTarget->GetHandle();
      }
      pending.overrideTurnRateDegPerSec = options.overrideTurnRateDegPerSec;
      pending.overrideSpeed = options.overrideSpeed;
      pending.overrideFlightMode = options.overrideFlightMode;
      pendingGuided_.push_back(pending);

      outProjHandle = launched.native_handle();
      return GuidedLaunchStatus::Ok;
    }

    void LaunchGuardian(RE::Actor& caster, const GuardianBinding& binding)
    {
      if (!operational_ || !binding.effect || !binding.attack ||
          !GuardianEffectIsActive(&caster, binding.effect->GetFormID())) {
        return;
      }

      const auto* effect = binding.attack->GetAVEffect();
      auto* base = effect ? effect->data.projectileBase : nullptr;
      const auto* profile = base ? settings_.FindProfile(base->GetFormID()) : nullptr;
      if (!profile || !Targeting::CasterMatchesFilter(&caster, profile->config.casterFilter)) {
        return;
      }

      const RE::FormID quotaId = binding.quotaGlobal ? binding.quotaGlobal->GetFormID() : 0u;
      const auto slots = MeasureBirdSlots(quotaId);
      const std::size_t pendingForQuota = CountPendingGuardiansForQuota(quotaId);
      const std::size_t otherPending = pendingGuardians_.size() - pendingForQuota;
      const auto limit = settings_.BirdLimitFor(binding.quotaGlobal);
      if (!slots.HasRoom(limit, birds_.size() + otherPending, settings_.Limits().maxActiveBirds, pendingForQuota)) {
        return;
      }

      auto origin = caster.GetPosition();
      const float height = caster.GetHeight();
      origin.z += std::isfinite(height) ? std::clamp(height * 0.75f, 60.0f, 140.0f) : 100.0f;
      const float yaw = caster.GetAngle().z;
      if (!std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z) || !std::isfinite(yaw)) {
        return;
      }
      const RE::Projectile::ProjectileRot angle{ IsOutdoors(caster) ? -0.15f : 0.0f, yaw };
      RE::Projectile::LaunchData launch{ &caster, origin, angle, binding.attack };
      launch.projectileBase = binding.projectile ? binding.projectile : base;
      RE::ProjectileHandle launched;
      RE::Projectile::Launch(&launched, launch);
      if (launched) {
        if (const auto launchedProj = launched.get()) {
          ProjectileHooks::EnsureActorCause(*launchedProj, nullptr, caster);
        }
        pendingGuardians_.push_back({
          launched,
          caster.GetHandle(),
          binding.effect->GetFormID(),
          base->GetFormID(),
          quotaId,
          binding.enemyRadius,
          binding.orbitRadius,
          binding.waitingSpeed,
          binding.outdoorHeight,
          binding.indoorHeight
        });
      }
    }

    // Called after the engine's frame update. Copy handles under the manager lock, then
    // resolve and mutate the live missiles on the main thread.
    void UpdateFlight(float delta)
    {
      if (!operational_ || !std::isfinite(delta) || delta <= 0.0f) {
        return;
      }
      for (auto it = swarmEngageDispatchCooldown_.begin(); it != swarmEngageDispatchCooldown_.end(); ) {
        it->second -= delta;
        if (it->second <= 0.0f) {
          it = swarmEngageDispatchCooldown_.erase(it);
        } else {
          ++it;
        }
      }
      CaptureFrameProjectiles();
      std::optional<RE::ActorHandle> playerCombatTarget;
      for (const auto& handle : frameProjectiles_) {
        const auto projectile = handle.get();
        if (projectile && projectile->IsMissileProjectile()) {
          StepProjectile(projectile.get(), handle, delta, playerCombatTarget);
        }
      }
    }

    [[nodiscard]] std::span<Flight::ProjectileMode> CollectProjectileModes(
      std::span<Flight::ProjectileMode, Flight::kMaxActiveBirds> entries) const noexcept
    {
      std::size_t count = 0;
      for (const auto& [_, bird] : birds_) {
        if (count >= entries.size()) {
          break;
        }
        if (const auto* profile = settings_.FindProfile(bird.projectileBaseId)) {
          entries[count++] = {
            bird.projectileFormId,
            profile->config.flight.gravityScale,
            bird.suppressCollisions
          };
        }
      }
      return entries.first(count);
    }

  private:
    void CaptureFrameProjectiles()
    {
      frameProjectiles_.clear();
      auto* manager = RE::Projectile::Manager::GetSingleton();
      if (!manager) {
        return;
      }
      {
        RE::BSSpinLockGuard lock(manager->projectileLock);
        const auto append = [&](const auto& handles) {
          for (const auto& handle : handles) {
            frameProjectiles_.push_back(handle);
          }
        };
        append(manager->limited);
        append(manager->unlimited);
        append(manager->pending);
      }

      std::ranges::sort(frameProjectiles_, {}, &RE::ProjectileHandle::native_handle);
      const auto duplicates = std::ranges::unique(frameProjectiles_);
      frameProjectiles_.erase(duplicates.begin(), duplicates.end());
    }

    void QueueUntrackedPerchProjectilesForCleanup()
    {
      // The engine can still hold missiles from before the reset, including those restored from a save.
      CaptureFrameProjectiles();
      for (const auto& handle : frameProjectiles_) {
        const auto projectile = handle.get();
        if (!projectile || !projectile->IsMissileProjectile()) {
          continue;
        }
        const auto* base = projectile->GetProjectileBase();
        const auto* profile = base ? settings_.FindProfile(base->GetFormID()) : nullptr;
        if (profile && profile->config.perch.params.enabled) {
          const auto shooter = projectile->GetProjectileRuntimeData().shooter.get();
          if (Targeting::CasterMatchesFilter(shooter ? shooter->As<RE::Actor>() : nullptr, profile->config.casterFilter)) {
            pendingKills_.push_back(handle);
          }
        }
      }
    }

    void StepProjectile(
      RE::Projectile*                 projectile,
      RE::ObjectRefHandle             handle,
      float                           delta,
      std::optional<RE::ActorHandle>& playerCombatTarget)
    {
      const auto key = handle.native_handle();
      auto& runtime = projectile->GetProjectileRuntimeData();

      auto it = birds_.find(key);
      if (it == birds_.end()) {
        TryTrack(projectile, handle, playerCombatTarget);
        return;
      }

      auto& bird = it->second;
      const auto* profile = settings_.FindProfile(bird.projectileBaseId);
      const bool projFinished = IsProjectileFinished(runtime);
      if (!profile || projFinished || (bird.perched && !profile->config.perch.params.enabled)) {
        RestoreBaseMeshVisibility(bird);
        bird.extendedRange.Restore(runtime.range);
        if (!projFinished && (bird.guardianEffect != 0 || bird.perchManaged)) {
          pendingKills_.push_back(bird.projectileHandle);
        }
        EmitBirdEvent(
          bird,
          projectile,
          FirebirdEventType_Finished,
          projFinished ? FirebirdFinishReason_ImpactOrDestroyed : FirebirdFinishReason_Stopped);
        birds_.erase(it);
        SyncActiveCount();
        return;
      }

      // Pending projectiles can be observed before the engine has attached their shooter.
      const bool guardian = bird.guardianEffect != 0;
      if (runtime.shooter && !guardian) {
        bird.shooterHandle = runtime.shooter;
      }

      const auto& perchCfg = profile->config.perch.params;
      const auto shooterRef = bird.shooterHandle.get();
      auto* caster = shooterRef ? shooterRef->As<RE::Actor>() : nullptr;
      const bool managesPerch = !guardian && perchCfg.enabled;
      if (managesPerch && bird.shooterHandle &&
          (!IsSwarmCasterActive(caster) || !Targeting::SharesLoadedArea(*projectile, *caster))) {
        RestoreBaseMeshVisibility(bird);
        bird.extendedRange.Restore(runtime.range);
        pendingKills_.push_back(bird.projectileHandle);
        EmitBirdEvent(bird, projectile, FirebirdEventType_Finished, FirebirdFinishReason_Stopped);
        birds_.erase(it);
        SyncActiveCount();
        return;
      }
      bird.perchManaged |= managesPerch;
      QueueSwarmBurst(*projectile, *profile, bird, caster);

      if (bird.perched) {
        bird.suppressCollisions = true;
        const auto targetRef = bird.targetHandle.get();
        auto* target = targetRef ? targetRef.get() : nullptr;
        if (!target || target->IsDeleted() || target->IsDisabled() ||
            !Targeting::SharesLoadedArea(*projectile, *target) ||
            (target->IsDead() && !bird.perchArmed)) {
          RestoreBaseMeshVisibility(bird);
          bird.extendedRange.Restore(runtime.range);
          pendingKills_.push_back(bird.projectileHandle);
          EmitBirdEvent(bird, projectile, FirebirdEventType_Finished, FirebirdFinishReason_Stopped);
          birds_.erase(it);
          SyncActiveCount();
          return;
        }

        bird.perchElapsed += delta;
        bird.controller.AdvanceClockOnly(delta);
        if (!bird.perchArmed && bird.perchElapsed >= perchCfg.maxPerchTime) {
          RestoreBaseMeshVisibility(bird);
          bird.extendedRange.Restore(runtime.range);
          pendingKills_.push_back(bird.projectileHandle);
          EmitBirdEvent(bird, projectile, FirebirdEventType_Finished, FirebirdFinishReason_Expired);
          birds_.erase(it);
          SyncActiveCount();
          return;
        }

        bird.extendedRange.Maintain(runtime.range, runtime.distanceMoved);
        const auto pose = ComputePerchPoseForActor(*target, bird.perchSlot, perchCfg.surfaceOffset);
        runtime.linearVelocity = { 0.0f, 0.0f, 0.0f };
        projectile->data.angle.x = pose.angles.pitch;
        projectile->data.angle.z = pose.angles.yaw;
        projectile->SetPosition(RE::NiPoint3{ pose.position.x, pose.position.y, pose.position.z });
        projectile->Update3DPosition(true);
        bird.lastPitch = pose.angles.pitch;
        bird.lastYaw = pose.angles.yaw;
        bird.lastYawRate = 0.0f;
        return;
      }

      const auto& flightCfg = profile->config.flight;
      const auto effectiveFlightMode = bird.overrideFlightMode.value_or(flightCfg.playerFlightMode);
      if (guardian && (!GuardianEffectIsActive(caster, bird.guardianEffect) ||
                       !Targeting::SharesLoadedArea(*projectile, *caster))) {
        RestoreBaseMeshVisibility(bird);
        bird.extendedRange.Restore(runtime.range);
        EmitBirdEvent(bird, projectile, FirebirdEventType_Finished, FirebirdFinishReason_GuardianEnded);
        pendingKills_.push_back(bird.projectileHandle);
        birds_.erase(it);
        SyncActiveCount();
        return;
      }

      const bool isPerchSwarm = !guardian && IsPerchSwarmProfile(profile->config);
      const bool wantsBirdSlot = guardian || (!isPerchSwarm && IsPlayerPatrol(caster, effectiveFlightMode));
      if (wantsBirdSlot && !bird.hasBirdSlot && !MakeRoomForPlayerPatrol(true)) {
        RestoreBaseMeshVisibility(bird);
        bird.extendedRange.Restore(runtime.range);
        EmitBirdEvent(bird, projectile, FirebirdEventType_Finished, FirebirdFinishReason_RetiredByQuota);
        pendingKills_.push_back(bird.projectileHandle);
        birds_.erase(it);
        SyncActiveCount();
        return;
      }
      bird.hasBirdSlot = wantsBirdSlot;

      const auto playerFlight = guardian
        ? Flight::PlayerFlightBehavior{ .keepFlying = true }
        : GetPlayerFlightBehavior(*projectile, caster, effectiveFlightMode);
      if (playerFlight.keepFlying) {
        bird.extendedRange.Maintain(runtime.range, runtime.distanceMoved);
      } else {
        bird.extendedRange.Restore(runtime.range);
      }

      if (bird.huntingForPlayer != playerFlight.huntHostiles) {
        bird.huntingForPlayer = playerFlight.huntHostiles;
        if (!isPerchSwarm) {
          ClearTarget(bird);
        }
      }

      if (bird.targetRescanCooldown > 0.0f && delta > 0.0f) {
        bird.targetRescanCooldown = std::max(0.0f, bird.targetRescanCooldown - delta);
      }
      if (bird.engageCooldown > 0.0f && delta > 0.0f) {
        bird.engageCooldown = std::max(0.0f, bird.engageCooldown - delta);
      }

      const auto pos = projectile->GetPosition();
      const Flight::Vec3 currentPos{ pos.x, pos.y, pos.z };
      Flight::Vec3 currentVel{
        runtime.linearVelocity.x,
        runtime.linearVelocity.y,
        runtime.linearVelocity.z
      };
      if ((perchCfg.enabled || playerFlight.keepFlying) && currentVel.Length() < flightCfg.minSpeedThreshold) {
        const float recoverSpeed = std::max(flightCfg.minSpeedThreshold * 1.5f, flightCfg.accelerateToSpeed * 0.5f);
        currentVel = Flight::DirectionFromAngles(bird.lastYaw, bird.lastPitch) * recoverSpeed;
      }

      const float effectiveLaunchDelay = std::min(10.0f, flightCfg.launchDelay + bird.launchDelayOffset);
      std::optional<Flight::Vec3> aimPoint;
      const bool checkMeleeBreakout =
        !isPerchSwarm && bird.controller.Phase() == Flight::FlightPhase::Launch && flightCfg.meleeEngageDistance > 0.0f;
      const bool needsTarget =
        guardian || playerFlight.huntHostiles || checkMeleeBreakout ||
        bird.controller.Phase() == Flight::FlightPhase::Homing ||
        (bird.controller.Phase() == Flight::FlightPhase::Launch &&
         bird.controller.Elapsed() + std::max(0.0f, delta) >= effectiveLaunchDelay);

      if (needsTarget) {
        aimPoint = ResolveOrAcquireAimPoint(projectile, caster, bird, *profile, playerCombatTarget);
        if (aimPoint && (guardian || playerFlight.huntHostiles ||
            (checkMeleeBreakout && Flight::Distance(currentPos, *aimPoint) <= flightCfg.meleeEngageDistance))) {
          bird.controller.EngageHomingEarly();
        }
      }

      NotifyTargetChangeIfNeeded(bird, projectile);

      const bool hasLockedTarget = aimPoint.has_value();
      const std::optional<float> trueTargetDist =
        aimPoint ? std::optional<float>(Flight::Distance(currentPos, *aimPoint)) : std::nullopt;

      // Transition into perched state on the enemy once within attach distance AND directly reachable (P2-03).
      if (perchCfg.enabled && hasLockedTarget && trueTargetDist) {
        if (const auto targetRef = bird.targetHandle.get()) {
          const float attachThreshold = perchCfg.attachDistance + EstimateActorRadius(*targetRef) * 0.5f;
          if (*trueTargetDist <= attachThreshold) {
            const auto targetFeet = targetRef->GetPosition();
            const Flight::Vec3 targetFeetVec{ targetFeet.x, targetFeet.y, targetFeet.z };
            if (ObstacleAvoidance::CanReachDirectly(
                  projectile, caster, targetRef.get(), currentPos, *aimPoint, targetFeetVec, profile->config.avoidance)) {
              RestoreBaseMeshVisibility(bird);
              bird.perched = true;
              bird.perchArmed = false;
              bird.perchElapsed = 0.0f;
              bird.perchSlot = AllocatePerchSlot(targetRef->GetFormID());
              bird.suppressCollisions = true;
              bird.steeringDir.reset();
              bird.avoidingObstacle = false;
              bird.urgentGroundPullUp = false;
              bird.navState.Reset(true);
              bird.extendedRange.Maintain(runtime.range, runtime.distanceMoved);

              const auto pose = ComputePerchPoseForActor(*targetRef, bird.perchSlot, perchCfg.surfaceOffset);
              runtime.linearVelocity = { 0.0f, 0.0f, 0.0f };
              projectile->data.angle.x = pose.angles.pitch;
              projectile->data.angle.z = pose.angles.yaw;
              projectile->SetPosition(RE::NiPoint3{ pose.position.x, pose.position.y, pose.position.z });
              projectile->Update3DPosition(true);
              bird.lastPitch = pose.angles.pitch;
              bird.lastYaw = pose.angles.yaw;
              bird.lastYawRate = 0.0f;
              return;
            }
          }
        }
      }

      const bool patrolling = playerFlight.keepFlying && needsTarget && !hasLockedTarget;
      if (patrolling != bird.patrolPoint.has_value()) {
        // P3-01: Preserve seeded swarm orbitDirection when entering/exiting patrol.
        bird.navState.Reset(true);
        bird.steeringDir.reset();
        bird.avoidingObstacle = false;
        bird.urgentGroundPullUp = false;
      }
      if (patrolling) {
        const auto playerPos = caster->GetPosition();
        const Flight::Vec3 playerVec{ playerPos.x, playerPos.y, playerPos.z };
        const bool outdoors = IsOutdoors(*caster);
        float orbitRadius = guardian
          ? bird.guardianOrbitRadius.value_or(flightCfg.guardianOrbitRadius)
          : flightCfg.patrolOrbitRadius;
        float outdoorHeight = guardian
          ? bird.guardianOutdoorHeight.value_or(flightCfg.patrolOutdoorHeight)
          : flightCfg.patrolOutdoorHeight;
        float indoorHeight = guardian
          ? bird.guardianIndoorHeight.value_or(flightCfg.patrolIndoorHeight)
          : flightCfg.patrolIndoorHeight;
        if (isPerchSwarm) {
          const auto env = Swarm::ComputeSwarmAmbientOrbit(
            bird.swarmSeed, bird.controller.Elapsed(), orbitRadius, outdoorHeight, indoorHeight);
          orbitRadius = env.orbitRadius;
          outdoorHeight = env.outdoorHeight;
          indoorHeight = env.indoorHeight;
        }
        const Flight::Vec3 returnAnchor = Flight::ComputePatrolReturnAnchor(
          playerVec, outdoors, outdoorHeight, indoorHeight);
        const bool nextReturning = Flight::EvaluatePatrolReturnToPlayer(
          currentPos,
          returnAnchor,
          orbitRadius,
          flightCfg.patrolReturnDistance,
          bird.returningToPlayer);
        if (nextReturning != bird.returningToPlayer) {
          bird.navState.ClearPath();
          bird.navState.cachedSafePatrolPoint.reset();
          bird.steeringDir.reset();
          bird.avoidingObstacle = false;
          bird.urgentGroundPullUp = false;
        }
        bird.returningToPlayer = nextReturning;

        if (bird.returningToPlayer) {
          bird.patrolPoint = returnAnchor;
          bird.steeringDir.reset();
          bird.avoidingObstacle = false;
          bird.urgentGroundPullUp = false;
        } else if (profile->config.avoidance.enabled &&
                   (profile->config.avoidance.havokEnabled || profile->config.avoidance.navmeshEnabled) &&
                   bird.navState.cachedSafePatrolPoint) {
          bird.patrolPoint = *bird.navState.cachedSafePatrolPoint;
        } else {
          bird.patrolPoint = Flight::ComputePlayerPatrolPoint(
            currentPos,
            playerVec,
            outdoors,
            orbitRadius,
            outdoorHeight,
            indoorHeight,
            bird.navState.orbitDirection);
        }
      } else {
        bird.returningToPlayer = false;
        bird.patrolPoint.reset();
        bird.navState.cachedSafePatrolPoint.reset();
      }

      bird.suppressCollisions = perchCfg.enabled || Flight::ShouldSuppressCollision(
        flightCfg.ignoreCollisionUntilImpact,
        hasLockedTarget,
        trueTargetDist,
        flightCfg.collisionEnableDistance);

      std::optional<Flight::Vec3> steerAimPoint = aimPoint ? aimPoint : bird.patrolPoint;
      bool allowSteerInLaunch = false;
      if (profile->config.avoidance.enabled && bird.steeringDir && !bird.returningToPlayer) {
        if (bird.controller.Phase() == Flight::FlightPhase::Homing) {
          if (hasLockedTarget) {
            const auto cachedTarget = bird.targetHandle.get();
            if (cachedTarget && cachedTarget->GetFormID() == bird.navTargetFormId) {
              steerAimPoint = currentPos + (*bird.steeringDir) * 400.0f;
            } else {
              bird.steeringDir.reset();
              bird.avoidingObstacle = false;
              bird.urgentGroundPullUp = false;
            }
          } else if (bird.navTargetFormId == 0) {
            // Ground-skim protection while flying without a locked target.
            steerAimPoint = currentPos + (*bird.steeringDir) * 400.0f;
          }
        } else if (bird.controller.Phase() == Flight::FlightPhase::Launch && bird.navTargetFormId == 0) {
          // Ground-skim safety during Launch so casting downward levels out above ground instead of exploding.
          steerAimPoint = currentPos + (*bird.steeringDir) * 400.0f;
          allowSteerInLaunch = true;
        }
      }

      const bool urgentAvoidance = bird.avoidingObstacle || bird.urgentGroundPullUp || bird.returningToPlayer;

      Flight::FlightParams stepFlightCfg = flightCfg;
      stepFlightCfg.playerFlightMode = effectiveFlightMode;
      stepFlightCfg.launchDelay = effectiveLaunchDelay;
      if (bird.overrideTurnRateDegPerSec) {
        stepFlightCfg.turnRateDegPerSec = *bird.overrideTurnRateDegPerSec;
      }
      if (bird.overrideSpeed) {
        stepFlightCfg.accelerateToSpeed = *bird.overrideSpeed;
      } else if (bird.speedMultiplier != 1.0f && stepFlightCfg.accelerateToSpeed > 0.0f) {
        stepFlightCfg.accelerateToSpeed *= bird.speedMultiplier;
      }
      if (guardian && patrolling && !bird.returningToPlayer) {
        stepFlightCfg.accelerateToSpeed = bird.guardianWaitingSpeed.value_or(Guardian::kWaitingSpeed);
      }
      if (isPerchSwarm && !bird.overrideSpeed && stepFlightCfg.accelerateToSpeed > 0.0f) {
        if (bird.returningToPlayer) {
          stepFlightCfg.accelerateToSpeed *= 1.90f;
        } else if (hasLockedTarget) {
          stepFlightCfg.accelerateToSpeed *= 1.55f;
        }
      }
      if (bird.returningToPlayer) {
        stepFlightCfg.turnRateDegPerSec *= std::max(1.35f, profile->config.avoidance.avoidanceTurnBoost);
      }
      if (bird.avoidingObstacle && profile->config.avoidance.enabled) {
        stepFlightCfg.turnRateDegPerSec *= profile->config.avoidance.avoidanceTurnBoost;
      }
      if (bird.urgentGroundPullUp && profile->config.avoidance.enabled) {
        stepFlightCfg.turnRateDegPerSec = std::max(stepFlightCfg.turnRateDegPerSec, 320.0f);
      }

      if (profile->config.swarm.flutterAmplitude > 0.0f &&
          bird.controller.Phase() == Flight::FlightPhase::Homing &&
          !urgentAvoidance) {
        const Flight::Vec3 currentDir =
          currentVel.Normalized().value_or(Flight::DirectionFromAngles(bird.lastYaw, bird.lastPitch));
        const Flight::Vec3 refDir = steerAimPoint
          ? (*steerAimPoint - currentPos).Normalized().value_or(currentDir)
          : currentDir;
        const auto flutterOffset = Swarm::ComputeSwarmFlutterOffset(
          bird.controller.Elapsed(),
          bird.swarmSeed,
          refDir,
          trueTargetDist.value_or(-1.0f),
          perchCfg.attachDistance,
          profile->config.swarm);
        if (flutterOffset.LengthSq() > 1.0e-4f) {
          constexpr float kFlutterLookAhead = 280.0f;
          if (steerAimPoint) {
            const float steerDist = Flight::Distance(currentPos, *steerAimPoint);
            const float carrotDist = std::min(steerDist, kFlutterLookAhead);
            steerAimPoint = currentPos + refDir * carrotDist + flutterOffset;
          } else {
            steerAimPoint = currentPos + currentDir * kFlutterLookAhead + flutterOffset;
          }
        }
        if (stepFlightCfg.accelerateToSpeed > 0.0f) {
          stepFlightCfg.accelerateToSpeed *= Swarm::ComputeSwarmSpeedWave(
            bird.controller.Elapsed(),
            bird.swarmSeed,
            profile->config.swarm);
        }
      }
      const auto step = bird.controller.Step(
        delta,
        currentPos,
        currentVel,
        steerAimPoint,
        stepFlightCfg,
        trueTargetDist,
        hasLockedTarget,
        allowSteerInLaunch,
        urgentAvoidance,
        playerFlight.keepFlying);
      if (step.Finished()) {
        RestoreBaseMeshVisibility(bird);
        bird.extendedRange.Restore(runtime.range);
        if (bird.perchManaged || step.finishReason == Flight::FinishReason::NoTargetTimeout ||
            step.finishReason == Flight::FinishReason::Expired) {
          pendingKills_.push_back(bird.projectileHandle);
        }
        EmitBirdEvent(bird, projectile, FirebirdEventType_Finished, MapFinishReason(step.finishReason));
#ifdef FIREBIRD_DIAGNOSTICS
        logger::debug(
          "Firebird: bird handle={:08X} finished (reason={}, elapsed={:.2f}s, noTarget={:.2f}s)",
          key,
          static_cast<unsigned>(step.finishReason),
          bird.controller.Elapsed(),
          bird.controller.TimeWithoutTarget());
#endif
        birds_.erase(it);
        SyncActiveCount();
        return;
      }

      if (delta > 1.0e-4f && std::isfinite(delta)) {
        bird.lastYawRate = Flight::WrapAngle(step.angles.yaw - bird.lastYaw) / delta;
      } else {
        bird.lastYawRate = 0.0f;
      }
      bird.lastYaw = step.angles.yaw;
      bird.lastPitch = step.angles.pitch;

      ApplyMotion(projectile, step.velocity, step.direction, step.angles);
      if (patrolling && !playerFlight.huntHostiles) {
        bird.fireTrail.SkipTo(currentPos);
      } else {
        QueueFireTrailDrops(bird, *profile, currentPos, step.angles.yaw);
      }
    }

  public:
    // Spawn swarm siblings after UpdateFlight completes and track them immediately on the same frame.
    void FlushSwarmBursts()
    {
      if (!operational_ || pendingSwarmBursts_.empty()) {
        pendingSwarmBursts_.clear();
        return;
      }

      std::vector<PendingSwarmBurst> batch;
      batch.swap(pendingSwarmBursts_);
      std::optional<RE::ActorHandle> playerCombatTarget;

      for (const auto& burst : batch) {
        const auto* profile = settings_.FindProfile(burst.projectileBaseId);
        if (!profile || profile->config.swarm.count <= Swarm::kMinSwarmCount) {
          continue;
        }
        const auto shooterRef = burst.shooterHandle.get();
        auto* caster = shooterRef ? shooterRef->As<RE::Actor>() : nullptr;
        if (!IsSwarmCasterActive(caster)) {
          continue;
        }
        auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(burst.spellFormId);
        auto* projBase = RE::TESForm::LookupByID<RE::BGSProjectile>(burst.projectileBaseId);
        if (!spell || !projBase) {
          continue;
        }

        const auto totalCount = std::clamp(profile->config.swarm.count, Swarm::kMinSwarmCount, Swarm::kMaxSwarmCount);
        const bool isPerchSwarm = IsPerchSwarmProfile(profile->config);
        const float baseSpeed = (std::isfinite(projBase->data.speed) && projBase->data.speed > 50.0f)
          ? projBase->data.speed
          : 240.0f;

        Flight::Vec3 burstOrigin = burst.origin;
        if (profile->config.swarm.spreadYawDeg >= Swarm::kSurroundSpreadThresholdDeg) {
          const auto casterPos = caster->GetPosition();
          const float h = caster->GetHeight();
          const float chestOffset = std::isfinite(h) ? std::clamp(h * 0.72f, 55.0f, 110.0f) : 92.0f;
          burstOrigin = { casterPos.x, casterPos.y, casterPos.z + chestOffset };
        }

        for (std::uint32_t i = 1u; i < totalCount; ++i) {
          if (isPerchSwarm) {
            if (!MakeRoomForSwarmButterfly(burst.shooterHandle)) {
              break;
            }
          } else if (birds_.size() + pendingGuardians_.size() + pendingSwarmSiblings_.size() >=
                     settings_.Limits().maxActiveBirds) {
            break;
          }

          const auto plan = Swarm::ComputeSiblingLaunch(
            i, totalCount, burstOrigin, burst.angles, profile->config.swarm, burst.castSeed);
          const RE::NiPoint3 origin{ plan.origin.x, plan.origin.y, plan.origin.z };
          const RE::Projectile::ProjectileRot rot{ plan.angles.pitch, plan.angles.yaw };

          RE::Projectile::LaunchData launchData(projBase, caster, origin, rot);
          launchData.spell = spell;
          launchData.useOrigin = true;
          launchData.autoAim = false;
          if (const auto* effect = spell->GetCostliestEffectItem()) {
            launchData.area = effect->GetArea();
          }
          launchData.castingSource = burst.castingSource;
          launchData.power = burst.castPower;
          launchData.scale = burst.castScale;

          RE::ProjectileHandle launched{};
          RE::Projectile::Launch(&launched, launchData);
          if (!launched) {
            continue;
          }

          // Permanently tag this handle as burst-handled for its lifetime so it can never trigger another burst.
          swarmBurstHandled_.emplace(launched.native_handle(), launched);

          const Flight::Vec3 fallbackVel =
            Flight::DirectionFromAngles(plan.angles.yaw, plan.angles.pitch) * (baseSpeed * plan.speedMultiplier);
          const float engageCooldown = isPerchSwarm
            ? Swarm::ComputeSwarmEngageCooldown(
                i, totalCount, profile->config.perch.params.detonateCount, plan.flightSeed)
            : 0.0f;

          pendingSwarmSiblings_.push_back(PendingSwarmSibling{
            .projectile = launched,
            .shooter = burst.shooterHandle,
            .fallbackVelocity = fallbackVel,
            .speedMultiplier = plan.speedMultiplier,
            .animationPhaseOffset = plan.animationPhaseOffset,
            .animationSpeedScale = plan.animationSpeedScale,
            .launchDelayOffset = plan.launchDelayOffset,
            .engageCooldown = engageCooldown,
            .swarmSeed = plan.flightSeed,
            .castPower = burst.castPower,
            .perchSwarm = isPerchSwarm
          });

          if (const auto launchedProj = launched.get()) {
            ProjectileHooks::EnsureActorCause(*launchedProj, nullptr, *caster);
            if (launchedProj->IsMissileProjectile()) {
              TryTrack(launchedProj.get(), launched, playerCombatTarget);
            }
          }
        }
      }
    }

    // Advances per-(target, elementProfile) perch stacks and queues detonations once threshold + delay complete.
    void UpdatePerchGroups(float delta)
    {
      if (!operational_ || !std::isfinite(delta) || delta < 0.0f) {
        return;
      }

      struct GroupStats
      {
        std::uint32_t                                             count{ 0u };
        RE::ActorHandle                                           targetHandle{};
        std::vector<Swarm::PerchMemberAttribution>                members{};
        std::unordered_map<std::uint32_t, RE::ObjectRefHandle>    casterHandles{};
      };

      std::unordered_map<std::uint64_t, GroupStats> activeCounts;
      for (const auto& [birdKey, bird] : birds_) {
        if (!bird.perched) {
          continue;
        }
        const auto target = bird.targetHandle.get();
        if (!target) {
          continue;
        }
        const std::uint64_t groupKey = MakePerchGroupKey(target->GetFormID(), bird.projectileBaseId);
        auto& stats = activeCounts[groupKey];
        ++stats.count;
        if (!stats.targetHandle) {
          stats.targetHandle = bird.targetHandle;
        }
        std::uint32_t casterId = 0u;
        if (const auto shooter = bird.shooterHandle.get()) {
          casterId = shooter->GetFormID();
          if (casterId != 0u) {
            stats.casterHandles.try_emplace(casterId, bird.shooterHandle);
          }
        }
        stats.members.push_back(Swarm::PerchMemberAttribution{
          .casterFormId = casterId,
          .handleKey = birdKey,
          .castPower = bird.castPower,
          .perchElapsed = bird.perchElapsed
        });
      }

      // Drop stale groups that no longer have any perched projectiles.
      for (auto it = perchGroups_.begin(); it != perchGroups_.end(); ) {
        if (!activeCounts.contains(it->first)) {
          it = perchGroups_.erase(it);
        } else {
          ++it;
        }
      }

      std::vector<std::uint64_t> detonatingGroups;
      for (const auto& [groupKey, stats] : activeCounts) {
        const RE::FormID profileId = static_cast<RE::FormID>(groupKey & 0xFFFFFFFFull);
        const auto* profile = settings_.FindProfile(profileId);
        if (!profile || !profile->config.perch.params.enabled) {
          continue;
        }
        const auto& perchCfg = profile->config.perch.params;
        auto& state = perchGroups_[groupKey];
        const auto step = Swarm::StepPerchGroup(
          state,
          stats.count,
          perchCfg.detonateCount,
          perchCfg.detonateDelay,
          delta);

        if (step.detonateNow) {
          const auto attribution = Swarm::SelectPerchDetonationAttribution(stats.members);
          RE::ObjectRefHandle attributedCaster{};
          if (attribution.casterFormId != 0u) {
            if (const auto casterIt = stats.casterHandles.find(attribution.casterFormId);
                casterIt != stats.casterHandles.end()) {
              attributedCaster = casterIt->second;
            }
          }
          pendingDetonations_.push_back(PendingDetonation{
            .targetHandle = stats.targetHandle,
            .casterHandle = attributedCaster,
            .spellFormId = profile->perchDetonateSpellFormId,
            .explosionFormId = profile->perchDetonateExplosionFormId,
            .radius = perchCfg.detonateRadius,
            .castPower = attribution.castPower
          });
          detonatingGroups.push_back(groupKey);
          perchGroups_.erase(groupKey);
        } else {
          for (auto& [_, bird] : birds_) {
            if (!bird.perched || bird.projectileBaseId != profileId) {
              continue;
            }
            const auto target = bird.targetHandle.get();
            if (target && MakePerchGroupKey(target->GetFormID(), bird.projectileBaseId) == groupKey) {
              bird.perchArmed = step.armed;
            }
          }
        }
      }

      if (!detonatingGroups.empty()) {
        for (auto it = birds_.begin(); it != birds_.end(); ) {
          bool eraseBird = false;
          if (it->second.perched) {
            if (const auto target = it->second.targetHandle.get()) {
              const std::uint64_t gKey = MakePerchGroupKey(target->GetFormID(), it->second.projectileBaseId);
              eraseBird = std::ranges::find(detonatingGroups, gKey) != detonatingGroups.end();
            }
          }
          if (eraseBird) {
            RestoreBaseMeshVisibility(it->second);
            RestoreProjectileRange(it->second);
            const auto projRef = it->second.projectileHandle.get();
            EmitBirdEvent(
              it->second,
              projRef ? projRef->AsProjectile() : nullptr,
              FirebirdEventType_Finished,
              FirebirdFinishReason_ImpactOrDestroyed);
            pendingKills_.push_back(it->second.projectileHandle);
            it = birds_.erase(it);
          } else {
            ++it;
          }
        }
        SyncActiveCount();
      }
    }

    // Executes queued perch detonations on the main thread (visual/force Explosion + instant AoE SpellItem).
    void FlushPerchDetonations()
    {
      if (!operational_ || pendingDetonations_.empty()) {
        pendingDetonations_.clear();
        return;
      }

      std::vector<PendingDetonation> batch;
      batch.swap(pendingDetonations_);

      for (const auto& det : batch) {
        const auto targetRef = det.targetHandle.get();
        auto* target = targetRef ? targetRef.get() : nullptr;
        if (!target || target->IsDeleted() || target->IsDisabled() || !target->GetParentCell()) {
          continue;
        }

        const auto shooterRef = det.casterHandle.get();
        auto* caster = shooterRef ? shooterRef->As<RE::Actor>() : nullptr;

        const auto aimVec = Targeting::ComputeAimPoint(target);
        const RE::NiPoint3 blastPos{ aimVec.x, aimVec.y, aimVec.z };

        if (det.explosionFormId != 0) {
          if (auto* explBase = RE::TESForm::LookupByID<RE::BGSExplosion>(det.explosionFormId)) {
            if (const auto placed = target->PlaceObjectAtMe(explBase, false)) {
              placed->SetPosition(blastPos);
              if (auto* expl = placed->As<RE::Explosion>(); expl && caster) {
                expl->GetExplosionRuntimeData().actorOwner = caster->GetHandle();
                ProjectileHooks::EnsureActorCause(*expl, nullptr, *caster);
              }
            }
          }
        }

        if (det.spellFormId != 0 && caster && !caster->IsDeleted() && !caster->IsDisabled()) {
          auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(det.spellFormId);
          auto* magicCaster = caster->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
          if (spell && magicCaster) {
            std::vector<RE::ActorHandle> victims;
            const auto addVictim = [&](RE::Actor* candidate) {
              if (!candidate || candidate->IsDeleted() || candidate->IsDisabled() || candidate->IsDead()) {
                return;
              }
              if (candidate->GetFormID() == caster->GetFormID()) {
                return;
              }
              const auto handle = candidate->GetHandle();
              if (handle && std::ranges::find(victims, handle) == victims.end()) {
                victims.push_back(handle);
              }
            };

            addVictim(target);

            if (auto* tes = RE::TES::GetSingleton(); tes && det.radius > 0.0f) {
              const float radiusSq = det.radius * det.radius;
              tes->ForEachReferenceInRange(target, det.radius, [&](RE::TESObjectREFR* ref) {
                if (!ref || ref->GetFormType() != RE::FormType::ActorCharacter) {
                  return RE::BSContainer::ForEachResult::kContinue;
                }
                auto* actor = ref->As<RE::Actor>();
                if (!actor || actor == caster || actor == target || actor->IsDead() ||
                    actor->IsDeleted() || actor->IsDisabled()) {
                  return RE::BSContainer::ForEachResult::kContinue;
                }
                if (blastPos.GetSquaredDistance(actor->GetPosition()) <= radiusSq &&
                    Targeting::IsHostileRelation(actor, caster)) {
                  addVictim(actor);
                }
                return RE::BSContainer::ForEachResult::kContinue;
              });
            }

            const float power = (std::isfinite(det.castPower) && det.castPower > 0.0f) ? det.castPower : 1.0f;
            for (const auto& victimHandle : victims) {
              if (const auto victim = victimHandle.get()) {
                if (!victim->IsDeleted() && !victim->IsDisabled() && !victim->IsDead()) {
                  magicCaster->CastSpellImmediate(spell, false, victim.get(), power, false, 0.0f, caster);
                }
              }
            }
          }
        }
      }
    }

    // Launch trail projectiles after the flight step has finished iterating the manager snapshot.
    void FlushFireTrail()
    {
      if (!operational_ || pendingDrops_.empty()) {
        pendingDrops_.clear();
        return;
      }

      std::vector<PendingFireDrop> batch;
      batch.swap(pendingDrops_);

      for (const auto& drop : batch) {
        const auto projectile = drop.projectileHandle.get();
        auto* cell = projectile ? FindFireTrailCell(*projectile, drop.samplePosition) : nullptr;
        if (!cell) {
          continue;
        }

        const auto shooterRef = drop.shooterHandle.get();
        auto* shooter = shooterRef ? shooterRef->As<RE::Actor>() : nullptr;
        if (!shooter || shooter->IsDisabled() || shooter->IsDeleted() || !shooter->GetParentCell()) {
          continue;
        }

        auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(drop.spellFormId);
        if (!spell) {
          continue;
        }
        const auto* avEffect = spell->GetAVEffect();
        const auto* base = avEffect ? avEffect->data.projectileBase : nullptr;
        if (!base) {
          continue;
        }

        const float groundDistance = ObstacleAvoidance::ProbeGroundDistanceBelow(
          cell, drop.samplePosition, kFireTrailProbeDepth, projectile.get(), shooter);
        const float clearance = std::max(kFireTrailLaunchClearance, base->data.collisionRadius + 8.0f);
        const auto launchPosition = Flight::ComputeFireTrailOrigin(drop.samplePosition, groundDistance, clearance);
        const RE::NiPoint3 origin{ launchPosition.x, launchPosition.y, launchPosition.z };
        const RE::Projectile::ProjectileRot angles{ drop.angles.pitch, drop.angles.yaw };
        RE::Projectile::LaunchData launchData(shooter, origin, angles, spell);
        launchData.parentCell = cell;
        RE::ProjectileHandle launched{};
        RE::Projectile::Launch(&launched, launchData);
        if (const auto dropped = launched.get()) {
          ProjectileHooks::EnsureActorCause(*dropped, projectile.get(), *shooter);
        }
#ifdef FIREBIRD_DIAGNOSTICS
        logger::debug(
          "Firebird: fireTrail drop {} spell={:08X} cell={:08X} at ({:.1f}, {:.1f}, {:.1f})",
          launched ? "launched" : "launch failed",
          drop.spellFormId,
          cell->GetFormID(),
          origin.x,
          origin.y,
          origin.z);
#endif
      }
    }

    // Must run on the main thread, outside Projectile::UpdateImpl.
    void FlushExpiredKills()
    {
      if (pendingKills_.empty()) {
        return;
      }

      std::vector<RE::ObjectRefHandle> batch;
      batch.swap(pendingKills_);
      std::ranges::sort(batch, {}, &RE::ObjectRefHandle::native_handle);
      const auto duplicates = std::ranges::unique(batch);
      batch.erase(duplicates.begin(), duplicates.end());

      for (const auto& handle : batch) {
        FinishProjectile(handle);
      }
    }

    // Must run strictly on the main thread from FrameUpdate (outside Havok physics step).
    void UpdateNavigation(float delta)
    {
      if (!operational_ || birds_.empty()) {
        return;
      }

      for (auto& [_, bird] : birds_) {
        const auto* profile = settings_.FindProfile(bird.projectileBaseId);
        if (!profile) {
          continue;
        }
        const auto& avoidCfg = profile->config.avoidance;
        const auto phase = bird.controller.Phase();
        if (bird.perched || !avoidCfg.enabled || phase == Flight::FlightPhase::Finished) {
          bird.steeringDir.reset();
          bird.avoidingObstacle = false;
          bird.urgentGroundPullUp = false;
          continue;
        }

        const auto projRef = bird.projectileHandle.get();
        auto* proj = projRef ? projRef->AsProjectile() : nullptr;
        if (!proj || IsProjectileFinished(proj->GetProjectileRuntimeData())) {
          bird.steeringDir.reset();
          bird.avoidingObstacle = false;
          bird.urgentGroundPullUp = false;
          continue;
        }

        const auto shooterRef = bird.shooterHandle.get();
        auto* shooter = shooterRef ? shooterRef->As<RE::Actor>() : nullptr;

        const auto& runtime = proj->GetProjectileRuntimeData();
        const auto pos = proj->GetPosition();
        const Flight::Vec3 birdPos{ pos.x, pos.y, pos.z };
        const Flight::Vec3 vel{ runtime.linearVelocity.x, runtime.linearVelocity.y, runtime.linearVelocity.z };
        const float speed = vel.Length();
        const Flight::Vec3 birdDir =
          vel.Normalized().value_or(Flight::DirectionFromAngles(bird.lastYaw, bird.lastPitch));
        const float turnRate = bird.overrideTurnRateDegPerSec.value_or(profile->config.flight.turnRateDegPerSec);

        // During Launch, run ground-skim protection only (never enemy homing) so downward casts level out above terrain.
        if (phase == Flight::FlightPhase::Launch) {
          if (bird.navTargetFormId != 0) {
            bird.navTargetFormId = 0;
            bird.navState.Reset(true);
          }
          const auto nav = ObstacleAvoidance::UpdateGroundClearanceOnly(
            proj,
            shooter,
            birdPos,
            birdDir,
            speed,
            avoidCfg,
            bird.navState,
            delta,
            bird.skyCast,
            &bird.groundSkimLatched);
          bird.steeringDir = nav.steerDirection;
          bird.avoidingObstacle = nav.avoiding;
          bird.urgentGroundPullUp = nav.urgentGroundPullUp;
          continue;
        }

        const auto targetRef = bird.targetHandle.get();
        auto* target = targetRef ? targetRef.get() : nullptr;
        if (!target) {
          if (bird.navTargetFormId != 0) {
            bird.navTargetFormId = 0;
            bird.navState.Reset(true);
          }
          if (bird.returningToPlayer) {
            bird.navState.ClearPath();
            bird.navState.cachedSafePatrolPoint.reset();
            bird.steeringDir.reset();
            bird.avoidingObstacle = false;
            bird.urgentGroundPullUp = false;
            continue;
          }
          if (bird.patrolPoint && shooter) {
            const auto casterPos = shooter->GetPosition();
            const Flight::Vec3 playerVec{ casterPos.x, casterPos.y, casterPos.z };
            const bool outdoors = IsOutdoors(*shooter);
            const auto& flightCfg = profile->config.flight;
            const bool isGuardian = bird.guardianEffect != 0;
            float orbitRadius = isGuardian
              ? bird.guardianOrbitRadius.value_or(flightCfg.guardianOrbitRadius)
              : flightCfg.patrolOrbitRadius;
            float outdoorHeight = isGuardian
              ? bird.guardianOutdoorHeight.value_or(flightCfg.patrolOutdoorHeight)
              : flightCfg.patrolOutdoorHeight;
            float indoorHeight = isGuardian
              ? bird.guardianIndoorHeight.value_or(flightCfg.patrolIndoorHeight)
              : flightCfg.patrolIndoorHeight;
            if (!isGuardian && IsPerchSwarmProfile(profile->config)) {
              const auto env = Swarm::ComputeSwarmAmbientOrbit(
                bird.swarmSeed, bird.controller.Elapsed(), orbitRadius, outdoorHeight, indoorHeight);
              orbitRadius = env.orbitRadius;
              outdoorHeight = env.outdoorHeight;
              indoorHeight = env.indoorHeight;
            }

            const Flight::Vec3 safePatrol = ObstacleAvoidance::ComputeSafePatrolPoint(
              proj,
              shooter,
              birdPos,
              playerVec,
              outdoors,
              orbitRadius,
              outdoorHeight,
              indoorHeight,
              avoidCfg,
              bird.navState,
              delta);
            bird.patrolPoint = safePatrol;

            const auto nav = ObstacleAvoidance::UpdateBirdNavigation(
              proj,
              shooter,
              nullptr,
              birdPos,
              birdDir,
              speed,
              turnRate,
              playerVec,
              safePatrol,
              avoidCfg,
              bird.navState,
              delta,
              false,
              outdoors ? nullptr : &bird.groundSkimLatched);
            bird.steeringDir = nav.steerDirection;
            bird.avoidingObstacle = nav.avoiding;
            bird.urgentGroundPullUp = nav.urgentGroundPullUp;
            continue;
          }

          const auto nav = ObstacleAvoidance::UpdateGroundClearanceOnly(
            proj, shooter, birdPos, birdDir, speed, avoidCfg, bird.navState, delta,
            bird.skyCast, &bird.groundSkimLatched);
          bird.steeringDir = nav.steerDirection;
          bird.avoidingObstacle = nav.avoiding;
          bird.urgentGroundPullUp = nav.urgentGroundPullUp;
          continue;
        }

        if (target->GetFormID() != bird.navTargetFormId) {
          bird.navTargetFormId = target->GetFormID();
          bird.navState.Reset(true);
          bird.steeringDir.reset();
          bird.avoidingObstacle = false;
          bird.urgentGroundPullUp = false;
        }

        const auto feetPt = target->GetPosition();
        const Flight::Vec3 targetFeetPos{ feetPt.x, feetPt.y, feetPt.z };
        const Flight::Vec3 rawAim = Targeting::ComputeAimPoint(target);

        const auto nav = ObstacleAvoidance::UpdateBirdNavigation(
          proj,
          shooter,
          target,
          birdPos,
          birdDir,
          speed,
          turnRate,
          targetFeetPos,
          rawAim,
          avoidCfg,
          bird.navState,
          delta,
          bird.skyCast,
          &bird.groundSkimLatched);

        bird.steeringDir = nav.steerDirection;
        bird.avoidingObstacle = nav.avoiding;
        bird.urgentGroundPullUp = nav.urgentGroundPullUp;
      }
    }

    // Must run on the main thread in FrameUpdate BEFORE EmitGhostTrails so silhouettes
    // capture the freshly updated projectile pose.
    void AnimateProjectiles(float delta)
    {
      if (!operational_ || birds_.empty() || !std::isfinite(delta) || delta < 0.0f) {
        return;
      }

      std::optional<Flight::WingFlapFrame> wingFrame;
      for (auto& [_, bird] : birds_) {
        const auto* profile = settings_.FindProfile(bird.projectileBaseId);
        if (!profile) {
          continue;
        }
        const auto& wingCfg = profile->config.wingAnimation;
        if (!bird.animator.IsEnabled(wingCfg)) {
          continue;
        }

        const auto ref = bird.projectileHandle.get();
        auto* proj = ref ? ref->AsProjectile() : nullptr;
        if (!proj || IsProjectileFinished(proj->GetProjectileRuntimeData())) {
          continue;
        }

        const Flight::WingFlapFrame* frame = nullptr;
        if (wingCfg.params.enabled) {
          if (!wingFrame) {
            wingFrame.emplace(delta);
          }
          frame = &*wingFrame;
        }
        const AnimationState animState{
          .perched = bird.perched,
          .armed = bird.perchArmed,
          .phaseOffset = bird.animationPhaseOffset,
          .speedScale = bird.animationSpeedScale
        };
        bird.animator.Update(*proj, *profile, bird.controller, frame, bird.lastPitch, bird.lastYawRate, animState);
      }
    }

    // Must run strictly on the main thread from FrameUpdate after scene pose sync.
    void EmitGhostTrails(Silhouettes::SilhouettePoolManager& silhouettes, double gameTime)
    {
      if (!operational_ || birds_.empty()) {
        return;
      }

      const auto& limits = settings_.Limits();
      Coverage::CloneBudget budget{ limits.clonesPerFrame, limits.cloneBudgetMs };

      for (auto& [birdKey, bird] : birds_) {
        const auto* profile = settings_.FindProfile(bird.projectileBaseId);
        if (!profile) {
          continue;
        }
        const auto& ghostCfg = profile->config.ghostTrail;
        const auto ref = bird.projectileHandle.get();
        auto* proj = ref ? ref->AsProjectile() : nullptr;
        if (!proj || IsProjectileFinished(proj->GetProjectileRuntimeData())) {
          RestoreBaseMeshVisibility(bird);
          if (!ghostCfg.enabled) {
            silhouettes.DetachPhantomsForBird(birdKey);
          }
          continue;
        }

        auto* root3d = proj->Get3D(false);
        auto* rootNode = root3d ? root3d->AsNode() : nullptr;
        if (bird.perched || !ghostCfg.enabled) {
          RestoreBaseMeshVisibility(bird);
          silhouettes.DetachPhantomsForBird(birdKey);
          continue;
        }
        if (!rootNode) {
          continue;
        }

        if (bird.baseMeshHiddenByFirebird && !profile->config.wingAnimation.params.enabled) {
          RE::NiUpdateData updateData{ 0.0f, RE::NiUpdateData::Flag::kNone };
          rootNode->Update(updateData);
        }

        if (ghostCfg.mode == Coverage::GhostTrailMode::SmoothPhantom) {
          silhouettes.UpdateSmoothPhantom(
            birdKey,
            bird.projectileBaseId,
            rootNode,
            gameTime,
            ghostCfg.phantomCount,
            ghostCfg.phantomBaseDelay,
            ghostCfg.phantomDelayStep,
            ghostCfg.phantomFadeOut,
            ghostCfg.poolSlots,
            ghostCfg.gradient,
            limits.totalSlots,
            budget);
        } else {
          // Switching live from SmoothPhantom -> Stepped clears active smooth echoes immediately.
          silhouettes.DetachPhantomsForBird(birdKey);

          if (bird.ghostCadence.ConsumeDue(gameTime, ghostCfg.interval)) {
            silhouettes.TryEmit(
              bird.projectileBaseId,
              rootNode,
              gameTime,
              ghostCfg.lifetime,
              ghostCfg.poolSlots,
              ghostCfg.gradient,
              limits.totalSlots,
              budget,
              birdKey);
          }
        }

        const bool shouldHide = ghostCfg.hideBaseMesh &&
          silhouettes.HasVisibleGhostForBird(birdKey, bird.projectileBaseId);
        if (shouldHide) {
          rootNode->GetFlags().set(true, RE::NiAVObject::Flag::kHidden);
          bird.baseMeshHiddenByFirebird = true;
        } else if (bird.baseMeshHiddenByFirebird) {
          rootNode->GetFlags().set(false, RE::NiAVObject::Flag::kHidden);
          bird.baseMeshHiddenByFirebird = false;
        }
      }
    }

    void PruneInvalid()
    {
      for (auto it = birds_.begin(); it != birds_.end(); ) {
        const auto ref = it->second.projectileHandle.get();
        auto* proj = ref ? ref->AsProjectile() : nullptr;
        if (!proj || IsProjectileFinished(proj->GetProjectileRuntimeData())) {
          RestoreBaseMeshVisibility(it->second);
          EmitBirdEvent(it->second, proj, FirebirdEventType_Finished, FirebirdFinishReason_ImpactOrDestroyed);
          it = birds_.erase(it);
        } else {
          ++it;
        }
      }
      SyncActiveCount();

      for (auto it = swarmBurstHandled_.begin(); it != swarmBurstHandled_.end(); ) {
        const bool stillTracked = birds_.contains(it->first) ||
          std::ranges::any_of(pendingSwarmSiblings_, [key = it->first](const PendingSwarmSibling& s) {
            return s.projectile.native_handle() == key;
          });
        if (stillTracked) {
          ++it;
          continue;
        }
        const auto ref = it->second.get();
        auto* proj = ref ? ref->AsProjectile() : nullptr;
        if (!proj || IsProjectileFinished(proj->GetProjectileRuntimeData())) {
          it = swarmBurstHandled_.erase(it);
        } else {
          ++it;
        }
      }
    }

    [[nodiscard]] std::size_t ActiveCount() const noexcept
    {
      return activeBirdCount_.load(std::memory_order_acquire);
    }

    [[nodiscard]] std::size_t PendingDropCount() const noexcept
    {
      return pendingDrops_.size();
    }

  private:
    static constexpr float       kTargetRescanIntervalSeconds = 0.15f;
    static constexpr float       kFireTrailProbeDepth = 4096.0f;
    static constexpr float       kFireTrailLaunchClearance = 32.0f;
    static constexpr std::size_t kMaxPendingDrops = 64;
    static constexpr std::size_t kMaxSwarmButterfliesPerCaster = 36;
    static constexpr float       kSwarmEngageDispatchGapSeconds = 0.30f;

    struct PendingFireDrop
    {
      RE::ObjectRefHandle projectileHandle{};
      RE::ObjectRefHandle shooterHandle{};
      RE::FormID          spellFormId{};
      Flight::Vec3        samplePosition{};
      Flight::EulerAngles angles{};
    };

    struct PendingSwarmBurst
    {
      RE::ObjectRefHandle        shooterHandle{};
      RE::FormID                 spellFormId{};
      RE::FormID                 projectileBaseId{};
      Flight::Vec3               origin{};
      Flight::EulerAngles        angles{};
      RE::MagicSystem::CastingSource castingSource{ RE::MagicSystem::CastingSource::kInstant };
      float                      castPower{ 1.0f };
      float                      castScale{ 1.0f };
      std::uint32_t              castSeed{ 0u };
    };

    struct PendingSwarmSibling
    {
      RE::ProjectileHandle projectile{};
      RE::ObjectRefHandle  shooter{};
      Flight::Vec3         fallbackVelocity{};
      float                speedMultiplier{ 1.0f };
      float                animationPhaseOffset{ 0.0f };
      float                animationSpeedScale{ 1.0f };
      float                launchDelayOffset{ 0.0f };
      float                engageCooldown{ 0.0f };
      std::uint32_t        swarmSeed{ 0u };
      float                castPower{ 1.0f };
      bool                 perchSwarm{ false };
    };

    struct PendingDetonation
    {
      RE::ActorHandle     targetHandle{};
      RE::ObjectRefHandle casterHandle{};
      RE::FormID          spellFormId{};
      RE::FormID          explosionFormId{};
      float               radius{ Swarm::kDefaultDetonateRadius };
      float               castPower{ 1.0f };
    };

    struct PendingGuardian
    {
      RE::ProjectileHandle projectile{};
      RE::ActorHandle      caster{};
      RE::FormID           effect{};
      RE::FormID           profile{};
      RE::FormID           quotaGlobalId{};
      float                enemyRadius{ Guardian::kEnemyRadius };
      std::optional<float> orbitRadius{};
      std::optional<float> waitingSpeed{};
      std::optional<float> outdoorHeight{};
      std::optional<float> indoorHeight{};
    };

    struct PendingGuidedLaunch
    {
      RE::ProjectileHandle                    projectile{};
      RE::ActorHandle                         caster{};
      RE::ActorHandle                         forcedTarget{};
      std::optional<float>                    overrideTurnRateDegPerSec{};
      std::optional<float>                    overrideSpeed{};
      std::optional<Flight::PlayerFlightMode> overrideFlightMode{};
    };

    struct ActiveBird
    {
      RE::ObjectRefHandle                     projectileHandle{};
      RE::ObjectRefHandle                     shooterHandle{};
      RE::ActorHandle                         targetHandle{};
      RE::FormID                              projectileFormId{};
      RE::FormID                              projectileBaseId{};
      RE::FormID                              navTargetFormId{};
      RE::FormID                              guardianEffect{};
      RE::FormID                              quotaGlobalId{};
      RE::FormID                              lastNotifiedTargetId{};
      float                                   guardianEnemyRadius{ Guardian::kEnemyRadius };
      std::optional<float>                    guardianOrbitRadius{};
      std::optional<float>                    guardianWaitingSpeed{};
      std::optional<float>                    guardianOutdoorHeight{};
      std::optional<float>                    guardianIndoorHeight{};
      std::optional<float>                    overrideTurnRateDegPerSec{};
      std::optional<float>                    overrideSpeed{};
      std::optional<Flight::PlayerFlightMode> overrideFlightMode{};
      Flight::FlightController                controller{};
      Flight::ExtendedFlightRange             extendedRange{};
      ProjectileAnimator                      animator{};
      Flight::FireTrailTracker                fireTrail{};
      Coverage::GhostCadence                  ghostCadence{};
      Navigation::AvoidanceState              navState{};
      std::optional<Flight::Vec3>             steeringDir{};
      std::optional<Flight::Vec3>             patrolPoint{};
      float                                   targetRescanCooldown{};
      float                                   lastPitch{};
      float                                   lastYaw{};
      float                                   lastYawRate{};
      float                                   castPower{ 1.0f };
      float                                   speedMultiplier{ 1.0f };
      float                                   animationPhaseOffset{ 0.0f };
      float                                   animationSpeedScale{ 1.0f };
      float                                   launchDelayOffset{ 0.0f };
      float                                   engageCooldown{ 0.0f };
      std::uint32_t                           engageAttempt{ 0u };
      std::uint32_t                           swarmSeed{ 0u };
      float                                   perchElapsed{ 0.0f };
      std::uint32_t                           perchSlot{ 0u };
      bool                                    avoidingObstacle{ false };
      bool                                    urgentGroundPullUp{ false };
      bool                                    groundSkimLatched{ false };
      bool                                    skyCast{ false };
      bool                                    huntingForPlayer{ false };
      bool                                    hasBirdSlot{ false };
      bool                                    suppressCollisions{ false };
      bool                                    returningToPlayer{ false };
      bool                                    perchManaged{ false };
      bool                                    perched{ false };
      bool                                    perchArmed{ false };
      bool                                    baseMeshHiddenByFirebird{ false };
    };

    static constexpr std::uint64_t MakePerchGroupKey(RE::FormID targetId, RE::FormID profileId) noexcept
    {
      return (static_cast<std::uint64_t>(targetId) << 32u) | static_cast<std::uint64_t>(profileId);
    }

    static bool IsPerchSwarmProfile(const Config::ProjectileProfile& cfg) noexcept
    {
      return cfg.perch.params.enabled && cfg.swarm.count > Swarm::kMinSwarmCount;
    }

    static bool IsSwarmCasterActive(const RE::Actor* caster)
    {
      if (!caster || caster->IsDead() || caster->IsDisabled() || caster->IsDeleted()) {
        return false;
      }
      const auto* cell = caster->GetParentCell();
      return cell && cell->IsAttached();
    }

    [[nodiscard]] std::uint32_t CountCommittedButterflies(
      RE::FormID    targetId,
      RE::FormID    profileId,
      std::uint32_t excludeKey = 0u) const noexcept
    {
      std::uint32_t total = 0u;
      for (const auto& [key, other] : birds_) {
        if (key == excludeKey || other.projectileBaseId != profileId || !other.targetHandle) {
          continue;
        }
        if (const auto t = other.targetHandle.get(); t && t->GetFormID() == targetId) {
          ++total;
        }
      }
      return total;
    }

    [[nodiscard]] std::uint32_t CountPerchedButterflies(
      RE::FormID targetId,
      RE::FormID profileId) const noexcept
    {
      std::uint32_t total = 0u;
      for (const auto& [_, other] : birds_) {
        if (!other.perched || other.projectileBaseId != profileId || !other.targetHandle) {
          continue;
        }
        if (const auto t = other.targetHandle.get(); t && t->GetFormID() == targetId) {
          ++total;
        }
      }
      return total;
    }

    static float EstimateActorRadius(const RE::Actor& target) noexcept
    {
      const auto bMin = target.GetBoundMin();
      const auto bMax = target.GetBoundMax();
      const float dx = std::abs(bMax.x - bMin.x);
      const float dy = std::abs(bMax.y - bMin.y);
      const float halfExtent = 0.25f * (dx + dy);
      if (std::isfinite(halfExtent) && halfExtent > 8.0f) {
        return std::clamp(halfExtent, 18.0f, 120.0f);
      }
      return 24.0f;
    }

    static Swarm::PerchPose ComputePerchPoseForActor(
      RE::Actor&    target,
      std::uint32_t slotIndex,
      float         surfaceOffset)
    {
      static constexpr const char* kPrimaryBones[8] = {
        "NPC Spine2 [Spn2]",
        "NPC R UpperArm [RUar]",
        "NPC L UpperArm [LUar]",
        "NPC Head [Head]",
        "NPC Spine2 [Spn2]",
        "NPC Spine1 [Spn1]",
        "NPC Spine [Spn0]",
        "NPC Pelvis [Pelv]"
      };
      static constexpr const char* kAltBones[8] = {
        "NPC Spine2",
        "NPC R UpperArm",
        "NPC L UpperArm",
        "NPC Head",
        "NPC Spine2",
        "NPC Spine1",
        "NPC Spine",
        "NPC Pelvis"
      };

      const auto pos = target.GetPosition();
      const Flight::Vec3 actorPos{ pos.x, pos.y, pos.z };
      const float actorYaw = target.GetAngle().z;

      const std::size_t idx = slotIndex % 8u;
      RE::NiAVObject* bone = target.GetNodeByName(RE::BSFixedString(kPrimaryBones[idx]));
      if (!bone) {
        bone = target.GetNodeByName(RE::BSFixedString(kAltBones[idx]));
      }
      if (bone) {
        const auto& wp = bone->world.translate;
        if (std::isfinite(wp.x) && std::isfinite(wp.y) && std::isfinite(wp.z)) {
          return Swarm::ComputeBonePerchPose(
            slotIndex,
            Flight::Vec3{ wp.x, wp.y, wp.z },
            actorPos,
            actorYaw,
            surfaceOffset);
        }
      }

      return Swarm::ComputeFallbackPerchPose(
        slotIndex,
        actorPos,
        actorYaw,
        target.GetHeight(),
        EstimateActorRadius(target),
        surfaceOffset);
    }

    [[nodiscard]] std::uint32_t AllocatePerchSlot(RE::FormID targetId) const noexcept
    {
      std::uint32_t usedMask = 0u;
      std::uint32_t totalOnTarget = 0u;
      for (const auto& [_, other] : birds_) {
        if (!other.perched) {
          continue;
        }
        const auto otherTarget = other.targetHandle.get();
        if (!otherTarget || otherTarget->GetFormID() != targetId) {
          continue;
        }
        ++totalOnTarget;
        if (other.perchSlot < 32u) {
          usedMask |= (1u << other.perchSlot);
        }
      }
      for (std::uint32_t slot = 0u; slot < 32u; ++slot) {
        if ((usedMask & (1u << slot)) == 0u) {
          return slot;
        }
      }
      return totalOnTarget;
    }

    static FirebirdFinishReason MapFinishReason(Flight::FinishReason reason) noexcept
    {
      switch (reason) {
        case Flight::FinishReason::Expired:
          return FirebirdFinishReason_Expired;
        case Flight::FinishReason::NoTargetTimeout:
          return FirebirdFinishReason_NoTargetTimeout;
        case Flight::FinishReason::Stopped:
          return FirebirdFinishReason_Stopped;
        default:
          return FirebirdFinishReason_None;
      }
    }

    void EmitBirdEvent(
      const ActiveBird&    bird,
      const RE::Projectile* projectile,
      FirebirdEventType    type,
      FirebirdFinishReason finishReason)
    {
      if (!eventBus_.HasSubscribers()) {
        return;
      }

      FirebirdProjectileEvent evt{};
      evt.structSize = sizeof(FirebirdProjectileEvent);
      evt.type = static_cast<std::uint32_t>(type);
      evt.finishReason = static_cast<std::uint32_t>(finishReason);
      evt.projectileRefHandle = bird.projectileHandle.native_handle();
      evt.projectileFormId = bird.projectileFormId;
      evt.projectileBaseId = bird.projectileBaseId;
      if (const auto shooter = bird.shooterHandle.get()) {
        evt.casterFormId = shooter->GetFormID();
      }
      if (const auto target = bird.targetHandle.get()) {
        evt.targetFormId = target->GetFormID();
      }
      if (projectile) {
        const auto pos = projectile->GetPosition();
        evt.posX = pos.x;
        evt.posY = pos.y;
        evt.posZ = pos.z;
      }
      evt.elapsedSec = bird.controller.Elapsed();

      eventBus_.Enqueue(evt);
    }

    void NotifyTargetChangeIfNeeded(ActiveBird& bird, const RE::Projectile* projectile)
    {
      if (!eventBus_.HasSubscribers()) {
        return;
      }
      RE::FormID currentTargetId = 0;
      if (const auto target = bird.targetHandle.get()) {
        currentTargetId = target->GetFormID();
      }
      if (currentTargetId != bird.lastNotifiedTargetId) {
        bird.lastNotifiedTargetId = currentTargetId;
        EmitBirdEvent(bird, projectile, FirebirdEventType_TargetChanged, FirebirdFinishReason_None);
      }
    }

    static bool IsProjectileFinished(const RE::Projectile::PROJECTILE_RUNTIME_DATA& runtime) noexcept
    {
      return runtime.flags.any(RE::Projectile::Flags::kProcessedImpacts, RE::Projectile::Flags::kDestroyed);
    }

    static bool IsPlayerPatrol(const RE::Actor* caster, Flight::PlayerFlightMode mode) noexcept
    {
      return mode == Flight::PlayerFlightMode::Patrol && caster && caster->IsPlayerRef();
    }

    static bool IsOutdoors(const RE::TESObjectREFR& ref)
    {
      const auto* cell = ref.GetParentCell();
      return cell && cell->IsExteriorCell();
    }

    void SyncActiveCount() noexcept
    {
      activeBirdCount_.store(birds_.size(), std::memory_order_release);
    }

    static void RestoreBaseMeshVisibility(ActiveBird& bird)
    {
      if (!bird.baseMeshHiddenByFirebird) {
        return;
      }
      bird.baseMeshHiddenByFirebird = false;
      const auto ref = bird.projectileHandle.get();
      auto* proj = ref ? ref->AsProjectile() : nullptr;
      auto* root3d = proj ? proj->Get3D(false) : nullptr;
      if (auto* rootNode = root3d ? root3d->AsNode() : nullptr) {
        rootNode->GetFlags().set(false, RE::NiAVObject::Flag::kHidden);
      }
    }

    static void RestoreProjectileRange(ActiveBird& bird)
    {
      if (bird.extendedRange.HasExtension()) {
        const auto ref = bird.projectileHandle.get();
        if (auto* projectile = ref ? ref->AsProjectile() : nullptr) {
          bird.extendedRange.Restore(projectile->GetProjectileRuntimeData().range);
        }
      }
    }

    static void FinishProjectile(const RE::ObjectRefHandle& handle)
    {
      const auto ref = handle.get();
      auto* projectile = ref ? ref->AsProjectile() : nullptr;
      if (projectile && !IsProjectileFinished(projectile->GetProjectileRuntimeData())) {
        projectile->Kill();
      }
    }

    static bool GuardianEffectIsActive(RE::Actor* caster, RE::FormID formId)
    {
      if (!caster || caster->IsDead() || caster->IsDisabled() || caster->IsDeleted() ||
          !caster->GetParentCell()) {
        return false;
      }

      auto* target = caster->GetMagicTarget();
      auto* effect = RE::TESForm::LookupByID<RE::EffectSetting>(formId);
      return target && effect && target->HasMagicEffect(effect);
    }

    void PrunePendingGuardians()
    {
      std::erase_if(pendingGuardians_, [&](const PendingGuardian& pending) {
        const auto projectile = pending.projectile.get();
        if (!projectile || IsProjectileFinished(projectile->GetProjectileRuntimeData())) {
          return true;
        }
        if (const auto caster = pending.caster.get(); GuardianEffectIsActive(caster.get(), pending.effect)) {
          return false;
        }
        pendingKills_.push_back(pending.projectile);
        return true;
      });
    }

    void PrunePendingGuided()
    {
      std::erase_if(pendingGuided_, [](const PendingGuidedLaunch& pending) {
        const auto projectile = pending.projectile.get();
        return !projectile || IsProjectileFinished(projectile->GetProjectileRuntimeData());
      });
    }

    void PrunePendingSwarmSiblings()
    {
      std::erase_if(pendingSwarmSiblings_, [](const PendingSwarmSibling& pending) {
        const auto projectile = pending.projectile.get();
        return !projectile || IsProjectileFinished(projectile->GetProjectileRuntimeData());
      });
    }

    [[nodiscard]] Flight::BirdSlots MeasureBirdSlots(RE::FormID quotaGlobalId = 0u) const
    {
      Flight::BirdSlots slots;
      for (const auto& [key, tracked] : birds_) {
        if (tracked.hasBirdSlot && tracked.quotaGlobalId == quotaGlobalId) {
          slots.Observe(key, tracked.controller.Elapsed(), tracked.patrolPoint.has_value());
        }
      }
      return slots;
    }

    [[nodiscard]] Flight::BirdSlots MeasureAllBirdSlots() const
    {
      Flight::BirdSlots slots;
      for (const auto& [key, tracked] : birds_) {
        if (tracked.hasBirdSlot) {
          slots.Observe(key, tracked.controller.Elapsed(), tracked.patrolPoint.has_value());
        }
      }
      return slots;
    }

    [[nodiscard]] std::size_t CountPendingGuardiansForQuota(RE::FormID quotaGlobalId) const noexcept
    {
      std::size_t count = 0;
      for (const auto& pending : pendingGuardians_) {
        if (pending.quotaGlobalId == quotaGlobalId) {
          ++count;
        }
      }
      return count;
    }

    bool PopNewestPendingGuardianForQuota(RE::FormID quotaGlobalId)
    {
      for (auto it = pendingGuardians_.rbegin(); it != pendingGuardians_.rend(); ++it) {
        if (it->quotaGlobalId == quotaGlobalId) {
          pendingKills_.push_back(it->projectile);
          pendingGuardians_.erase(std::next(it).base());
          return true;
        }
      }
      return false;
    }

    void RetireBird(std::uint32_t key)
    {
      const auto bird = birds_.find(key);
      if (bird == birds_.end()) {
        return;
      }
      RestoreBaseMeshVisibility(bird->second);
      RestoreProjectileRange(bird->second);
      const auto ref = bird->second.projectileHandle.get();
      EmitBirdEvent(
        bird->second,
        ref ? ref->AsProjectile() : nullptr,
        FirebirdEventType_Finished,
        FirebirdFinishReason_RetiredByQuota);
      pendingKills_.push_back(bird->second.projectileHandle);
      birds_.erase(bird);
      SyncActiveCount();
    }

    void EnforceBirdLimit()
    {
      std::vector<RE::FormID> quotaIds{ 0u };
      const auto addQuota = [&quotaIds](RE::FormID id) {
        if (std::ranges::find(quotaIds, id) == quotaIds.end()) {
          quotaIds.push_back(id);
        }
      };
      for (const auto& [_, tracked] : birds_) {
        if (tracked.hasBirdSlot) {
          addQuota(tracked.quotaGlobalId);
        }
      }
      for (const auto& pending : pendingGuardians_) {
        addQuota(pending.quotaGlobalId);
      }

      for (const RE::FormID quotaId : quotaIds) {
        auto slots = MeasureBirdSlots(quotaId);
        const auto limit = settings_.BirdLimitForId(quotaId);
        while (slots.Count() + CountPendingGuardiansForQuota(quotaId) > limit) {
          if (PopNewestPendingGuardianForQuota(quotaId)) {
            continue;
          }
          if (const auto key = slots.KeyToRetire()) {
            RetireBird(*key);
            slots = MeasureBirdSlots(quotaId);
          } else {
            break;
          }
        }
      }
    }

    bool MakeRoomForSwarmButterfly(RE::ObjectRefHandle casterHandle, RE::ObjectRefHandle reservation = {})
    {
      const auto maxGlobal = settings_.Limits().maxActiveBirds;
      std::size_t pendingCount = 0;
      std::size_t casterPendingCount = 0;
      for (const auto& sibling : pendingSwarmSiblings_) {
        if (sibling.projectile.native_handle() != reservation.native_handle()) {
          ++pendingCount;
          if (sibling.perchSwarm && casterHandle && sibling.shooter == casterHandle) {
            ++casterPendingCount;
          }
        }
      }
      while (true) {
        std::size_t casterSwarmCount = casterPendingCount;
        std::optional<std::uint32_t> retireSameCaster{};
        bool sameCasterIdle = false;
        float sameCasterOldest = -1.0f;

        std::optional<std::uint32_t> retireAnySwarm{};
        bool anySwarmIdle = false;
        float anySwarmOldest = -1.0f;

        for (const auto& [key, other] : birds_) {
          if (other.guardianEffect != 0) {
            continue;
          }
          const auto* otherProf = settings_.FindProfile(other.projectileBaseId);
          if (!otherProf || !IsPerchSwarmProfile(otherProf->config)) {
            continue;
          }
          const bool sameCaster = casterHandle && other.shooterHandle == casterHandle;
          if (sameCaster) {
            ++casterSwarmCount;
          }
          if (other.perched) {
            continue;
          }
          const bool isIdle = !other.targetHandle;
          const float age = other.controller.Elapsed();
          const auto better = [](bool candIdle, float candAge, std::uint32_t candKey,
                                 bool curIdle, float curAge, std::optional<std::uint32_t> curKey) {
            if (!curKey) return true;
            if (candIdle != curIdle) return candIdle;
            if (candAge != curAge) return candAge > curAge;
            return candKey < *curKey;
          };
          if (sameCaster && better(isIdle, age, key, sameCasterIdle, sameCasterOldest, retireSameCaster)) {
            retireSameCaster = key;
            sameCasterIdle = isIdle;
            sameCasterOldest = age;
          }
          if (better(isIdle, age, key, anySwarmIdle, anySwarmOldest, retireAnySwarm)) {
            retireAnySwarm = key;
            anySwarmIdle = isIdle;
            anySwarmOldest = age;
          }
        }

        const bool overCasterCap = casterHandle && casterSwarmCount >= kMaxSwarmButterfliesPerCaster;
        const bool overGlobalCap = birds_.size() + pendingGuardians_.size() + pendingCount >= maxGlobal;
        if (!overCasterCap && !overGlobalCap) {
          return true;
        }
        const auto retireKey = overCasterCap ? retireSameCaster : retireAnySwarm;
        if (!retireKey) {
          return false;
        }
        RetireBird(*retireKey);
      }
    }

    bool MakeRoomForPlayerPatrol(bool alreadyTracked = false)
    {
      const auto& limits = settings_.Limits();
      while (true) {
        const auto slots = MeasureBirdSlots(0u);
        const auto pendingDefault = CountPendingGuardiansForQuota(0u);
        const auto birdLimit = settings_.BirdLimitForId(0u);
        const auto otherProjectiles = birds_.size() - (alreadyTracked ? 1u : 0u);
        const bool withinDefaultQuota = slots.Count() + pendingDefault < birdLimit;
        const bool withinGlobalCap = otherProjectiles + pendingGuardians_.size() < limits.maxActiveBirds;
        if (withinDefaultQuota && withinGlobalCap) {
          return true;
        }
        if (!reportedPatrolCapacity_) {
          logger::info(
            "Firebird: bird admission reached capacity (bird limit={}, MaxActiveBirds={})",
            birdLimit,
            limits.maxActiveBirds);
          reportedPatrolCapacity_ = true;
        }
        const auto retireKey = !withinDefaultQuota ? slots.KeyToRetire() : MeasureAllBirdSlots().KeyToRetire();
        if (!retireKey) {
          return false;
        }

        RetireBird(*retireKey);
      }
    }

    static Flight::PlayerFlightBehavior GetPlayerFlightBehavior(
      const RE::Projectile&    projectile,
      const RE::Actor*         caster,
      Flight::PlayerFlightMode mode)
    {
      if (mode == Flight::PlayerFlightMode::Timed || !caster || !caster->IsPlayerRef() ||
          caster->IsDead() || !Targeting::SharesLoadedArea(projectile, *caster)) {
        return {};
      }
      return Flight::EvaluatePlayerFlight(mode, caster->IsInCombat());
    }

    static RE::ActorHandle GetPlayerCombatTarget(RE::Actor& player, std::optional<RE::ActorHandle>& frameTarget)
    {
      // All player casts in this update share the same search over loaded references.
      if (!frameTarget) {
        frameTarget = Targeting::FindNearestHostile(player);
      }
      return *frameTarget;
    }

    static void ClearTarget(ActiveBird& bird)
    {
      bird.targetHandle = {};
      bird.targetRescanCooldown = 0.0f;
      bird.navTargetFormId = 0;
      bird.navState.Reset(true);
      bird.steeringDir.reset();
      bird.avoidingObstacle = false;
      bird.urgentGroundPullUp = false;
    }

    static void ApplyMotion(
      RE::Projectile*            projectile,
      const Flight::Vec3&        linearVelocity,
      const Flight::Vec3&        unitDirection,
      const Flight::EulerAngles& angles) noexcept
    {
      auto& runtime = projectile->GetProjectileRuntimeData();
      runtime.linearVelocity = { linearVelocity.x, linearVelocity.y, linearVelocity.z };

      // Sync unit direction field (+0xF0) only when it already holds a unit vector,
      // matching STB_ProjectileControl's audited Sync3DWithReference behavior.
      const float dirLen = runtime.velocity.Length();
      if (dirLen > 0.99f && dirLen < 1.01f) {
        runtime.velocity = { unitDirection.x, unitDirection.y, unitDirection.z };
      }

      projectile->data.angle.x = angles.pitch;
      projectile->data.angle.z = angles.yaw;
    }

    static RE::TESObjectCELL* FindFireTrailCell(
      const RE::TESObjectREFR& projectile,
      const Flight::Vec3&      position) noexcept
    {
      auto* cell = projectile.GetParentCell();
      if (!cell) {
        return nullptr;
      }

      // The sampled segment can cross an exterior cell boundary before this frame records a drop.
      if (cell->IsExteriorCell()) {
        if (const auto* tes = RE::TES::GetSingleton()) {
          auto* sampleCell = tes->GetCell(RE::NiPoint3{ position.x, position.y, position.z });
          if (sampleCell && sampleCell->IsAttached() &&
              sampleCell->GetRuntimeData().worldSpace == cell->GetRuntimeData().worldSpace) {
            return sampleCell;
          }
        }
      }
      return cell->IsAttached() ? cell : nullptr;
    }

    void QueueFireTrailDrops(
      ActiveBird&            bird,
      const ResolvedProfile& profile,
      const Flight::Vec3&    currentPos,
      float                  yaw)
    {
      const auto& fireCfg = profile.config.fireTrail;
      if (!fireCfg.enabled || profile.fireTrailSpellFormId == 0) {
        bird.fireTrail.SkipTo(currentPos);
        return;
      }

      const auto batch = bird.fireTrail.Advance(currentPos, fireCfg.stepDistance, fireCfg.maxDrops);
      if (batch.count == 0) {
        return;
      }

      const auto downAngles = Flight::StraightDownAngles(yaw);
      for (std::size_t i = 0; i < batch.count; ++i) {
        if (pendingDrops_.size() >= kMaxPendingDrops) {
          break;
        }
        pendingDrops_.push_back(PendingFireDrop{
          .projectileHandle = bird.projectileHandle,
          .shooterHandle = bird.shooterHandle,
          .spellFormId = profile.fireTrailSpellFormId,
          .samplePosition = batch.positions[i],
          .angles = downAngles
        });
      }
    }

    void QueueSwarmBurst(
      RE::Projectile& projectile, const ResolvedProfile& profile, ActiveBird& bird, RE::Actor* caster)
    {
      const auto key = bird.projectileHandle.native_handle();
      if (bird.guardianEffect != 0 || profile.config.swarm.count <= Swarm::kMinSwarmCount ||
          swarmBurstHandled_.contains(key) || !IsSwarmCasterActive(caster)) {
        return;
      }
      const auto& runtime = projectile.GetProjectileRuntimeData();
      const auto* spell = runtime.spell ? runtime.spell->As<RE::SpellItem>() : nullptr;
      if (!spell) {
        // A primary missile can enter the manager before its spell is available.
        return;
      }

      swarmBurstHandled_.emplace(key, bird.projectileHandle);
      ProjectileHooks::EnsureActorCause(projectile, nullptr, *caster);
      if (std::isfinite(runtime.power) && runtime.power > 0.0f) {
        bird.castPower = runtime.power;
      }
      const auto position = projectile.GetPosition();
      const float scale = (std::isfinite(runtime.scale) && runtime.scale > 0.0f) ? runtime.scale : 1.0f;
      pendingSwarmBursts_.push_back(PendingSwarmBurst{
        .shooterHandle = bird.shooterHandle,
        .spellFormId = spell->GetFormID(),
        .projectileBaseId = bird.projectileBaseId,
        .origin = { position.x, position.y, position.z },
        .angles = { bird.lastPitch, bird.lastYaw },
        .castingSource = runtime.castingSource,
        .castPower = bird.castPower,
        .castScale = scale,
        .castSeed = bird.swarmSeed
      });
    }

    void TryTrack(
      RE::Projectile*                 projectile,
      RE::ObjectRefHandle             handle,
      std::optional<RE::ActorHandle>& playerCombatTarget)
    {
      if (birds_.contains(handle.native_handle())) {
        return;
      }
      const auto* base = projectile->GetProjectileBase();
      if (!base) {
        return;
      }

      auto pending = std::ranges::find(pendingGuardians_, handle.native_handle(), [](const PendingGuardian& item) {
        return item.projectile.native_handle();
      });
      const bool hasGuardianReservation = pending != pendingGuardians_.end();
      const bool dedicatedGuardianProj = std::ranges::any_of(settings_.Guardians(), [base](const GuardianBinding& binding) {
        return binding.projectile != nullptr && binding.projectile == base;
      });
      const bool guardian = hasGuardianReservation || dedicatedGuardianProj;

      const auto* profile = guardian ? nullptr : settings_.FindProfile(base->GetFormID());
      if (!profile && !guardian) {
        return;
      }
      const auto& runtime = projectile->GetProjectileRuntimeData();
      if (IsProjectileFinished(runtime) || std::ranges::find(pendingKills_, handle) != pendingKills_.end()) {
        return;
      }

      auto profileId = base->GetFormID();
      if (guardian) {
        // A dedicated guardian projectile restored by the engine has no reservation in this session.
        if (!hasGuardianReservation) {
          pendingKills_.push_back(handle);
          return;
        }
        profileId = pending->profile;
        profile = settings_.FindProfile(profileId);
      }

      auto guidedIt = std::ranges::find(pendingGuided_, handle.native_handle(), [](const PendingGuidedLaunch& item) {
        return item.projectile.native_handle();
      });
      const bool hasGuidedLaunch = !guardian && guidedIt != pendingGuided_.end();

      auto siblingIt = std::ranges::find(pendingSwarmSiblings_, handle.native_handle(), [](const PendingSwarmSibling& item) {
        return item.projectile.native_handle();
      });
      const bool hasPendingSibling = !guardian && siblingIt != pendingSwarmSiblings_.end();

      const auto shooter = guardian
        ? RE::ObjectRefHandle{ pending->caster }
        : (hasGuidedLaunch
             ? RE::ObjectRefHandle{ guidedIt->caster }
             : (hasPendingSibling && siblingIt->shooter ? siblingIt->shooter : runtime.shooter));
      const auto shooterRef = shooter.get();
      auto* caster = shooterRef ? shooterRef->As<RE::Actor>() : nullptr;
      if (!profile || (!hasGuidedLaunch && !Targeting::CasterMatchesFilter(caster, profile->config.casterFilter))) {
        if (guardian) {
          pendingKills_.push_back(handle);
          pendingGuardians_.erase(pending);
        }
        if (hasGuidedLaunch) {
          pendingGuided_.erase(guidedIt);
        }
        if (hasPendingSibling) {
          pendingSwarmSiblings_.erase(siblingIt);
        }
        return;
      }

      Flight::FlightParams initParams = profile->config.flight;
      if (hasGuidedLaunch) {
        if (guidedIt->overrideTurnRateDegPerSec) {
          initParams.turnRateDegPerSec = *guidedIt->overrideTurnRateDegPerSec;
        }
        if (guidedIt->overrideSpeed) {
          initParams.accelerateToSpeed = *guidedIt->overrideSpeed;
        }
        if (guidedIt->overrideFlightMode) {
          initParams.playerFlightMode = *guidedIt->overrideFlightMode;
        }
      }

      const bool isPerchSwarm = !guardian && IsPerchSwarmProfile(profile->config);
      const bool wantsPatrolSlot = !guardian && !isPerchSwarm && IsPlayerPatrol(caster, initParams.playerFlightMode);
      if (!guardian && !wantsPatrolSlot && !isPerchSwarm &&
          birds_.size() + pendingGuardians_.size() >= settings_.Limits().maxActiveBirds) {
        if (hasGuidedLaunch) {
          pendingGuided_.erase(guidedIt);
        }
        if (hasPendingSibling) {
          pendingSwarmSiblings_.erase(siblingIt);
        }
        return;
      }

      ActiveBird bird{};
      bird.projectileHandle = handle;
      bird.shooterHandle = shooter;
      bird.projectileFormId = projectile->GetFormID();
      bird.projectileBaseId = profileId;
      bird.guardianEffect = guardian ? pending->effect : 0;
      bird.quotaGlobalId = guardian ? pending->quotaGlobalId : 0u;
      bird.guardianEnemyRadius = guardian ? pending->enemyRadius : Guardian::kEnemyRadius;
      bird.perchManaged = !guardian && profile->config.perch.params.enabled;
      bird.castPower = (std::isfinite(runtime.power) && runtime.power > 0.0f) ? runtime.power : 1.0f;
      if (hasPendingSibling) {
        bird.speedMultiplier = siblingIt->speedMultiplier;
        bird.animationPhaseOffset = siblingIt->animationPhaseOffset;
        bird.animationSpeedScale = siblingIt->animationSpeedScale;
        bird.launchDelayOffset = siblingIt->launchDelayOffset;
        bird.engageCooldown = siblingIt->engageCooldown;
        bird.swarmSeed = siblingIt->swarmSeed;
        bird.castPower = siblingIt->castPower;
      } else if (!guardian && (profile->config.swarm.count > Swarm::kMinSwarmCount ||
                               profile->config.swarm.flutterAmplitude > 0.0f)) {
        const std::uint32_t seed =
          Swarm::HashMix((++swarmBurstCounter_ * 2654435761u) ^ handle.native_handle()) | 1u;
        bird.swarmSeed = seed;
        bird.animationPhaseOffset = Swarm::HashUnitFloat(seed, 7u);
        bird.animationSpeedScale = 0.86f + 0.30f * Swarm::HashUnitFloat(seed, 8u);
        if (isPerchSwarm) {
          bird.engageCooldown = Swarm::ComputeSwarmEngageCooldown(
            0u, profile->config.swarm.count, profile->config.perch.params.detonateCount, seed);
        }
      }
      if (guardian) {
        bird.guardianOrbitRadius = pending->orbitRadius;
        bird.guardianWaitingSpeed = pending->waitingSpeed;
        bird.guardianOutdoorHeight = pending->outdoorHeight;
        bird.guardianIndoorHeight = pending->indoorHeight;
      }
      if (caster) {
        ProjectileHooks::EnsureActorCause(*projectile, nullptr, *caster);
      }
      if (hasGuidedLaunch) {
        bird.overrideTurnRateDegPerSec = guidedIt->overrideTurnRateDegPerSec;
        bird.overrideSpeed = guidedIt->overrideSpeed;
        bird.overrideFlightMode = guidedIt->overrideFlightMode;
      }

      const auto pos = projectile->GetPosition();
      const Flight::Vec3 spawnPos{ pos.x, pos.y, pos.z };

      const Flight::Vec3 rawInitialVel{
        runtime.linearVelocity.x,
        runtime.linearVelocity.y,
        runtime.linearVelocity.z
      };
      Flight::Vec3 initialVel = rawInitialVel;
      if (!initialVel.Normalized() || initialVel.Length() < initParams.minSpeedThreshold) {
        if (hasPendingSibling) {
          initialVel = siblingIt->fallbackVelocity;
        }
        if (bird.perchManaged && (!initialVel.Normalized() || initialVel.Length() < initParams.minSpeedThreshold)) {
          const float baseSpeed = (std::isfinite(base->data.speed) && base->data.speed > 0.0f) ? base->data.speed : 240.0f;
          initialVel = Flight::DirectionFromAngles(projectile->data.angle.z, projectile->data.angle.x) *
            std::max(baseSpeed, initParams.minSpeedThreshold * 1.5f);
        }
      }
      const Flight::Vec3 launchFwd =
        initialVel.Normalized().value_or(Flight::DirectionFromAngles(projectile->data.angle.z, projectile->data.angle.x));
      bird.skyCast = Navigation::IsSkywardCast(launchFwd);

      bird.huntingForPlayer = !guardian &&
        GetPlayerFlightBehavior(*projectile, caster, initParams.playerFlightMode).huntHostiles;
      if (hasGuidedLaunch && guidedIt->forcedTarget) {
        bird.targetHandle = guidedIt->forcedTarget;
      } else if (guardian) {
        initParams.launchDelay = 0.0f;
        initParams.launchPitchOffsetDeg = 0.0f;
      } else if (isPerchSwarm) {
        // Perch-swarm butterflies bloom around the caster first and engage enemies periodically via engageCooldown.
      } else if (bird.huntingForPlayer) {
        bird.targetHandle = GetPlayerCombatTarget(*caster, playerCombatTarget);
      } else if (initParams.meleeEngageDistance > 0.0f) {
        const float probeRadius = std::min(initParams.searchRadius, initParams.meleeEngageDistance);
        bird.targetHandle =
          Targeting::FindTarget(projectile, caster, profile->config.targetMode, probeRadius, launchFwd);
      }
      if (bird.targetHandle && !hasPendingSibling && profile->config.swarm.count <= Swarm::kMinSwarmCount) {
        initParams.launchDelay = 0.0f;
        initParams.launchPitchOffsetDeg = 0.0f;
      }
      if (bird.targetHandle) {
        if (const auto target = bird.targetHandle.get()) {
          bird.lastNotifiedTargetId = target->GetFormID();
        }
      }

      initParams.launchDelay = std::min(10.0f, initParams.launchDelay + bird.launchDelayOffset);

      const float guardianWaitSpeed = bird.guardianWaitingSpeed.value_or(Guardian::kWaitingSpeed);
      const auto initialMotion = guardian && initialVel.Length() > guardianWaitSpeed
        ? launchFwd * guardianWaitSpeed : initialVel;
      const auto init = bird.controller.Initialize(initialMotion, initParams);
      if (init.Finished()) {
        // Keep pendingGuided_ / pendingSwarmSiblings_ intact so the next frame retries once the engine sets velocity.
        return;
      }
      const auto reservation = hasPendingSibling ? handle : RE::ObjectRefHandle{};
      if ((wantsPatrolSlot && !MakeRoomForPlayerPatrol()) ||
          (isPerchSwarm && !MakeRoomForSwarmButterfly(shooter, reservation))) {
        pendingKills_.push_back(handle);
        if (hasGuidedLaunch) {
          pendingGuided_.erase(guidedIt);
        }
        if (hasPendingSibling) {
          pendingSwarmSiblings_.erase(siblingIt);
        }
        return;
      }
      bird.hasBirdSlot = guardian || wantsPatrolSlot;

      bird.lastPitch = init.angles.pitch;
      bird.lastYaw = init.angles.yaw;
      bird.lastYawRate = 0.0f;
      bird.animator = ProjectileAnimator(profile->config.nodeAnimations);
      bird.navState.Reset();
      if (isPerchSwarm) {
        bird.navState.orbitDirection = Swarm::ComputeSwarmAmbientOrbit(
          bird.swarmSeed,
          0.0f,
          initParams.patrolOrbitRadius,
          initParams.patrolOutdoorHeight,
          initParams.patrolIndoorHeight).orbitDirection;
      }
      bird.fireTrail.Reset(spawnPos);
      bird.ghostCadence.Reset();
      std::optional<float> initialTargetDist{};
      if (const auto target = bird.targetHandle.get()) {
        initialTargetDist = Flight::Distance(spawnPos, Targeting::ComputeAimPoint(target.get()));
      }
      bird.suppressCollisions = profile->config.perch.params.enabled || Flight::ShouldSuppressCollision(
        initParams.ignoreCollisionUntilImpact,
        initialTargetDist.has_value(),
        initialTargetDist,
        initParams.collisionEnableDistance);
      ApplyMotion(projectile, init.velocity, init.direction, init.angles);

      QueueSwarmBurst(*projectile, *profile, bird, caster);

      [[maybe_unused]] const bool isSkyCast = bird.skyCast;
      const auto [insertedIt, _] = birds_.emplace(handle.native_handle(), std::move(bird));
      SyncActiveCount();
      if (guardian) {
        pendingGuardians_.erase(pending);
      }
      if (hasGuidedLaunch) {
        pendingGuided_.erase(guidedIt);
      }
      if (hasPendingSibling) {
        pendingSwarmSiblings_.erase(siblingIt);
      }
      EmitBirdEvent(insertedIt->second, projectile, FirebirdEventType_Tracked, FirebirdFinishReason_None);
#ifdef FIREBIRD_DIAGNOSTICS
      logger::debug(
        "Firebird: tracking projectile {:08X} (base {:08X}, active={}/{}, immediateHoming={}, skyCast={}, sibling={})",
        handle.native_handle(),
        base->GetFormID(),
        birds_.size(),
        settings_.Limits().maxActiveBirds,
        initParams.launchDelay == 0.0f,
        isSkyCast,
        hasPendingSibling);
#endif
    }

    std::optional<Flight::Vec3> ResolveOrAcquireAimPoint(
      RE::Projectile*                 projectile,
      RE::Actor*                      caster,
      ActiveBird&                     bird,
      const ResolvedProfile&          profile,
      std::optional<RE::ActorHandle>& playerCombatTarget)
    {
      const auto origin = projectile->GetPosition();
      const float radius = profile.config.flight.searchRadius;
      const float radiusSq = radius * radius;
      const auto mode = profile.config.targetMode;
      const bool isPerchSwarm = bird.guardianEffect == 0 && IsPerchSwarmProfile(profile.config);
      const float swarmSearchRadius = bird.huntingForPlayer ? std::max(radius, 1800.0f) : radius;
      const float swarmSearchRadiusSq = swarmSearchRadius * swarmSearchRadius;

      if (bird.targetHandle) {
        if (const auto cached = bird.targetHandle.get()) {
          bool valid = false;
          if (isPerchSwarm) {
            valid = Targeting::IsValidTarget(cached.get(), caster, mode, origin, swarmSearchRadiusSq) &&
              Targeting::SharesLoadedArea(*projectile, *cached) &&
              CountPerchedButterflies(cached->GetFormID(), bird.projectileBaseId) <
                profile.config.perch.params.detonateCount;
          } else {
            valid = bird.guardianEffect != 0 || bird.huntingForPlayer
              ? Targeting::IsValidTarget(cached.get(), caster, Config::TargetMode::NearestHostile) &&
                  Targeting::SharesLoadedArea(*projectile, *cached)
              : Targeting::IsValidTarget(cached.get(), caster, mode, origin, radiusSq);
          }
          if (valid) {
            return Targeting::ComputeAimPoint(cached.get());
          }
        }
        ClearTarget(bird);
        if (isPerchSwarm) {
          bird.engageCooldown = Swarm::ComputeSwarmReengageCooldown(bird.swarmSeed, ++bird.engageAttempt);
        }
      }

      if (isPerchSwarm) {
        if (bird.engageCooldown > 0.0f) {
          return std::nullopt;
        }
        if (const auto gapIt = swarmEngageDispatchCooldown_.find(bird.projectileBaseId);
            gapIt != swarmEngageDispatchCooldown_.end() && gapIt->second > 0.0f) {
          return std::nullopt;
        }
      }

      if (bird.targetRescanCooldown > 0.0f) {
        return std::nullopt;
      }

      bird.targetRescanCooldown = kTargetRescanIntervalSeconds;
      if (bird.guardianEffect != 0) {
        bird.targetHandle = Targeting::FindNearestHostile(*caster, bird.guardianEnemyRadius);
      } else if (isPerchSwarm) {
        const auto& velocity = projectile->GetProjectileRuntimeData().linearVelocity;
        const Flight::Vec3 curVel{ velocity.x, velocity.y, velocity.z };
        const auto curFwd = curVel.Normalized().value_or(Flight::DirectionFromAngles(bird.lastYaw, bird.lastPitch));
        const std::uint32_t selfKey = bird.projectileHandle.native_handle();
        const std::uint32_t maxCommitted = profile.config.perch.params.detonateCount;
        bird.targetHandle = Targeting::FindTargetFiltered(
          projectile,
          caster,
          mode,
          swarmSearchRadius,
          curFwd,
          [this, projectile, profileId = bird.projectileBaseId, selfKey, maxCommitted](const RE::Actor& candidate) {
            return Targeting::SharesLoadedArea(*projectile, candidate) &&
              CountCommittedButterflies(candidate.GetFormID(), profileId, selfKey) < maxCommitted;
          });
        if (bird.targetHandle) {
          swarmEngageDispatchCooldown_[bird.projectileBaseId] = kSwarmEngageDispatchGapSeconds;
        }
      } else if (bird.huntingForPlayer) {
        bird.targetHandle = GetPlayerCombatTarget(*caster, playerCombatTarget);
      } else {
        const auto& velocity = projectile->GetProjectileRuntimeData().linearVelocity;
        const Flight::Vec3 curVel{ velocity.x, velocity.y, velocity.z };
        const auto curFwd = curVel.Normalized().value_or(Flight::DirectionFromAngles(bird.lastYaw, bird.lastPitch));
        bird.targetHandle = Targeting::FindTarget(projectile, caster, mode, radius, curFwd);
      }
      if (const auto acquired = bird.targetHandle.get()) {
#ifdef FIREBIRD_DIAGNOSTICS
        logger::debug(
          "Firebird: bird {:08X} locked onto target {:08X} ({}) via {} search",
          bird.projectileHandle.native_handle(),
          acquired->GetFormID(),
          acquired->GetName() ? acquired->GetName() : "<unnamed>",
          bird.guardianEffect != 0 ? "guardian" : (bird.huntingForPlayer ? "player combat" : "projectile-centered"));
#endif
        return Targeting::ComputeAimPoint(acquired.get());
      }
      return std::nullopt;
    }

    const SettingsStore&                              settings_;
    std::unordered_map<std::uint32_t, ActiveBird>     birds_;
    std::vector<PendingGuardian>                      pendingGuardians_;
    std::vector<PendingGuidedLaunch>                  pendingGuided_;
    std::vector<PendingSwarmBurst>                    pendingSwarmBursts_;
    std::vector<PendingSwarmSibling>                  pendingSwarmSiblings_;
    std::unordered_map<std::uint32_t, RE::ObjectRefHandle> swarmBurstHandled_;
    std::unordered_map<RE::FormID, float>                  swarmEngageDispatchCooldown_;
    std::unordered_map<std::uint64_t, Swarm::PerchGroupState> perchGroups_;
    std::uint32_t                                     swarmBurstCounter_{ 0u };
    std::vector<PendingDetonation>                    pendingDetonations_;
    std::vector<PendingFireDrop>                      pendingDrops_;
    std::vector<RE::ObjectRefHandle>                  pendingKills_;
    std::vector<RE::ProjectileHandle>                 frameProjectiles_;
    std::array<Flight::ProjectileMode, Flight::kMaxActiveBirds>               projectileModes_{};
    std::array<Flight::InitialSuppressRule, Flight::kMaxInitialSuppressRules> initialSuppressRules_{};
    std::uint64_t                                                             publishedInitialSuppressRev_{ 0u };
    std::atomic<std::size_t>                                                  activeBirdCount_{ 0u };
    Domain::DeferredEventBus<FirebirdProjectileEvent, FirebirdEventCallback>  eventBus_{};
    bool                                                                      operational_{ false };
    bool                                                                      reportedPatrolCapacity_{ false };
  };
}
