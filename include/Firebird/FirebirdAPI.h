#ifndef FIREBIRD_PUBLIC_API_H
#define FIREBIRD_PUBLIC_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FIREBIRD_API_VERSION     1u
#define FIREBIRD_PLUGIN_NAME     "Firebird"
#define FIREBIRD_MSG_REQUEST_API 0x46424150u /* 'FBAP' */
#define FIREBIRD_EXPORT_GET_API  "Firebird_GetApiV1"

typedef enum FirebirdResult
{
  FirebirdResult_Ok               = 0,
  FirebirdResult_InvalidArgument  = 1,
  FirebirdResult_NotReady         = 2,
  FirebirdResult_FormNotFound     = 3,
  FirebirdResult_ValidationFailed = 4,
  FirebirdResult_CapacityReached  = 5,
  FirebirdResult_NotFound         = 6,
  FirebirdResult_BufferTooSmall   = 7,
  FirebirdResult_WrongThread      = 8
} FirebirdResult;

typedef enum FirebirdPlayerFlightMode
{
  FirebirdPlayerFlightMode_Timed  = 0,
  FirebirdPlayerFlightMode_Combat = 1,
  FirebirdPlayerFlightMode_Patrol = 2
} FirebirdPlayerFlightMode;

typedef enum FirebirdEventType
{
  FirebirdEventType_Tracked       = 1,
  FirebirdEventType_TargetChanged = 2,
  FirebirdEventType_Finished      = 3
} FirebirdEventType;

typedef enum FirebirdFinishReason
{
  FirebirdFinishReason_None              = 0,
  FirebirdFinishReason_ImpactOrDestroyed = 1,
  FirebirdFinishReason_Expired           = 2,
  FirebirdFinishReason_NoTargetTimeout   = 3,
  FirebirdFinishReason_Stopped           = 4,
  FirebirdFinishReason_RetiredByQuota    = 5,
  FirebirdFinishReason_GuardianEnded     = 6,
  FirebirdFinishReason_SessionReset      = 7
} FirebirdFinishReason;

typedef enum FirebirdEffectValueFlags
{
  FirebirdEffectValue_Magnitude = 1u << 0,
  FirebirdEffectValue_Area      = 1u << 1,
  FirebirdEffectValue_Duration  = 1u << 2,
  FirebirdEffectValue_Cost      = 1u << 3
} FirebirdEffectValueFlags;

typedef enum FirebirdSpellEditFlags
{
  FirebirdSpellEdit_CostOverride     = 1u << 0,
  FirebirdSpellEdit_ChargeTime       = 1u << 1,
  FirebirdSpellEdit_CastDuration     = 1u << 2,
  FirebirdSpellEdit_Range            = 1u << 3,
  FirebirdSpellEdit_IgnoreResistance = 1u << 4,
  FirebirdSpellEdit_NoAbsorb         = 1u << 5,
  FirebirdSpellEdit_NoDualCastMods   = 1u << 6
} FirebirdSpellEditFlags;

typedef enum FirebirdMgefEditFlags
{
  FirebirdMgefEdit_BaseCost       = 1u << 0,
  FirebirdMgefEdit_TaperWeight    = 1u << 1,
  FirebirdMgefEdit_TaperCurve     = 1u << 2,
  FirebirdMgefEdit_TaperDuration  = 1u << 3,
  FirebirdMgefEdit_SecondAVWeight = 1u << 4,
  FirebirdMgefEdit_Projectile     = 1u << 5,
  FirebirdMgefEdit_Explosion      = 1u << 6
} FirebirdMgefEditFlags;

typedef enum FirebirdProjEditFlags
{
  FirebirdProjEdit_Speed           = 1u << 0,
  FirebirdProjEdit_Range           = 1u << 1,
  FirebirdProjEdit_Gravity         = 1u << 2,
  FirebirdProjEdit_CollisionRadius = 1u << 3,
  FirebirdProjEdit_Force           = 1u << 4,
  FirebirdProjEdit_FadeOutTime     = 1u << 5,
  FirebirdProjEdit_Explosion       = 1u << 6
} FirebirdProjEditFlags;

typedef enum FirebirdExplEditFlags
{
  FirebirdExplEdit_Radius           = 1u << 0,
  FirebirdExplEdit_Force            = 1u << 1,
  FirebirdExplEdit_Damage           = 1u << 2,
  FirebirdExplEdit_ImageSpaceRadius = 1u << 3
} FirebirdExplEditFlags;

typedef enum FirebirdLaunchFlags
{
  FirebirdLaunch_Origin     = 1u << 0,
  FirebirdLaunch_Angles     = 1u << 1,
  FirebirdLaunch_TurnRate   = 1u << 2,
  FirebirdLaunch_Speed      = 1u << 3,
  FirebirdLaunch_FlightMode = 1u << 4
} FirebirdLaunchFlags;

typedef struct FirebirdGuardianDesc
{
  uint32_t structSize;
  uint32_t enhancementEffectId;  /* Required MGEF FormID active on caster */
  uint32_t attackSpellId;        /* Required SPEL FormID launched on each cadence tick */
  uint32_t enhancementSpellId;   /* Optional SPEL FormID indexed in Firebird / Spells (0 = none) */
  uint32_t guardianProjectileId; /* Optional dedicated PROJ FormID (0 = use attackSpell's PROJ) */
  uint32_t quotaGlobalId;        /* Optional GLOB FormID overriding FirebirdBirdLimit (0 = default) */
  float    spawnIntervalSec;     /* <= 0 uses default 3.0s; valid range [0.1, 300.0] */
  float    enemyRadius;          /* < 0 uses default 1200.0u; valid range [0.0, 30000.0] */
} FirebirdGuardianDesc;

typedef struct FirebirdEffectValues
{
  uint32_t structSize;
  uint32_t flags; /* Bitmask of FirebirdEffectValueFlags */
  float    magnitude;
  uint32_t area;
  uint32_t duration;
  float    cost;
} FirebirdEffectValues;

typedef struct FirebirdSpellEdit
{
  uint32_t structSize;
  uint32_t spellFormId;
  uint32_t flags; /* Bitmask of FirebirdSpellEditFlags */
  int32_t  costOverride;
  float    chargeTime;
  float    castDuration;
  float    range;
  uint8_t  ignoreResistance;
  uint8_t  noAbsorb;
  uint8_t  noDualCastMods;
  uint8_t  reserved0;
} FirebirdSpellEdit;

typedef struct FirebirdMgefEdit
{
  uint32_t structSize;
  uint32_t mgefFormId;
  uint32_t flags; /* Bitmask of FirebirdMgefEditFlags */
  float    baseCost;
  float    taperWeight;
  float    taperCurve;
  float    taperDuration;
  float    secondAVWeight;
  uint32_t projectileFormId; /* 0 clears projectileBase when FirebirdMgefEdit_Projectile is set */
  uint32_t explosionFormId;  /* 0 clears explosion when FirebirdMgefEdit_Explosion is set */
} FirebirdMgefEdit;

typedef struct FirebirdProjDataEdit
{
  uint32_t structSize;
  uint32_t projFormId;
  uint32_t flags; /* Bitmask of FirebirdProjEditFlags */
  float    speed;
  float    range;
  float    gravity;
  float    collisionRadius;
  float    force;
  float    fadeOutTime;
  uint32_t explosionFormId; /* 0 clears explosionType when FirebirdProjEdit_Explosion is set */
} FirebirdProjDataEdit;

typedef struct FirebirdExplDataEdit
{
  uint32_t structSize;
  uint32_t explFormId;
  uint32_t flags; /* Bitmask of FirebirdExplEditFlags */
  float    radius;
  float    force;
  float    damage;
  float    imageSpaceRadius;
} FirebirdExplDataEdit;

typedef struct FirebirdLaunchRequest
{
  uint32_t structSize;
  uint32_t casterFormId;        /* Actor FormID (e.g. 0x14 for Player) */
  uint32_t spellFormId;         /* SpellItem FormID to launch */
  uint32_t forcedTargetFormId;  /* Optional Actor FormID to lock immediately (0 = auto targeting) */
  uint32_t flags;               /* Bitmask of FirebirdLaunchFlags */
  float    originX;
  float    originY;
  float    originZ;
  float    pitchRad;
  float    yawRad;
  float    overrideTurnRateDegPerSec;
  float    overrideSpeed;
  uint32_t overrideFlightMode;  /* FirebirdPlayerFlightMode */
} FirebirdLaunchRequest;

typedef struct FirebirdProjectileEvent
{
  uint32_t structSize;
  uint32_t type;                /* FirebirdEventType */
  uint32_t finishReason;        /* FirebirdFinishReason (for Finished) */
  uint32_t projectileRefHandle; /* Skyrim ObjectRefHandle native handle */
  uint32_t projectileFormId;
  uint32_t projectileBaseId;
  uint32_t casterFormId;
  uint32_t targetFormId;
  float    posX;
  float    posY;
  float    posZ;
  float    elapsedSec;
} FirebirdProjectileEvent;

typedef void (*FirebirdEventCallback)(const FirebirdProjectileEvent* event, void* userData);

typedef struct FirebirdApiV1
{
  uint32_t    structSize;
  uint32_t    apiVersion;
  const char* pluginVersion;

  /* --- Projectile Profile Management (main thread for mutations) --- */
  FirebirdResult (*RegisterProfileJson)(
    uint32_t projFormId, const char* profileJsonUtf8, char* errBuf, size_t errBufSize);
  FirebirdResult (*PatchProfileJson)(
    uint32_t projFormId, const char* patchJsonUtf8, char* errBuf, size_t errBufSize);
  FirebirdResult (*UnregisterProfile)(uint32_t projFormId);
  int32_t (*HasProfile)(uint32_t projFormId);
  FirebirdResult (*ExportProfileJson)(
    uint32_t projFormId, char* outBuf, size_t outBufSize, size_t* outWritten);

  /* --- Dynamic Guardian Registration (main thread) --- */
  FirebirdResult (*RegisterGuardian)(const FirebirdGuardianDesc* desc);
  FirebirdResult (*UnregisterGuardian)(uint32_t enhancementEffectId);

  /* --- Live Reversible Spell / Effect / Projectile / Explosion Editing (main thread) --- */
  FirebirdResult (*ApplyPatchJson)(const char* patchJsonUtf8, char* errBuf, size_t errBufSize);
  FirebirdResult (*EditSpell)(const FirebirdSpellEdit* edit);
  FirebirdResult (*SetSpellEffect)(
    uint32_t spellFormId, uint32_t effectIndex, const FirebirdEffectValues* values);
  FirebirdResult (*AddSpellEffect)(
    uint32_t spellFormId, uint32_t mgefFormId, const FirebirdEffectValues* values, uint32_t* outIndex);
  FirebirdResult (*RemoveSpellEffect)(uint32_t spellFormId, uint32_t effectIndex);
  FirebirdResult (*EditMagicEffect)(const FirebirdMgefEdit* edit);
  FirebirdResult (*EditProjectileData)(const FirebirdProjDataEdit* edit);
  FirebirdResult (*EditExplosionData)(const FirebirdExplDataEdit* edit);
  FirebirdResult (*ResetSpell)(uint32_t spellFormId);
  FirebirdResult (*ResetAllEdits)(void);

  /* --- Guided Launch & Lifecycle Events --- */
  FirebirdResult (*LaunchGuidedSpell)(const FirebirdLaunchRequest* req, uint32_t* outProjRefHandle);
  uint64_t (*SubscribeEvents)(FirebirdEventCallback callback, void* userData);
  FirebirdResult (*UnsubscribeEvents)(uint64_t token);

  /* --- Diagnostics & Reload --- */
  uint32_t (*GetActiveBirdCount)(void);
  uint32_t (*GetBirdLimit)(void);
  FirebirdResult (*ReloadAll)(void);
} FirebirdApiV1;

typedef struct FirebirdApiRequest
{
  uint32_t             structSize;
  uint32_t             requestedVersion;
  const FirebirdApiV1* api;
} FirebirdApiRequest;

typedef const FirebirdApiV1* (*FirebirdGetApiV1Fn)(void);

#ifdef __cplusplus
}
#endif

#endif /* FIREBIRD_PUBLIC_API_H */
