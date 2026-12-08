#include "Firebird/FirebirdAPI.h"

#include <stddef.h>
#include <stdint.h>

/* C11 ABI compatibility check: verifies FirebirdAPI.h compiles cleanly under strict C11 (/W4 /WX)
   and locks x64 binary sizes and member offsets for API v1. */
_Static_assert(FIREBIRD_API_VERSION == 1u, "FIREBIRD_API_VERSION must remain 1");
_Static_assert(sizeof(void*) == 8u, "ABI layout checks assume x64");

_Static_assert(sizeof(FirebirdGuardianDesc) == 32u, "FirebirdGuardianDesc size locked for v1");
_Static_assert(offsetof(FirebirdGuardianDesc, structSize) == 0u, "structSize offset");
_Static_assert(offsetof(FirebirdGuardianDesc, enhancementEffectId) == 4u, "enhancementEffectId offset");
_Static_assert(offsetof(FirebirdGuardianDesc, attackSpellId) == 8u, "attackSpellId offset");
_Static_assert(offsetof(FirebirdGuardianDesc, spawnIntervalSec) == 24u, "spawnIntervalSec offset");
_Static_assert(offsetof(FirebirdGuardianDesc, enemyRadius) == 28u, "enemyRadius offset");

_Static_assert(sizeof(FirebirdSpellEdit) == 32u, "FirebirdSpellEdit size locked for v1");
_Static_assert(offsetof(FirebirdSpellEdit, spellFormId) == 4u, "spellFormId offset");
_Static_assert(offsetof(FirebirdSpellEdit, flags) == 8u, "flags offset");
_Static_assert(offsetof(FirebirdSpellEdit, costOverride) == 12u, "costOverride offset");
_Static_assert(offsetof(FirebirdSpellEdit, ignoreResistance) == 28u, "ignoreResistance offset");

_Static_assert(sizeof(FirebirdEffectValues) == 24u, "FirebirdEffectValues size locked for v1");
_Static_assert(offsetof(FirebirdEffectValues, magnitude) == 8u, "magnitude offset");
_Static_assert(offsetof(FirebirdEffectValues, cost) == 20u, "cost offset");

_Static_assert(sizeof(FirebirdMgefEdit) == 40u, "FirebirdMgefEdit size locked for v1");
_Static_assert(offsetof(FirebirdMgefEdit, projectileFormId) == 32u, "projectileFormId offset");
_Static_assert(offsetof(FirebirdMgefEdit, explosionFormId) == 36u, "explosionFormId offset");

_Static_assert(sizeof(FirebirdProjDataEdit) == 40u, "FirebirdProjDataEdit size locked for v1");
_Static_assert(offsetof(FirebirdProjDataEdit, speed) == 12u, "speed offset");
_Static_assert(offsetof(FirebirdProjDataEdit, explosionFormId) == 36u, "explosionFormId offset");

_Static_assert(sizeof(FirebirdExplDataEdit) == 28u, "FirebirdExplDataEdit size locked for v1");
_Static_assert(offsetof(FirebirdExplDataEdit, imageSpaceRadius) == 24u, "imageSpaceRadius offset");

_Static_assert(sizeof(FirebirdLaunchRequest) == 52u, "FirebirdLaunchRequest size locked for v1");
_Static_assert(offsetof(FirebirdLaunchRequest, originX) == 20u, "originX offset");
_Static_assert(offsetof(FirebirdLaunchRequest, overrideFlightMode) == 48u, "overrideFlightMode offset");

_Static_assert(sizeof(FirebirdProjectileEvent) == 48u, "FirebirdProjectileEvent size locked for v1");
_Static_assert(offsetof(FirebirdProjectileEvent, projectileRefHandle) == 12u, "projectileRefHandle offset");
_Static_assert(offsetof(FirebirdProjectileEvent, elapsedSec) == 44u, "elapsedSec offset");

_Static_assert(sizeof(FirebirdApiRequest) == 16u, "FirebirdApiRequest size locked for v1");
_Static_assert(offsetof(FirebirdApiRequest, requestedVersion) == 4u, "requestedVersion offset");
_Static_assert(offsetof(FirebirdApiRequest, api) == 8u, "api offset");

_Static_assert(sizeof(FirebirdApiV1) == 200u, "FirebirdApiV1 vtable size locked for v1");
_Static_assert(offsetof(FirebirdApiV1, RegisterProfileJson) == 16u, "RegisterProfileJson offset");
_Static_assert(offsetof(FirebirdApiV1, ReloadAll) == 192u, "ReloadAll offset");

int FirebirdCheckC11Abi(void)
{
  FirebirdApiRequest req = { 0 };
  req.structSize = (uint32_t)sizeof(FirebirdApiRequest);
  req.requestedVersion = FIREBIRD_API_VERSION;
  return (req.structSize == 16u && req.requestedVersion == 1u) ? 1 : 0;
}
