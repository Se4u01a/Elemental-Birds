Scriptname FirebirdAPI Hidden
{Public Papyrus API for the Firebird SKSE plugin.
All mutating calls are safely marshalled to the main game thread via SKSE TaskInterface
and return True when queued, or False if arguments were invalid.}

; --- Version & Diagnostics ---
Int Function GetApiVersion() Global Native
Int Function GetActiveBirdCount() Global Native
Int Function GetBirdLimit() Global Native
Bool Function HasProfile(Projectile akProjectile) Global Native

; --- Dynamic Projectile Profiles ---
Bool Function RegisterProfileJson(Projectile akProjectile, String asProfileJson) Global Native
Bool Function PatchProfileJson(Projectile akProjectile, String asPatchJson) Global Native
Bool Function UnregisterProfile(Projectile akProjectile) Global Native

; --- Dynamic Guardians ---
; afSpawnInterval <= 0 uses default 3.0s; afEnemyRadius < 0 uses default 1200.0u.
Bool Function RegisterGuardian(MagicEffect akEnhancementEffect, Spell akAttackSpell, Spell akEnhancementSpell = None, Projectile akGuardianProjectile = None, GlobalVariable akQuotaGlobal = None, Float afSpawnInterval = 3.0, Float afEnemyRadius = 1200.0) Global Native
Bool Function UnregisterGuardian(MagicEffect akEnhancementEffect) Global Native

; --- Live Reversible Spell, Effect, Projectile & Explosion Editing ---
; Original values are snapshotted before the first mutation and restored via ResetSpell / ResetAllEdits.
Bool Function ApplyPatchJson(String asPatchJson) Global Native
Bool Function SetSpellEffect(Spell akSpell, Int aiEffectIndex, Float afMagnitude, Int aiArea = -1, Int aiDuration = -1) Global Native
Bool Function AddSpellEffect(Spell akSpell, MagicEffect akEffect, Float afMagnitude, Int aiArea = 0, Int aiDuration = 0) Global Native
Bool Function RemoveSpellEffect(Spell akSpell, Int aiEffectIndex) Global Native
Bool Function SetSpellCostOverride(Spell akSpell, Int aiCost) Global Native
Bool Function SetMagicEffectProjectile(MagicEffect akEffect, Projectile akProjectile) Global Native
Bool Function SetProjectileSpeed(Projectile akProjectile, Float afSpeed) Global Native
Bool Function SetExplosionRadius(Explosion akExplosion, Float afRadius, Float afDamage = -1.0) Global Native
Bool Function ResetSpell(Spell akSpell) Global Native
Bool Function ResetAllEdits() Global Native

; --- Guided Launch & Reload ---
; aiFlightMode: -1 = profile default, 0 = timed, 1 = combat, 2 = patrol.
Bool Function LaunchGuidedSpell(Actor akCaster, Spell akSpell, Actor akForcedTarget = None, Float afTurnRateDegPerSec = -1.0, Float afSpeed = -1.0, Int aiFlightMode = -1) Global Native
Bool Function ReloadAll() Global Native
