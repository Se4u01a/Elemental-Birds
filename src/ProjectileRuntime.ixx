module;

#include "PCH.h"

export module Firebird.ProjectileRuntime;
import Firebird.Config;
import Firebird.Coverage;
import Firebird.FlightMath;
import Firebird.Navigation;
import Firebird.ObstacleAvoidance;
import Firebird.ProjectileAnimation;
import Firebird.ProjectileHooks;
import Firebird.ProjectileModes;
import Firebird.Settings;
import Firebird.SilhouettePool;
import Firebird.Targeting;

export namespace Firebird
{
  // Game-thread owner of all profile-bound missile instances, deferred FireTrail drops,
  // and deferred projectile kills (e.g. 3s no-target timeout).
  // Never retains raw RE::Projectile*, RE::Actor*, or ResolvedProfile* pointers across frames.
  class ProjectileRuntime
  {
  public:
    explicit ProjectileRuntime(const SettingsStore& settings) noexcept : settings_(settings) {}

    void SetOperational(bool operational) noexcept
    {
      operational_ = operational;
      if (!operational_) {
        Reset();
      }
    }

    void Reset()
    {
      for (auto& [_, bird] : birds_) {
        RestoreProjectileRange(bird);
      }
      birds_.clear();
      pendingDrops_.clear();
      pendingKills_.clear();
      frameProjectiles_.clear();
      reportedPatrolCapacity_ = false;
    }

    void UpdateFrame(float delta, double gameTime, Silhouettes::SilhouettePoolManager& silhouettes,
      bool captureSilhouettes)
    {
      PruneInvalid();
      UpdateFlight(delta);
      ProjectileHooks::PublishModes(CollectProjectileModes(projectileModes_));
      FlushFireTrail();
      FlushExpiredKills();
      UpdateNavigation(delta);
      AnimateProjectiles(delta);
      if (captureSilhouettes) {
        silhouettes.Tick(gameTime, settings_.Limits().idlePoolSeconds);
        EmitGhostTrails(silhouettes, gameTime);
      }
    }

    // Called after the engine's frame update. Copy handles under the manager lock, then
    // resolve and mutate the live missiles on the main thread.
    void UpdateFlight(float delta)
    {
      if (!operational_ || !std::isfinite(delta) || delta <= 0.0f) {
        return;
      }
      auto* manager = RE::Projectile::Manager::GetSingleton();
      if (!manager) {
        return;
      }
      frameProjectiles_.clear();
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
        if (const auto* profile = settings_.FindProfile(bird.projectileBaseId)) {
          entries[count++] = { bird.projectileFormId, profile->config.flight.gravityScale };
        }
      }
      return entries.first(count);
    }

  private:
    void StepProjectile(
      RE::Projectile*                projectile,
      RE::ObjectRefHandle            handle,
      float                          delta,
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
      if (!profile || IsProjectileFinished(runtime)) {
        bird.extendedRange.Restore(runtime.range);
        birds_.erase(it);
        return;
      }

      // Pending projectiles can be observed before the engine has attached their shooter.
      if (runtime.shooter) {
        bird.shooterHandle = runtime.shooter;
      }

      const auto& flightCfg = profile->config.flight;
      const auto shooterRef = bird.shooterHandle.get();
      auto* caster = shooterRef ? shooterRef->As<RE::Actor>() : nullptr;
      const bool wantsPatrolSlot = IsPlayerPatrol(caster, flightCfg.playerFlightMode);
      if (wantsPatrolSlot && !bird.hasPlayerPatrolSlot && !MakeRoomForPlayerPatrol(bird.shooterHandle, true)) {
        bird.extendedRange.Restore(runtime.range);
        pendingKills_.push_back(bird.projectileHandle);
        birds_.erase(it);
        return;
      }
      bird.hasPlayerPatrolSlot = wantsPatrolSlot;

      const auto playerFlight = GetPlayerFlightBehavior(*projectile, caster, flightCfg.playerFlightMode);
      if (playerFlight.keepFlying) {
        bird.extendedRange.Maintain(runtime.range, runtime.distanceMoved);
      } else {
        bird.extendedRange.Restore(runtime.range);
      }

      if (bird.huntingForPlayer != playerFlight.huntHostiles) {
        bird.huntingForPlayer = playerFlight.huntHostiles;
        ClearTarget(bird);
      }

      if (bird.targetRescanCooldown > 0.0f && delta > 0.0f) {
        bird.targetRescanCooldown = std::max(0.0f, bird.targetRescanCooldown - delta);
      }

      const auto pos = projectile->GetPosition();
      const Flight::Vec3 currentPos{ pos.x, pos.y, pos.z };
      const Flight::Vec3 currentVel{
        runtime.linearVelocity.x,
        runtime.linearVelocity.y,
        runtime.linearVelocity.z
      };

      std::optional<Flight::Vec3> aimPoint;
      const bool checkMeleeBreakout =
        bird.controller.Phase() == Flight::FlightPhase::Launch && flightCfg.meleeEngageDistance > 0.0f;
      const bool needsTarget =
        playerFlight.huntHostiles || checkMeleeBreakout ||
        bird.controller.Phase() == Flight::FlightPhase::Homing ||
        (bird.controller.Phase() == Flight::FlightPhase::Launch &&
         bird.controller.Elapsed() + std::max(0.0f, delta) >= flightCfg.launchDelay);

      if (needsTarget) {
        aimPoint = ResolveOrAcquireAimPoint(projectile, caster, bird, *profile, playerCombatTarget);
        if (aimPoint && (playerFlight.huntHostiles ||
            (checkMeleeBreakout && Flight::Distance(currentPos, *aimPoint) <= flightCfg.meleeEngageDistance))) {
          bird.controller.EngageHomingEarly();
        }
      }

      const bool hasLockedTarget = aimPoint.has_value();
      const std::optional<float> trueTargetDist =
        aimPoint ? std::optional<float>(Flight::Distance(currentPos, *aimPoint)) : std::nullopt;

      const bool patrolling = playerFlight.keepFlying && needsTarget && !hasLockedTarget;
      if (patrolling != bird.patrolPoint.has_value()) {
        bird.navState.Reset();
        bird.steeringDir.reset();
        bird.avoidingObstacle = false;
        bird.urgentGroundPullUp = false;
      }
      if (patrolling) {
        const auto playerPos = caster->GetPosition();
        bird.patrolPoint = Flight::ComputePlayerPatrolPoint(
          currentPos, { playerPos.x, playerPos.y, playerPos.z }, IsOutdoors(*caster));
      } else {
        bird.patrolPoint.reset();
      }

      std::optional<Flight::Vec3> steerAimPoint = aimPoint ? aimPoint : bird.patrolPoint;
      bool allowSteerInLaunch = false;
      if (profile->config.avoidance.enabled && bird.steeringDir) {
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

      Flight::FlightParams stepFlightCfg = flightCfg;
      if (bird.avoidingObstacle && profile->config.avoidance.enabled) {
        stepFlightCfg.turnRateDegPerSec *= profile->config.avoidance.avoidanceTurnBoost;
      }
      if (bird.urgentGroundPullUp && profile->config.avoidance.enabled) {
        stepFlightCfg.turnRateDegPerSec = std::max(stepFlightCfg.turnRateDegPerSec, 320.0f);
      }

      const bool urgentAvoidance = bird.avoidingObstacle || bird.urgentGroundPullUp;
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
        bird.extendedRange.Restore(runtime.range);
        if (step.finishReason == Flight::FinishReason::NoTargetTimeout ||
            step.finishReason == Flight::FinishReason::Expired) {
          pendingKills_.push_back(bird.projectileHandle);
        }
#ifdef FIREBIRD_DIAGNOSTICS
        logger::debug(
          "Firebird: bird handle={:08X} finished (reason={}, elapsed={:.2f}s, noTarget={:.2f}s)",
          key,
          static_cast<unsigned>(step.finishReason),
          bird.controller.Elapsed(),
          bird.controller.TimeWithoutTarget());
#endif
        birds_.erase(it);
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

    // Must run strictly on the main thread from FrameUpdate (never inside Projectile::UpdateImpl).
    void FlushExpiredKills()
    {
      if (!operational_ || pendingKills_.empty()) {
        pendingKills_.clear();
        return;
      }

      std::vector<RE::ObjectRefHandle> batch;
      batch.swap(pendingKills_);

      for (const auto& handle : batch) {
        const auto ref = handle.get();
        auto* proj = ref ? ref->AsProjectile() : nullptr;
        if (!proj || IsProjectileFinished(proj->GetProjectileRuntimeData())) {
          continue;
        }
#ifdef FIREBIRD_DIAGNOSTICS
        logger::debug("Firebird: finishing queued projectile {:08X}", handle.native_handle());
#endif
        proj->Kill();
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
        if (!avoidCfg.enabled || phase == Flight::FlightPhase::Finished) {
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

        // During Launch, run ground-skim protection only (never enemy homing) so downward casts level out above terrain.
        if (phase == Flight::FlightPhase::Launch) {
          if (bird.navTargetFormId != 0) {
            bird.navTargetFormId = 0;
            bird.navState.Reset();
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
            bird.navState.Reset();
          }
          const bool highPatrol = bird.patrolPoint && shooter && IsOutdoors(*shooter);
          const auto nav = bird.patrolPoint
            ? ObstacleAvoidance::UpdateBirdNavigation(
                proj, shooter, nullptr, birdPos, birdDir, speed, profile->config.flight.turnRateDegPerSec,
                *bird.patrolPoint, *bird.patrolPoint, avoidCfg, bird.navState, delta,
                false, highPatrol ? nullptr : &bird.groundSkimLatched)
            : ObstacleAvoidance::UpdateGroundClearanceOnly(
                proj, shooter, birdPos, birdDir, speed, avoidCfg, bird.navState, delta,
                bird.skyCast, &bird.groundSkimLatched);
          bird.steeringDir = nav.steerDirection;
          bird.avoidingObstacle = nav.avoiding;
          bird.urgentGroundPullUp = nav.urgentGroundPullUp;
          continue;
        }

        if (target->GetFormID() != bird.navTargetFormId) {
          bird.navTargetFormId = target->GetFormID();
          bird.navState.Reset();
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
          profile->config.flight.turnRateDegPerSec,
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
        bird.animator.Update(*proj, *profile, bird.controller, frame, bird.lastPitch, bird.lastYawRate);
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
          if (!ghostCfg.enabled) {
            silhouettes.DetachPhantomsForBird(birdKey);
          }
          continue;
        }

        auto* root3d = proj->Get3D(false);
        auto* rootNode = root3d ? root3d->AsNode() : nullptr;
        const bool hideBase = ghostCfg.enabled && ghostCfg.hideBaseMesh;
        if (rootNode) {
          rootNode->GetFlags().set(hideBase, RE::NiAVObject::Flag::kHidden);
        }

        if (!ghostCfg.enabled) {
          silhouettes.DetachPhantomsForBird(birdKey);
          continue;
        }
        if (!rootNode) {
          continue;
        }

        if (hideBase && !profile->config.wingAnimation.params.enabled) {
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
          continue;
        }

        // Switching live from SmoothPhantom -> Stepped clears active smooth echoes immediately.
        silhouettes.DetachPhantomsForBird(birdKey);

        if (!bird.ghostCadence.ConsumeDue(gameTime, ghostCfg.interval)) {
          continue;
        }

        silhouettes.TryEmit(
          bird.projectileBaseId,
          rootNode,
          gameTime,
          ghostCfg.lifetime,
          ghostCfg.poolSlots,
          ghostCfg.gradient,
          limits.totalSlots,
          budget);
      }
    }

    void PruneInvalid()
    {
      std::erase_if(birds_, [](const auto& item) {
        const auto ref = item.second.projectileHandle.get();
        if (!ref) {
          return true;
        }
        auto* proj = ref->AsProjectile();
        if (!proj) {
          return true;
        }
        return IsProjectileFinished(proj->GetProjectileRuntimeData());
      });
    }

    [[nodiscard]] std::size_t ActiveCount() const noexcept
    {
      return birds_.size();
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

    struct PendingFireDrop
    {
      RE::ObjectRefHandle projectileHandle{};
      RE::ObjectRefHandle shooterHandle{};
      RE::FormID          spellFormId{};
      Flight::Vec3        samplePosition{};
      Flight::EulerAngles angles{};
    };

    struct ActiveBird
    {
      RE::ObjectRefHandle         projectileHandle{};
      RE::ObjectRefHandle         shooterHandle{};
      RE::ActorHandle             targetHandle{};
      RE::FormID                  projectileFormId{};
      RE::FormID                  projectileBaseId{};
      RE::FormID                  navTargetFormId{};
      Flight::FlightController    controller{};
      Flight::ExtendedFlightRange extendedRange{};
      ProjectileAnimator          animator{};
      Flight::FireTrailTracker    fireTrail{};
      Coverage::GhostCadence      ghostCadence{};
      Navigation::AvoidanceState  navState{};
      std::optional<Flight::Vec3> steeringDir{};
      std::optional<Flight::Vec3> patrolPoint{};
      float                       targetRescanCooldown{};
      float                       lastPitch{};
      float                       lastYaw{};
      float                       lastYawRate{};
      bool                        avoidingObstacle{ false };
      bool                        urgentGroundPullUp{ false };
      bool                        groundSkimLatched{ false };
      bool                        skyCast{ false };
      bool                        huntingForPlayer{ false };
      bool                        hasPlayerPatrolSlot{ false };
    };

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

    static void RestoreProjectileRange(ActiveBird& bird)
    {
      if (bird.extendedRange.HasExtension()) {
        const auto ref = bird.projectileHandle.get();
        if (auto* projectile = ref ? ref->AsProjectile() : nullptr) {
          bird.extendedRange.Restore(projectile->GetProjectileRuntimeData().range);
        }
      }
    }

    bool MakeRoomForPlayerPatrol(const RE::ObjectRefHandle& shooter, bool alreadyTracked = false)
    {
      const auto& limits = settings_.Limits();
      while (true) {
        Flight::PlayerPatrolSlots slots;
        for (const auto& [key, tracked] : birds_) {
          if (tracked.hasPlayerPatrolSlot && tracked.shooterHandle == shooter) {
            slots.Observe(key, tracked.controller.Elapsed(), tracked.patrolPoint.has_value());
          }
        }

        const auto otherProjectiles = birds_.size() - (alreadyTracked ? 1u : 0u);
        if (slots.HasRoom(limits.maxPlayerPatrols, otherProjectiles, limits.maxActiveBirds)) {
          return true;
        }
        if (!reportedPatrolCapacity_) {
          logger::info(
            "Firebird: player patrol admission reached capacity (MaxPlayerPatrols={}, MaxActiveBirds={})",
            limits.maxPlayerPatrols,
            limits.maxActiveBirds);
          reportedPatrolCapacity_ = true;
        }
        const auto retireKey = slots.KeyToRetire();
        if (!retireKey) {
          return false;
        }

        const auto patrol = birds_.find(*retireKey);
        RestoreProjectileRange(patrol->second);
        pendingKills_.push_back(patrol->second.projectileHandle);
        birds_.erase(patrol);
      }
    }

    static Flight::PlayerFlightBehavior GetPlayerFlightBehavior(
      const RE::Projectile& projectile,
      const RE::Actor*      caster,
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
        frameTarget = Targeting::FindNearestPlayerCombatTarget(player);
      }
      return *frameTarget;
    }

    static void ClearTarget(ActiveBird& bird)
    {
      bird.targetHandle = {};
      bird.targetRescanCooldown = 0.0f;
      bird.navTargetFormId = 0;
      bird.navState.Reset();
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

    void TryTrack(
      RE::Projectile*                projectile,
      RE::ObjectRefHandle            handle,
      std::optional<RE::ActorHandle>& playerCombatTarget)
    {
      const auto* base = projectile->GetProjectileBase();
      if (!base) {
        return;
      }

      const auto* profile = settings_.FindProfile(base->GetFormID());
      if (!profile) {
        return;
      }

      const auto& runtime = projectile->GetProjectileRuntimeData();
      if (IsProjectileFinished(runtime) || std::ranges::find(pendingKills_, handle) != pendingKills_.end()) {
        return;
      }

      const auto shooterRef = runtime.shooter.get();
      auto* caster = shooterRef ? shooterRef->As<RE::Actor>() : nullptr;
      if (!Targeting::CasterMatchesFilter(caster, profile->config.casterFilter)) {
        return;
      }

      const bool wantsPatrolSlot = IsPlayerPatrol(caster, profile->config.flight.playerFlightMode);
      if (!wantsPatrolSlot && birds_.size() >= settings_.Limits().maxActiveBirds) {
        return;
      }

      ActiveBird bird{};
      bird.projectileHandle = handle;
      bird.shooterHandle = runtime.shooter;
      bird.projectileFormId = projectile->GetFormID();
      bird.projectileBaseId = base->GetFormID();

      const auto pos = projectile->GetPosition();
      const Flight::Vec3 spawnPos{ pos.x, pos.y, pos.z };

      const Flight::Vec3 initialVel{
        runtime.linearVelocity.x,
        runtime.linearVelocity.y,
        runtime.linearVelocity.z
      };
      const Flight::Vec3 launchFwd =
        initialVel.Normalized().value_or(Flight::DirectionFromAngles(projectile->data.angle.z, projectile->data.angle.x));
      bird.skyCast = Navigation::IsSkywardCast(launchFwd);

      Flight::FlightParams initParams = profile->config.flight;
      bird.huntingForPlayer = GetPlayerFlightBehavior(*projectile, caster, initParams.playerFlightMode).huntHostiles;
      if (bird.huntingForPlayer) {
        bird.targetHandle = GetPlayerCombatTarget(*caster, playerCombatTarget);
      } else if (initParams.meleeEngageDistance > 0.0f) {
        const float probeRadius = std::min(initParams.searchRadius, initParams.meleeEngageDistance);
        bird.targetHandle =
          Targeting::FindTarget(projectile, caster, profile->config.targetMode, probeRadius, launchFwd);
      }
      if (bird.targetHandle) {
        initParams.launchDelay = 0.0f;
        initParams.launchPitchOffsetDeg = 0.0f;
      }

      const auto init = bird.controller.Initialize(initialVel, initParams);
      if (init.Finished()) {
        return;
      }
      if (wantsPatrolSlot && !MakeRoomForPlayerPatrol(bird.shooterHandle)) {
        pendingKills_.push_back(handle);
        return;
      }
      bird.hasPlayerPatrolSlot = wantsPatrolSlot;

      bird.lastPitch = init.angles.pitch;
      bird.lastYaw = init.angles.yaw;
      bird.lastYawRate = 0.0f;
      bird.animator = ProjectileAnimator(profile->config.nodeAnimations);
      bird.navState.Reset();
      bird.fireTrail.Reset(spawnPos);
      bird.ghostCadence.Reset();
      ApplyMotion(projectile, init.velocity, init.direction, init.angles);

      [[maybe_unused]] const bool isSkyCast = bird.skyCast;
      birds_.emplace(handle.native_handle(), std::move(bird));
#ifdef FIREBIRD_DIAGNOSTICS
      logger::debug(
        "Firebird: tracking projectile {:08X} (base {:08X}, active={}/{}, immediateHoming={}, skyCast={})",
        handle.native_handle(),
        base->GetFormID(),
        birds_.size(),
        settings_.Limits().maxActiveBirds,
        initParams.launchDelay == 0.0f,
        isSkyCast);
#endif
    }

    std::optional<Flight::Vec3> ResolveOrAcquireAimPoint(
      RE::Projectile*                projectile,
      RE::Actor*                     caster,
      ActiveBird&                    bird,
      const ResolvedProfile&         profile,
      std::optional<RE::ActorHandle>& playerCombatTarget)
    {
      const auto origin = projectile->GetPosition();
      const float radius = profile.config.flight.searchRadius;
      const float radiusSq = radius * radius;
      const auto mode = profile.config.targetMode;

      if (bird.targetHandle) {
        if (const auto cached = bird.targetHandle.get()) {
          const bool valid = bird.huntingForPlayer
            ? Targeting::IsValidTarget(cached.get(), caster, Config::TargetMode::NearestHostile) &&
                Targeting::SharesLoadedArea(*projectile, *cached)
            : Targeting::IsValidTarget(cached.get(), caster, mode, origin, radiusSq);
          if (valid) {
            return Targeting::ComputeAimPoint(cached.get());
          }
        }
        ClearTarget(bird);
      }

      if (bird.targetRescanCooldown > 0.0f) {
        return std::nullopt;
      }

      bird.targetRescanCooldown = kTargetRescanIntervalSeconds;
      if (bird.huntingForPlayer) {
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
          bird.huntingForPlayer ? "player combat" : "projectile-centered");
#endif
        return Targeting::ComputeAimPoint(acquired.get());
      }
      return std::nullopt;
    }

    const SettingsStore&                          settings_;
    std::unordered_map<std::uint32_t, ActiveBird> birds_;
    std::vector<PendingFireDrop>                  pendingDrops_;
    std::vector<RE::ObjectRefHandle>              pendingKills_;
    std::vector<RE::ProjectileHandle>             frameProjectiles_;
    std::array<Flight::ProjectileMode, Flight::kMaxActiveBirds> projectileModes_{};
    bool                                          operational_{ false };
    bool                                          reportedPatrolCapacity_{ false };
  };
}
