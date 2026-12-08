#!/usr/bin/env python3
"""Deterministic generator for FirebirdSpell.esp (Skyrim SE/AE/VR ESL-flagged plugin).

Master #0: Skyrim.esm (0x00xxxxxx).
All new records defined by FirebirdSpell.esp use master index 0x01 in the ESL local range:

Firebird (Fire Hawk, 0x01000800..0x01000814):
  0x01000800 PROJ FirebirdProj            - Homing fire hawk missile (Firebird\\FirebirdHawk.nif, contact explosion)
  0x01000801 EXPL FirebirdExplosion       - Fireball impact explosion (Magic\\FireBallExp01.nif)
  0x01000802 MGEF FirebirdEffect          - Destruction Fire & Forget Aimed AoE fire damage linked to FirebirdProj
  0x01000803 SPEL FirebirdSpell           - Playable Firebird spell (EitherHand, 25 magicka, 60 fire damage, 15ft AoE)
  0x01000810 SPEL FirebirdTrailSpell      - Hidden silent drop spell used by FireTrail (0 magicka)
  0x01000811 MGEF FirebirdTrailEffect     - Silent Aimed Script effect linked to FirebirdTrailProj
  0x01000812 PROJ FirebirdTrailProj       - Fast invisible downward missile (4000 u/s) triggering FirebirdTrailExpl
  0x01000813 EXPL FirebirdTrailExpl       - Silent invisible explosion placing FirebirdTrailHazard on contact
  0x01000814 HAZD FirebirdTrailHazard     - Burning ground flame patch (Magic\\FireWallFX01.nif, 3.5s, limit=80)

FrostBird (Ice Hawk, 0x01000860..0x01000863 + frost trail 0x01000830..0x01000834):
  0x01000860 PROJ FrostBirdProj           - Homing ice hawk missile (Firebird\\FrostBirdHawk.nif, contact explosion)
  0x01000861 EXPL FrostBirdExplosion      - Frost impact explosion (Magic\\ExplosionFrost01.nif)
  0x01000862 MGEF FrostBirdEffect         - Destruction Fire & Forget Aimed AoE frost damage (Health + Stamina)
  0x01000863 SPEL FrostBirdSpell          - Playable FrostBird spell (EitherHand, 25 magicka, 60 frost damage, 15ft AoE)
  0x01000830 SPEL FrostBirdTrailSpell     - Hidden silent frost drop spell used by trail (0 magicka)
  0x01000831 MGEF FrostBirdTrailEffect    - Silent Aimed Script effect linked to FrostBirdTrailProj
  0x01000832 PROJ FrostBirdTrailProj      - Fast invisible downward missile (4000 u/s) triggering FrostBirdTrailExpl
  0x01000833 EXPL FrostBirdTrailExpl      - Silent invisible explosion placing FrostBirdTrailHazard on contact
  0x01000834 HAZD FrostBirdTrailHazard    - Frost mist ground patch (Magic\\IceHazard01.nif, 3.5s, limit=80)

LightningBird (Shock Hawk, 0x01000870..0x01000884):
  0x01000870 PROJ LightningBirdProj       - Homing shock hawk missile (Firebird\\LightningBirdHawk.nif, contact explosion)
  0x01000871 EXPL LightningBirdExplosion  - Shock impact explosion (Magic\\ExplosionShockMass01.nif)
  0x01000872 MGEF LightningBirdEffect     - Destruction Fire & Forget Aimed AoE shock damage (Health + Magicka)
  0x01000873 SPEL LightningBirdSpell      - Playable LightningBird spell (EitherHand, 25 magicka, 60 shock damage, 15ft AoE)
  0x01000880 SPEL LightningBirdTrailSpell - Hidden silent shock drop spell used by trail (0 magicka)
  0x01000881 MGEF LightningBirdTrailEffect- Silent Aimed Script effect linked to LightningBirdTrailProj
  0x01000882 PROJ LightningBirdTrailProj  - Fast invisible downward missile (4000 u/s) triggering LightningBirdTrailExpl
  0x01000883 EXPL LightningBirdTrailExpl  - Silent invisible explosion placing LightningBirdTrailHazard on contact
  0x01000884 HAZD LightningBirdTrailHazard- Lightning ground patch (Magic\\ShockWallFX01.nif, 3.5s, limit=80)

Ember Drake (0x01000890..0x01000892):
  0x01000890 PROJ EmberDrakeProj          - Homing drake missile (Firebird\\EmberDrake.nif)
  0x01000891 MGEF EmberDrakeEffect        - Fire damage using the Firebird explosion
  0x01000892 SPEL EmberDrakeSpell         - Playable Apprentice Destruction spell

Guardians (0x010008A0..0x010008A6):
  FirebirdBirdLimit GLOB and three timed self enhancements with their own MGEF.

Butterfly Swarms (0x010008B0..0x010008D4):
  0x010008B0..0x010008B4 FireButterfly      - Fire Butterflies swarm spell (5 per cast, 5 perched -> 1s fire detonation)
  0x010008C0..0x010008C4 FrostButterfly     - Frost Butterflies swarm spell (5 per cast, 5 perched -> 1s frost detonation)
  0x010008D0..0x010008D4 LightningButterfly - Lightning Butterflies swarm spell (5 per cast, 5 perched -> 1s shock detonation)

Every vanilla Skyrim.esm FormID, NIF path, and binary subrecord layout was audited directly against Skyrim.esm.
"""

from __future__ import annotations

import pathlib
import struct
import sys

from ButterflyRecords import BUTTERFLY_SPECS, build_butterfly_records
from SpellRecords import (
    VANILLA_EQUIP_EITHER,
    VANILLA_LIGHT_FIREBALL,
    VANILLA_PERK_DESTR_APPR,
    VANILLA_MGEF_IMPACT,
    APPRENTICE_DESTRUCTION_SKILL,
    DAMAGE_AREA_FEET,
    sub,
    zstr,
    rec,
    grup_top,
    obnd,
    build_proj_data,
    build_mgef_data,
    build_spel_spit,
    spell_effect,
    build_fire_projectile,
    build_fire_effect,
    build_fire_spell,
)


# Local FormIDs (master index 0x01 = self; Skyrim remaps 0x800..0xFFF into FE xxx ESL slot).
FID_PROJ_FIREBIRD        = 0x01000800
FID_EXPL_FIREBIRD        = 0x01000801
FID_MGEF_FIREBIRD        = 0x01000802
FID_SPEL_FIREBIRD        = 0x01000803

FID_SPEL_TRAIL           = 0x01000810
FID_MGEF_TRAIL           = 0x01000811
FID_PROJ_TRAIL           = 0x01000812
FID_EXPL_TRAIL           = 0x01000813
FID_HAZD_TRAIL           = 0x01000814

FID_SPEL_FROST_TRAIL     = 0x01000830
FID_MGEF_FROST_TRAIL     = 0x01000831
FID_PROJ_FROST_TRAIL     = 0x01000832
FID_EXPL_FROST_TRAIL     = 0x01000833
FID_HAZD_FROST_TRAIL     = 0x01000834

FID_PROJ_FROSTBIRD       = 0x01000860
FID_EXPL_FROSTBIRD       = 0x01000861
FID_MGEF_FROSTBIRD       = 0x01000862
FID_SPEL_FROSTBIRD       = 0x01000863

FID_PROJ_LIGHTNINGBIRD   = 0x01000870
FID_EXPL_LIGHTNINGBIRD   = 0x01000871
FID_MGEF_LIGHTNINGBIRD   = 0x01000872
FID_SPEL_LIGHTNINGBIRD   = 0x01000873

FID_SPEL_LIGHTNING_TRAIL = 0x01000880
FID_MGEF_LIGHTNING_TRAIL = 0x01000881
FID_PROJ_LIGHTNING_TRAIL = 0x01000882
FID_EXPL_LIGHTNING_TRAIL = 0x01000883
FID_HAZD_LIGHTNING_TRAIL = 0x01000884

FID_PROJ_EMBER_DRAKE     = 0x01000890
FID_MGEF_EMBER_DRAKE     = 0x01000891
FID_SPEL_EMBER_DRAKE     = 0x01000892

FID_GLOB_BIRD_LIMIT      = 0x010008A0
FID_PROJ_FIRE_GUARDIAN   = 0x010008A7
FID_PROJ_FROST_GUARDIAN  = 0x010008A8
FID_PROJ_SHOCK_GUARDIAN  = 0x010008A9
GUARDIAN_SPELLS = (
    (0x010008A1, 0x010008A2, FID_SPEL_FIREBIRD, FID_PROJ_FIRE_GUARDIAN, "FirebirdFireGuardian", "Fire Guardian"),
    (0x010008A3, 0x010008A4, FID_SPEL_FROSTBIRD, FID_PROJ_FROST_GUARDIAN, "FirebirdFrostGuardian", "Frost Guardian"),
    (0x010008A5, 0x010008A6, FID_SPEL_LIGHTNINGBIRD, FID_PROJ_SHOCK_GUARDIAN, "FirebirdLightningGuardian", "Lightning Guardian"),
)
NEXT_OBJECT_ID           = 0x000008D5

# Exported FormID map consumed by tools/CheckInvariants.py for JSON <-> ESP sync verification.
EXPORTED_FORMS: dict[str, tuple[str, int]] = {
    "FirebirdProj": ("PROJ", FID_PROJ_FIREBIRD & 0x00FFFFFF),
    "FirebirdExplosion": ("EXPL", FID_EXPL_FIREBIRD & 0x00FFFFFF),
    "FirebirdEffect": ("MGEF", FID_MGEF_FIREBIRD & 0x00FFFFFF),
    "FirebirdSpell": ("SPEL", FID_SPEL_FIREBIRD & 0x00FFFFFF),
    "FirebirdTrailSpell": ("SPEL", FID_SPEL_TRAIL & 0x00FFFFFF),
    "FirebirdTrailEffect": ("MGEF", FID_MGEF_TRAIL & 0x00FFFFFF),
    "FirebirdTrailProj": ("PROJ", FID_PROJ_TRAIL & 0x00FFFFFF),
    "FirebirdTrailExpl": ("EXPL", FID_EXPL_TRAIL & 0x00FFFFFF),
    "FirebirdTrailHazard": ("HAZD", FID_HAZD_TRAIL & 0x00FFFFFF),
    "FrostBirdProj": ("PROJ", FID_PROJ_FROSTBIRD & 0x00FFFFFF),
    "FrostBirdExplosion": ("EXPL", FID_EXPL_FROSTBIRD & 0x00FFFFFF),
    "FrostBirdEffect": ("MGEF", FID_MGEF_FROSTBIRD & 0x00FFFFFF),
    "FrostBirdSpell": ("SPEL", FID_SPEL_FROSTBIRD & 0x00FFFFFF),
    "FrostBirdTrailSpell": ("SPEL", FID_SPEL_FROST_TRAIL & 0x00FFFFFF),
    "FrostBirdTrailEffect": ("MGEF", FID_MGEF_FROST_TRAIL & 0x00FFFFFF),
    "FrostBirdTrailProj": ("PROJ", FID_PROJ_FROST_TRAIL & 0x00FFFFFF),
    "FrostBirdTrailExpl": ("EXPL", FID_EXPL_FROST_TRAIL & 0x00FFFFFF),
    "FrostBirdTrailHazard": ("HAZD", FID_HAZD_FROST_TRAIL & 0x00FFFFFF),
    "LightningBirdProj": ("PROJ", FID_PROJ_LIGHTNINGBIRD & 0x00FFFFFF),
    "LightningBirdExplosion": ("EXPL", FID_EXPL_LIGHTNINGBIRD & 0x00FFFFFF),
    "LightningBirdEffect": ("MGEF", FID_MGEF_LIGHTNINGBIRD & 0x00FFFFFF),
    "LightningBirdSpell": ("SPEL", FID_SPEL_LIGHTNINGBIRD & 0x00FFFFFF),
    "LightningBirdTrailSpell": ("SPEL", FID_SPEL_LIGHTNING_TRAIL & 0x00FFFFFF),
    "LightningBirdTrailEffect": ("MGEF", FID_MGEF_LIGHTNING_TRAIL & 0x00FFFFFF),
    "LightningBirdTrailProj": ("PROJ", FID_PROJ_LIGHTNING_TRAIL & 0x00FFFFFF),
    "LightningBirdTrailExpl": ("EXPL", FID_EXPL_LIGHTNING_TRAIL & 0x00FFFFFF),
    "LightningBirdTrailHazard": ("HAZD", FID_HAZD_LIGHTNING_TRAIL & 0x00FFFFFF),
    "EmberDrakeProj": ("PROJ", FID_PROJ_EMBER_DRAKE & 0x00FFFFFF),
    "EmberDrakeEffect": ("MGEF", FID_MGEF_EMBER_DRAKE & 0x00FFFFFF),
    "EmberDrakeSpell": ("SPEL", FID_SPEL_EMBER_DRAKE & 0x00FFFFFF),
    "FirebirdBirdLimit": ("GLOB", FID_GLOB_BIRD_LIMIT & 0x00FFFFFF),
}
for guardian_spell, guardian_effect, _attack, guardian_projectile, prefix, _name in GUARDIAN_SPELLS:
    EXPORTED_FORMS[prefix + "Spell"] = ("SPEL", guardian_spell & 0x00FFFFFF)
    EXPORTED_FORMS[prefix + "Effect"] = ("MGEF", guardian_effect & 0x00FFFFFF)
    EXPORTED_FORMS[prefix + "Proj"] = ("PROJ", guardian_projectile & 0x00FFFFFF)
for bspec in BUTTERFLY_SPECS:
    EXPORTED_FORMS[bspec.prefix + "Proj"] = ("PROJ", bspec.proj_fid & 0x00FFFFFF)
    EXPORTED_FORMS[bspec.prefix + "Effect"] = ("MGEF", bspec.cast_mgef_fid & 0x00FFFFFF)
    EXPORTED_FORMS[bspec.prefix + "Spell"] = ("SPEL", bspec.cast_spel_fid & 0x00FFFFFF)
    EXPORTED_FORMS[bspec.prefix + "DetonateEffect"] = ("MGEF", bspec.det_mgef_fid & 0x00FFFFFF)
    EXPORTED_FORMS[bspec.prefix + "DetonateSpell"] = ("SPEL", bspec.det_spel_fid & 0x00FFFFFF)

# Verified vanilla Skyrim.esm FormIDs (master index 0x00) — Fire
VANILLA_SND_FIREBALL_EXP    = 0x0002518E  # MAGDestructionFireballExplosion
VANILLA_SND_FIREBALL_DIST   = 0x0002518F  # MAGDestructionFireballExplosionDistant
VANILLA_IMPACT_FIREBALL_EXP = 0x00026113  # MAGFireball01ImpactSet
VANILLA_SND_FIREWALL_LOOP   = 0x0003E764  # MAGDestructionWallFireLPMSD
VANILLA_IMAD_FIREBALL_EXP   = 0x000439C1  # MAGFireBallExpImod
VANILLA_SPEL_WALL_HAZARD    = 0x0008F3F1  # HazardWallofFireSpell

# Verified vanilla Skyrim.esm FormIDs (master index 0x00) — Frost
VANILLA_IMPACT_FROST_EXP    = 0x00018A2E  # MAGFrost01ImpactSet
VANILLA_KW_MAGIC_FROST      = 0x0001CEAE  # MagicDamageFrost
VANILLA_SHADER_FROST_HIT    = 0x0001F03A  # FrostFXShader
VANILLA_LIGHT_FROST_PROJ    = 0x00020BF4  # MagicLightFrost01
VANILLA_SND_FROST_EXP_2     = 0x00023992  # FXExplosionIceSD
VANILLA_LIGHT_HAND_FROST    = 0x00032DAA  # MagicLightFrostHand01
VANILLA_ART_FROST_HAND      = 0x000334B9  # FrostBoltHandFX01
VANILLA_SND_FROST_LOOP      = 0x0003E5CB  # MAGFrostBiteFireLPMSD
VANILLA_SND_FROST_DRAW      = 0x0003E5E3  # MAGFrostbiteDrawSheatheLPMSD
VANILLA_SND_FROST_RELEASE   = 0x0003EAC6  # MAGIcicleFire2DSD
VANILLA_SND_FROST_CHARGE    = 0x0003EDD5  # MAGIcicleChargeSD
VANILLA_SND_FROST_EXP_1     = 0x0003EDD8  # MAGIcicleImpactBreakSD
VANILLA_SND_FROST_READY     = 0x0003F1F0  # MAGIcicleReadyLPSD
VANILLA_IMAD_FROST_EXP      = 0x0004408A  # MAGFrostExpImod
VANILLA_IMPACT_FROST_STORM  = 0x00049B64  # MAGFrostIceStorm01ImpactSet
VANILLA_SPEL_FROST_HAZARD   = 0x0008F3F5  # HazardWallofFrostSpell
VANILLA_STAT_FROST_INV      = 0x0009DB72  # MAGINVIceSpellArt
VANILLA_SND_FROSTWALL_LOOP  = 0x000BAD15  # MAGFrostWallNodeLP
VANILLA_MGEF_FROST_SLOW     = 0x000B729F  # FrostSlowFFAimed
VANILLA_MGEF_DEEP_FREEZE    = 0x000F3935  # PerkDeepFreezeParalysisFFAimedArea15 (IceStorm)

# Verified vanilla Skyrim.esm FormIDs (master index 0x00) — Shock
VANILLA_KW_MAGIC_SHOCK      = 0x0001CEAF  # MagicDamageShock
VANILLA_SND_SHOCK_EXP_2     = 0x0003C8FC  # Shock explosion secondary sound (from ExplosionShockMass01)
VANILLA_SND_SHOCK_READY     = 0x0003F1F0  # MAGShockReadyLPSD
VANILLA_SND_SHOCK_RELEASE   = 0x0003F206  # MAGShockFFFireSD
VANILLA_SND_SHOCK_DRAW      = 0x0003F208  # MAGShockDrawSheatheLPMSD
VANILLA_SND_SHOCK_CHARGE    = 0x0003F20C  # MAGShockChargeSD
VANILLA_SND_SHOCK_IMPACT    = 0x0003F20D  # MAGShockImpactSD
VANILLA_LIGHT_SHOCK_PROJ    = 0x00056ACA  # MagicLightShockProjectile (from ShockBoltAim)
VANILLA_SHADER_SHOCK_HIT    = 0x00057C67  # ShockFXShader
VANILLA_LIGHT_HAND_SHOCK    = 0x00057C68  # MagicLightShockInHand
VANILLA_SND_SHOCK_LOOP      = 0x00058E2E  # MAGShockConcentrationProjectileLPSD
VANILLA_ART_SHOCK_HAND      = 0x00058E9B  # ShockHandEffects
VANILLA_SPEL_SHOCK_HAZARD   = 0x000591A4  # HazardWallOfShockSpell
VANILLA_IMPACT_SHOCK        = 0x00059ED9  # MAGShockImpactSet
VANILLA_IMAD_SHOCK_EXP      = 0x00091939  # MAGShockExpImod
VANILLA_STAT_SHOCK_INV      = 0x0009FA64  # MAGINVShockSpellArt
VANILLA_SND_SHOCKWALL_LOOP  = 0x000BAD14  # MAGShockWallNodeLP
VANILLA_MGEF_DISINTEGRATE   = 0x000F3F0F  # PerkDisintegrateFFAimedArea (ChainLightning)


# Ground trail hazard tuning: high live limit + 3.5s fade so old patches dissolve smoothly
# while fresh patches keep appearing across the entire flight without hitting a cap.
TRAIL_HAZARD_LIMIT = 80
TRAIL_HAZARD_LIFETIME = 3.5


def build_expl_data(
    *,
    light: int,
    sound1: int,
    sound2: int,
    impact_set: int,
    placed_object: int,
    force: float,
    damage: float,
    radius: float,
    is_radius: float,
    flags: int,
    sound_level: int,
) -> bytes:
    # 52-byte EXPL DATA (verified against Skyrim.esm 000439C0 FireBallExp01 & 00095456 FXSummonHazardPlacer)
    buf = bytearray(52)
    struct.pack_into("<IIIIII", buf, 0x00, light, sound1, sound2, impact_set, placed_object, 0)
    struct.pack_into("<fffff", buf, 0x18, force, damage, radius, is_radius, 0.0)
    struct.pack_into("<II", buf, 0x2C, flags, sound_level)
    return bytes(buf)


def build_hazd_data(
    *,
    limit: int,
    radius_feet: float,
    lifetime: float,
    target_interval: float,
    flags: int,
    spell: int,
    light: int,
    sound: int,
) -> bytes:
    # 40-byte HAZD DATA (verified against Skyrim.esm 000EE9F5, 000590FC, 000591A5)
    return struct.pack(
        "<IffffIIIII",
        limit,
        radius_feet,
        lifetime,
        0.0,  # imageSpaceRadius
        target_interval,
        flags,
        spell,
        light,
        0,  # impactDataSet
        sound,
    )


def build_trail_expl(fid: int, edid: str, full: str, placed_hazd: int) -> bytes:
    return rec(
        "EXPL",
        fid,
        sub("EDID", zstr(edid))
        + obnd()
        + sub("FULL", zstr(full))
        + sub("MODL", zstr("Effects\\FXEmptyObject.nif"))
        + sub(
            "DATA",
            build_expl_data(
                light=0,
                sound1=0,
                sound2=0,
                impact_set=0,
                placed_object=placed_hazd,
                force=0.0,
                damage=0.0,
                radius=16.0,
                is_radius=0.0,
                flags=0x00000142,  # AlwaysUsesWorldOrientation | IgnoreImageSpaceSwap | NoControllerVibration
                sound_level=0,  # Quiet
            ),
        ),
    )


def build_trail_proj(fid: int, edid: str, explosion_fid: int) -> bytes:
    return rec(
        "PROJ",
        fid,
        sub("EDID", zstr(edid))
        + obnd()
        + sub("MODL", zstr("Effects\\FXEmptyObject.nif"))
        + sub(
            "DATA",
            build_proj_data(
                flags=0x0002,  # kExplosion on floor contact
                proj_type=0x0001,  # kMissile
                gravity=0.0,
                speed=4000.0,
                proj_range=2500.0,
                light=0,
                explosion=explosion_fid,
                sound_loop=0,
                fade_out=0.1,
                force=0.0,
                collision_radius=6.0,
                relaunch_interval=0.25,
            ),
        )
        + sub("NAM1", b"\x00")
        + sub("VNAM", struct.pack("<I", 0)),
    )


def build_elemental_hawk_proj(fid: int, prefix: str, name: str, light: int, explosion: int, sound: int) -> bytes:
    return rec(
        "PROJ",
        fid,
        sub("EDID", zstr(prefix + "Proj"))
        + obnd(-66, -51, -10, 66, 27, 8)
        + sub("FULL", zstr(name))
        + sub("MODL", zstr(f"Firebird\\{name}Hawk.nif"))
        + sub(
            "DATA",
            build_proj_data(
                flags=0x0002,
                proj_type=0x0001,
                gravity=0.0,
                speed=900.0,
                proj_range=12000.0,
                light=light,
                explosion=explosion,
                sound_loop=sound,
                fade_out=0.5,
                force=1.5,
                collision_radius=18.0,
                relaunch_interval=0.25,
            ),
        )
        + sub("NAM1", b"\x00")
        + sub("VNAM", struct.pack("<I", 1)),
    )


def build_trail_mgef(fid: int, edid: str, full: str, proj_fid: int, expl_fid: int) -> bytes:
    return rec(
        "MGEF",
        fid,
        sub("EDID", zstr(edid))
        + sub("FULL", zstr(full))
        + sub(
            "DATA",
            build_mgef_data(
                flags=0x04008E10,  # NoHitEvent | NoDuration | NoMagnitude | NoArea | HideInUI | Painless
                base_cost=0.0,
                skill=-1,
                resist=-1,
                light=0,
                taper_weight=0.0,
                hit_shader=0,
                min_skill=0,
                spellmaking_area=0,
                cast_time=0.0,
                taper_curve=0.0,
                taper_duration=0.0,
                archetype=1,  # Script (no direct actor hit; explosion places ground hazard)
                primary_av=-1,
                projectile=proj_fid,
                explosion=expl_fid,
                cast_type=1,  # Fire and Forget
                delivery=2,  # Aimed
                casting_art=0,
                impact_set=0,
                sound_level=0,  # Silent
            ),
        ),
    )


def build_trail_spel(fid: int, edid: str, full: str, mgef_fid: int) -> bytes:
    return rec(
        "SPEL",
        fid,
        sub("EDID", zstr(edid))
        + obnd()
        + sub("FULL", zstr(full))
        + sub("ETYP", struct.pack("<I", VANILLA_EQUIP_EITHER))
        + sub("DESC", b"\x00")
        + sub(
            "SPIT",
            build_spel_spit(
                cost=0,
                flags=0x00B00001,  # CostOverride | IgnoreResistance | NoAbsorb | NoDualCastMods
                charge_time=0.0,
                cast_type=1,
                delivery=2,
                half_cost_perk=0,
            ),
        )
        + spell_effect(mgef_fid, 0.0),
    )


def build_guardian_enhancement(spell: int, effect: int, prefix: str, name: str) -> tuple[bytes, bytes]:
    marker = rec(
        "MGEF",
        effect,
        sub("EDID", zstr(prefix + "Effect"))
        + sub("FULL", zstr(name))
        + sub(
            "DATA",
            build_mgef_data(
                flags=0x00000C00,  # NoMagnitude | NoArea, duration remains active.
                base_cost=1.0,
                skill=20,  # Destruction
                resist=-1,
                light=0,
                taper_weight=0.0,
                hit_shader=0,
                min_skill=APPRENTICE_DESTRUCTION_SKILL,
                spellmaking_area=0,
                cast_time=0.35,
                taper_curve=0.0,
                taper_duration=0.0,
                archetype=1,  # Script marker observed by the SKSE runtime.
                primary_av=-1,
                projectile=0,
                explosion=0,
                cast_type=1,
                delivery=0,  # Self
                casting_art=0,
                impact_set=0,
                sound_level=1,
            ),
        )
        + sub("DNAM", zstr("For <dur> seconds, a guardian appears every 3 seconds and attacks a nearby enemy.")),
    )
    enhancement = rec(
        "SPEL",
        spell,
        sub("EDID", zstr(prefix + "Spell"))
        + obnd()
        + sub("FULL", zstr(name))
        + sub("ETYP", struct.pack("<I", VANILLA_EQUIP_EITHER))
        + sub("DESC", b"\x00")
        + sub(
            "SPIT",
            build_spel_spit(
                cost=50,
                flags=0x00000001,
                charge_time=0.35,
                cast_type=1,
                delivery=0,
                half_cost_perk=VANILLA_PERK_DESTR_APPR,
            ),
        )
        + spell_effect(effect, 0.0, duration=30),
    )
    return marker, enhancement


def build_firebird_esp() -> bytes:
    # 1. EXPL records (6)
    expl_firebird = rec(
        "EXPL",
        FID_EXPL_FIREBIRD,
        sub("EDID", zstr("FirebirdExplosion"))
        + obnd(-57, -60, -9, 57, 60, 33)
        + sub("FULL", zstr("Firebird Explosion"))
        + sub("MODL", zstr("Magic\\FireBallExp01.nif"))
        + sub("MNAM", struct.pack("<I", VANILLA_IMAD_FIREBALL_EXP))
        + sub(
            "DATA",
            build_expl_data(
                light=VANILLA_LIGHT_FIREBALL,
                sound1=VANILLA_SND_FIREBALL_EXP,
                sound2=VANILLA_SND_FIREBALL_DIST,
                impact_set=VANILLA_IMPACT_FIREBALL_EXP,
                placed_object=0,
                force=40.0,
                damage=0.0,
                radius=240.0,
                is_radius=512.0,
                flags=0x00000041,
                sound_level=1,
            ),
        ),
    )

    expl_trail = build_trail_expl(FID_EXPL_TRAIL, "FirebirdTrailExpl", "Firebird Trail Impact", FID_HAZD_TRAIL)

    expl_frostbird = rec(
        "EXPL",
        FID_EXPL_FROSTBIRD,
        sub("EDID", zstr("FrostBirdExplosion"))
        + obnd(-222, -215, -26, 222, 201, 223)
        + sub("FULL", zstr("FrostBird Explosion"))
        + sub("MODL", zstr("Magic\\ExplosionFrost01.nif"))
        + sub("MNAM", struct.pack("<I", VANILLA_IMAD_FROST_EXP))
        + sub(
            "DATA",
            build_expl_data(
                light=VANILLA_LIGHT_FROST_PROJ,
                sound1=VANILLA_SND_FROST_EXP_1,
                sound2=VANILLA_SND_FROST_EXP_2,
                impact_set=VANILLA_IMPACT_FROST_EXP,
                placed_object=0,
                force=40.0,
                damage=0.0,
                radius=240.0,
                is_radius=512.0,
                flags=0x00000041,
                sound_level=1,
            ),
        ),
    )

    expl_frost_trail = build_trail_expl(
        FID_EXPL_FROST_TRAIL, "FrostBirdTrailExpl", "FrostBird Trail Impact", FID_HAZD_FROST_TRAIL
    )

    expl_lightningbird = rec(
        "EXPL",
        FID_EXPL_LIGHTNINGBIRD,
        sub("EDID", zstr("LightningBirdExplosion"))
        + obnd(-120, -120, -24, 120, 120, 120)
        + sub("FULL", zstr("LightningBird Explosion"))
        + sub("MODL", zstr("Magic\\ExplosionShockMass01.nif"))
        + sub("MNAM", struct.pack("<I", VANILLA_IMAD_SHOCK_EXP))
        + sub(
            "DATA",
            build_expl_data(
                light=VANILLA_LIGHT_SHOCK_PROJ,
                sound1=VANILLA_SND_SHOCK_IMPACT,
                sound2=VANILLA_SND_SHOCK_EXP_2,
                impact_set=VANILLA_IMPACT_SHOCK,
                placed_object=0,
                force=40.0,
                damage=0.0,
                radius=240.0,
                is_radius=512.0,
                flags=0x00000041,
                sound_level=1,
            ),
        ),
    )

    expl_lightning_trail = build_trail_expl(
        FID_EXPL_LIGHTNING_TRAIL, "LightningBirdTrailExpl", "LightningBird Trail Impact", FID_HAZD_LIGHTNING_TRAIL
    )

    # 2. HAZD records (3)
    hazd_trail = rec(
        "HAZD",
        FID_HAZD_TRAIL,
        sub("EDID", zstr("FirebirdTrailHazard"))
        + obnd(-100, -86, -16, 99, 145, 51)
        + sub("FULL", zstr("Firebird Flames"))
        + sub("MODL", zstr("Magic\\FireWallFX01.nif"))
        + sub(
            "DATA",
            build_hazd_data(
                limit=TRAIL_HAZARD_LIMIT,
                radius_feet=3.5,
                lifetime=TRAIL_HAZARD_LIFETIME,
                target_interval=0.3,
                flags=0x00000014,  # kAlignToNormal | kDropToGround
                spell=VANILLA_SPEL_WALL_HAZARD,
                light=0,
                sound=VANILLA_SND_FIREWALL_LOOP,
            ),
        ),
    )

    hazd_frost_trail = rec(
        "HAZD",
        FID_HAZD_FROST_TRAIL,
        sub("EDID", zstr("FrostBirdTrailHazard"))
        + obnd()
        + sub("FULL", zstr("FrostBird Frost Trail"))
        + sub("MODL", zstr("Magic\\IceHazard01.nif"))
        + sub(
            "DATA",
            build_hazd_data(
                limit=TRAIL_HAZARD_LIMIT,
                radius_feet=3.5,
                lifetime=TRAIL_HAZARD_LIFETIME,
                target_interval=0.3,
                flags=0x00000014,  # kAlignToNormal | kDropToGround
                spell=VANILLA_SPEL_FROST_HAZARD,
                light=0,
                sound=VANILLA_SND_FROSTWALL_LOOP,
            ),
        ),
    )

    hazd_lightning_trail = rec(
        "HAZD",
        FID_HAZD_LIGHTNING_TRAIL,
        sub("EDID", zstr("LightningBirdTrailHazard"))
        + obnd(-90, -90, -16, 90, 90, 64)
        + sub("FULL", zstr("LightningBird Shock Trail"))
        + sub("MODL", zstr("Magic\\ShockWallFX01.nif"))
        + sub(
            "DATA",
            build_hazd_data(
                limit=TRAIL_HAZARD_LIMIT,
                radius_feet=3.5,
                lifetime=TRAIL_HAZARD_LIFETIME,
                target_interval=0.3,
                flags=0x00000014,  # kAlignToNormal | kDropToGround
                spell=VANILLA_SPEL_SHOCK_HAZARD,
                light=0,
                sound=VANILLA_SND_SHOCKWALL_LOOP,
            ),
        ),
    )

    # 3. PROJ records
    proj_firebird = build_fire_projectile(
        FID_PROJ_FIREBIRD, "Firebird", "Firebird", r"Firebird\FirebirdHawk.nif", (-66, -51, -10, 66, 27, 8), explosion=FID_EXPL_FIREBIRD,
    )
    proj_fire_guardian = build_fire_projectile(
        FID_PROJ_FIRE_GUARDIAN, "FirebirdFireGuardian", "Firebird", r"Firebird\FirebirdHawk.nif",
        (-66, -51, -10, 66, 27, 8), explosion=FID_EXPL_FIREBIRD,
    )
    proj_drake = build_fire_projectile(
        FID_PROJ_EMBER_DRAKE, "EmberDrake", "Ember Drake", r"Firebird\EmberDrake.nif", (-68, -68, -11, 68, 49, 22), explosion=FID_EXPL_FIREBIRD,
    )

    proj_trail = build_trail_proj(FID_PROJ_TRAIL, "FirebirdTrailProj", FID_EXPL_TRAIL)

    proj_frostbird = build_elemental_hawk_proj(
        FID_PROJ_FROSTBIRD, "FrostBird", "FrostBird", VANILLA_LIGHT_FROST_PROJ, FID_EXPL_FROSTBIRD, VANILLA_SND_FROST_LOOP,
    )
    proj_frost_guardian = build_elemental_hawk_proj(
        FID_PROJ_FROST_GUARDIAN, "FirebirdFrostGuardian", "FrostBird",
        VANILLA_LIGHT_FROST_PROJ, FID_EXPL_FROSTBIRD, VANILLA_SND_FROST_LOOP,
    )

    proj_frost_trail = build_trail_proj(FID_PROJ_FROST_TRAIL, "FrostBirdTrailProj", FID_EXPL_FROST_TRAIL)

    proj_lightningbird = build_elemental_hawk_proj(
        FID_PROJ_LIGHTNINGBIRD, "LightningBird", "LightningBird",
        VANILLA_LIGHT_SHOCK_PROJ, FID_EXPL_LIGHTNINGBIRD, VANILLA_SND_SHOCK_LOOP,
    )
    proj_shock_guardian = build_elemental_hawk_proj(
        FID_PROJ_SHOCK_GUARDIAN, "FirebirdLightningGuardian", "LightningBird",
        VANILLA_LIGHT_SHOCK_PROJ, FID_EXPL_LIGHTNINGBIRD, VANILLA_SND_SHOCK_LOOP,
    )

    proj_lightning_trail = build_trail_proj(
        FID_PROJ_LIGHTNING_TRAIL, "LightningBirdTrailProj", FID_EXPL_LIGHTNING_TRAIL
    )

    # 4. MGEF records (7)
    sndd_frostbird = struct.pack(
        "<IIIIIIII",
        0, VANILLA_SND_FROST_DRAW,
        1, VANILLA_SND_FROST_CHARGE,
        2, VANILLA_SND_FROST_READY,
        3, VANILLA_SND_FROST_RELEASE,
    )

    sndd_lightningbird = struct.pack(
        "<IIIIIIII",
        0, VANILLA_SND_SHOCK_DRAW,
        1, VANILLA_SND_SHOCK_CHARGE,
        2, VANILLA_SND_SHOCK_READY,
        3, VANILLA_SND_SHOCK_RELEASE,
    )

    mgef_firebird = build_fire_effect(FID_MGEF_FIREBIRD, "Firebird", "Firebird", FID_PROJ_FIREBIRD, "fiery hawk", explosion=FID_EXPL_FIREBIRD)
    mgef_drake = build_fire_effect(FID_MGEF_EMBER_DRAKE, "EmberDrake", "Ember Drake", FID_PROJ_EMBER_DRAKE, "fire drake", explosion=FID_EXPL_FIREBIRD)

    mgef_trail = build_trail_mgef(
        FID_MGEF_TRAIL, "FirebirdTrailEffect", "Firebird Trail Drop", FID_PROJ_TRAIL, FID_EXPL_TRAIL
    )

    mgef_frostbird = rec(
        "MGEF",
        FID_MGEF_FROSTBIRD,
        sub("EDID", zstr("FrostBirdEffect"))
        + sub("FULL", zstr("FrostBird"))
        + sub("MDOB", struct.pack("<I", VANILLA_STAT_FROST_INV))
        + sub("KSIZ", struct.pack("<I", 1))
        + sub("KWDA", struct.pack("<I", VANILLA_KW_MAGIC_FROST))
        + sub(
            "DATA",
            build_mgef_data(
                flags=0x10221005,
                base_cost=2.3,
                skill=20,  # Destruction
                resist=43,  # FrostResist
                light=VANILLA_LIGHT_HAND_FROST,
                taper_weight=0.0,
                hit_shader=VANILLA_SHADER_FROST_HIT,
                min_skill=APPRENTICE_DESTRUCTION_SKILL,
                spellmaking_area=DAMAGE_AREA_FEET,
                cast_time=0.35,
                taper_curve=0.0,
                taper_duration=0.0,
                archetype=5,  # DualValueModifier (Health + Stamina, matching vanilla frost spells)
                primary_av=24,  # Health
                secondary_av=26,  # Stamina
                second_av_weight=1.0,
                projectile=FID_PROJ_FROSTBIRD,
                explosion=FID_EXPL_FROSTBIRD,
                cast_type=1,
                delivery=2,
                casting_art=VANILLA_ART_FROST_HAND,
                impact_set=VANILLA_IMPACT_FROST_STORM,
                sound_level=1,
            ),
        )
        + sub("SNDD", sndd_frostbird)
        + sub(
            "DNAM",
            zstr(
                "Releases a homing frost hawk that leaves a freezing mist trail and explodes on impact "
                "for <mag> points of frost damage to Health and Stamina."
            ),
        ),
    )

    mgef_frost_trail = build_trail_mgef(
        FID_MGEF_FROST_TRAIL, "FrostBirdTrailEffect", "FrostBird Trail Drop", FID_PROJ_FROST_TRAIL, FID_EXPL_FROST_TRAIL
    )

    mgef_lightningbird = rec(
        "MGEF",
        FID_MGEF_LIGHTNINGBIRD,
        sub("EDID", zstr("LightningBirdEffect"))
        + sub("FULL", zstr("LightningBird"))
        + sub("MDOB", struct.pack("<I", VANILLA_STAT_SHOCK_INV))
        + sub("KSIZ", struct.pack("<I", 1))
        + sub("KWDA", struct.pack("<I", VANILLA_KW_MAGIC_SHOCK))
        + sub(
            "DATA",
            build_mgef_data(
                flags=0x10221005,
                base_cost=2.3,
                skill=20,  # Destruction
                resist=42,  # ElectricResist (verified against Skyrim.esm Shock MGEFs)
                light=VANILLA_LIGHT_HAND_SHOCK,
                taper_weight=0.0,
                hit_shader=VANILLA_SHADER_SHOCK_HIT,
                min_skill=APPRENTICE_DESTRUCTION_SKILL,
                spellmaking_area=DAMAGE_AREA_FEET,
                cast_time=0.35,
                taper_curve=0.0,
                taper_duration=0.0,
                archetype=5,  # DualValueModifier (Health + half Magicka, matching vanilla shock spells)
                primary_av=24,  # Health
                secondary_av=25,  # Magicka
                second_av_weight=0.5,
                projectile=FID_PROJ_LIGHTNINGBIRD,
                explosion=FID_EXPL_LIGHTNINGBIRD,
                cast_type=1,
                delivery=2,
                casting_art=VANILLA_ART_SHOCK_HAND,
                impact_set=VANILLA_IMPACT_SHOCK,
                sound_level=1,
            ),
        )
        + sub("SNDD", sndd_lightningbird)
        + sub(
            "DNAM",
            zstr(
                "Releases a homing lightning hawk that leaves an electrified trail and explodes on impact "
                "for <mag> points of shock damage to Health and half that to Magicka."
            ),
        ),
    )

    mgef_lightning_trail = build_trail_mgef(
        FID_MGEF_LIGHTNING_TRAIL,
        "LightningBirdTrailEffect",
        "LightningBird Trail Drop",
        FID_PROJ_LIGHTNING_TRAIL,
        FID_EXPL_LIGHTNING_TRAIL,
    )

    # 5. SPEL records (7)
    spel_firebird = build_fire_spell(FID_SPEL_FIREBIRD, "Firebird", "Firebird", FID_MGEF_FIREBIRD)
    spel_drake = build_fire_spell(FID_SPEL_EMBER_DRAKE, "EmberDrake", "Ember Drake", FID_MGEF_EMBER_DRAKE)

    spel_trail = build_trail_spel(FID_SPEL_TRAIL, "FirebirdTrailSpell", "Firebird Trail", FID_MGEF_TRAIL)

    spel_frostbird = rec(
        "SPEL",
        FID_SPEL_FROSTBIRD,
        sub("EDID", zstr("FrostBirdSpell"))
        + obnd()
        + sub("FULL", zstr("FrostBird"))
        + sub("MDOB", struct.pack("<I", VANILLA_STAT_FROST_INV))
        + sub("ETYP", struct.pack("<I", VANILLA_EQUIP_EITHER))
        + sub("DESC", b"\x00")
        + sub(
            "SPIT",
            build_spel_spit(
                cost=25,
                flags=0x00000001,
                charge_time=0.35,
                cast_type=1,
                delivery=2,
                half_cost_perk=VANILLA_PERK_DESTR_APPR,
            ),
        )
        + spell_effect(FID_MGEF_FROSTBIRD, 60.0, area=DAMAGE_AREA_FEET)
        + spell_effect(VANILLA_MGEF_FROST_SLOW, 50.0, duration=5)
        + spell_effect(VANILLA_MGEF_DEEP_FREEZE, 0.0, area=DAMAGE_AREA_FEET, duration=3)
        + spell_effect(VANILLA_MGEF_IMPACT, 0.25),
    )

    spel_frost_trail = build_trail_spel(
        FID_SPEL_FROST_TRAIL, "FrostBirdTrailSpell", "FrostBird Trail", FID_MGEF_FROST_TRAIL
    )

    spel_lightningbird = rec(
        "SPEL",
        FID_SPEL_LIGHTNINGBIRD,
        sub("EDID", zstr("LightningBirdSpell"))
        + obnd()
        + sub("FULL", zstr("LightningBird"))
        + sub("MDOB", struct.pack("<I", VANILLA_STAT_SHOCK_INV))
        + sub("ETYP", struct.pack("<I", VANILLA_EQUIP_EITHER))
        + sub("DESC", b"\x00")
        + sub(
            "SPIT",
            build_spel_spit(
                cost=25,
                flags=0x00000001,
                charge_time=0.35,
                cast_type=1,
                delivery=2,
                half_cost_perk=VANILLA_PERK_DESTR_APPR,
            ),
        )
        + spell_effect(FID_MGEF_LIGHTNINGBIRD, 60.0, area=DAMAGE_AREA_FEET)
        + spell_effect(VANILLA_MGEF_IMPACT, 0.25)
        + spell_effect(VANILLA_MGEF_DISINTEGRATE, 200.0, area=DAMAGE_AREA_FEET, duration=1),
    )

    spel_lightning_trail = build_trail_spel(
        FID_SPEL_LIGHTNING_TRAIL, "LightningBirdTrailSpell", "LightningBird Trail", FID_MGEF_LIGHTNING_TRAIL
    )

    guardian_records = [
        build_guardian_enhancement(spell, effect, prefix, name)
        for spell, effect, _attack, _projectile, prefix, name in GUARDIAN_SPELLS
    ]
    butterfly_records = [build_butterfly_records(bspec) for bspec in BUTTERFLY_SPECS]
    bird_limit = rec(
        "GLOB", FID_GLOB_BIRD_LIMIT,
        sub("EDID", zstr("FirebirdBirdLimit")) + sub("FNAM", b"l") + sub("FLTV", struct.pack("<f", 6.0)),
    )
    body = (
        grup_top("GLOB", bird_limit)
        + grup_top(
            "MGEF",
            mgef_firebird
            + mgef_trail
            + mgef_frostbird
            + mgef_frost_trail
            + mgef_lightningbird
            + mgef_lightning_trail
            + mgef_drake
            + b"".join(marker for marker, _ in guardian_records)
            + b"".join(cast_mgef + det_mgef for _, cast_mgef, _, det_mgef, _ in butterfly_records),
        )
        + grup_top(
            "SPEL",
            spel_firebird
            + spel_trail
            + spel_frostbird
            + spel_frost_trail
            + spel_lightningbird
            + spel_lightning_trail
            + spel_drake
            + b"".join(spell for _, spell in guardian_records)
            + b"".join(cast_spel + det_spel for _, _, cast_spel, _, det_spel in butterfly_records),
        )
        + grup_top(
            "PROJ",
            proj_firebird
            + proj_trail
            + proj_frostbird
            + proj_frost_trail
            + proj_lightningbird
            + proj_lightning_trail
            + proj_drake
            + proj_fire_guardian
            + proj_frost_guardian
            + proj_shock_guardian
            + b"".join(proj for proj, _, _, _, _ in butterfly_records),
        )
        + grup_top(
            "EXPL",
            expl_firebird
            + expl_trail
            + expl_frostbird
            + expl_frost_trail
            + expl_lightningbird
            + expl_lightning_trail,
        )
        + grup_top("HAZD", hazd_trail + hazd_frost_trail + hazd_lightning_trail)
    )

    num_records_and_grups = len(EXPORTED_FORMS) + 6
    tes4_payload = (
        sub("HEDR", struct.pack("<fII", 1.70, num_records_and_grups, NEXT_OBJECT_ID))
        + sub("CNAM", zstr("Sequoia"))
        + sub("SNAM", zstr("Elemental homing hawks, guardians, Ember Drake and butterfly swarms (ESL)"))
        + sub("MAST", zstr("Skyrim.esm"))
        + sub("DATA", struct.pack("<Q", 0))
        + sub("INTV", struct.pack("<I", 1))
    )
    # TES4 flag 0x00000200 = Light Master (ESL / FE slot)
    tes4_rec = rec("TES4", 0, tes4_payload, flags=0x00000200)
    return tes4_rec + body


def default_output_path() -> pathlib.Path:
    return pathlib.Path(__file__).resolve().parent.parent / "content" / "FirebirdSpell.esp"


def main(argv: list[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    check_mode = False
    if "--check" in args:
        check_mode = True
        args = [a for a in args if a != "--check"]

    out_path = pathlib.Path(args[0]) if args else default_output_path()
    blob = build_firebird_esp()

    if check_mode:
        if not out_path.is_file():
            print(f"FAIL: {out_path} does not exist (run 'python tools/BuildEsp.py')", file=sys.stderr)
            return 1
        actual = out_path.read_bytes()
        if actual != blob:
            print(
                f"FAIL: {out_path} is out of date ({len(actual)} bytes vs {len(blob)} expected). "
                "Run 'python tools/BuildEsp.py'.",
                file=sys.stderr,
            )
            return 1
        print(f"OK: {out_path.name} matches BuildEsp.py ({len(blob)} bytes, ESL flag=0x200)")
        return 0

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(blob)
    print(f"Generated {out_path} ({len(blob)} bytes, ESL flag=0x200)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
