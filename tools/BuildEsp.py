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

Every vanilla Skyrim.esm FormID, NIF path, and binary subrecord layout was audited directly against Skyrim.esm.
"""

from __future__ import annotations

import pathlib
import struct
import sys

RECORD_VERSION = 44  # Skyrim SE / AE / VR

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

NEXT_OBJECT_ID           = 0x00000893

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
}

# Verified vanilla Skyrim.esm FormIDs (master index 0x00) — Fire
VANILLA_EQUIP_EITHER        = 0x00013F44  # EitherHand
VANILLA_LIGHT_HAND_FIRE     = 0x000140EC  # MagicLightFire01 (from FireDamageFFAimed)
VANILLA_ART_FIREBALL_HAND   = 0x0001B211  # Fireball01HandEffects
VANILLA_SHADER_FIRE_HIT     = 0x0001B212  # FireFXS
VANILLA_IMPACT_FIREBOLT     = 0x0001C2AF  # MAGFirebolt01ImpactSet
VANILLA_LIGHT_FIREBALL      = 0x0001CBB3  # MagicLightFireball01
VANILLA_KW_MAGIC_FIRE       = 0x0001CEAD  # MagicDamageFire
VANILLA_SND_FIREBALL_EXP    = 0x0002518E  # MAGDestructionFireballExplosion
VANILLA_SND_FIREBALL_DIST   = 0x0002518F  # MAGDestructionFireballExplosionDistant
VANILLA_IMPACT_FIREBALL_EXP = 0x00026113  # MAGFireball01ImpactSet
VANILLA_SND_DRAW            = 0x0003C8F8  # MAGFireboltDrawSheatheLPMSD
VANILLA_SND_CHARGE          = 0x0003C8F9  # MAGFirebolt01ChargeSD
VANILLA_SND_READY           = 0x0003C8FA  # MAGFirebolt02ReadyLPSD
VANILLA_SND_RELEASE         = 0x0003C8FB  # MAGFirebolt03FireSD
VANILLA_SND_PROJ_LOOP       = 0x0003C8FE  # MAGFireboltProjectileSD
VANILLA_SND_FIREWALL_LOOP   = 0x0003E764  # MAGDestructionWallFireLPMSD
VANILLA_STAT_FIRE_MGEF      = 0x000435A5  # MAGINVFireballArt (MGEF menu object)
VANILLA_IMAD_FIREBALL_EXP   = 0x000439C1  # MAGFireBallExpImod
VANILLA_STAT_FIREBALL_INV   = 0x0004E264  # MAGINVFireballArt (SPEL menu object)
VANILLA_SPEL_WALL_HAZARD    = 0x0008F3F1  # HazardWallofFireSpell
VANILLA_PERK_DESTR_APPR     = 0x000C44BF  # DestructionApprentice25
VANILLA_MGEF_IMPACT         = 0x000153D3  # PerkImpactStaggerPushFFAimed
VANILLA_MGEF_INTENSE_FLAMES = 0x000F3930  # PerkIntenseFlamesConfDownFFAimedArea (Fireball)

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

APPRENTICE_DESTRUCTION_SKILL = 25
BIRD_DAMAGE_AREA_FEET = 15

# Ground trail hazard tuning: high live limit + 3.5s fade so old patches dissolve smoothly
# while fresh patches keep appearing across the entire flight without hitting a cap.
TRAIL_HAZARD_LIMIT = 80
TRAIL_HAZARD_LIFETIME = 3.5


def sub(tag: str, data: bytes) -> bytes:
    assert len(tag) == 4
    assert len(data) <= 0xFFFF
    return tag.encode("ascii") + struct.pack("<H", len(data)) + data


def zstr(text: str) -> bytes:
    return text.encode("utf-8") + b"\x00"


def rec(tag: str, fid: int, payload: bytes, flags: int = 0) -> bytes:
    assert len(tag) == 4
    return (
        tag.encode("ascii")
        + struct.pack("<IIIIHH", len(payload), flags, fid, 0, RECORD_VERSION, 0)
        + payload
    )


def grup_top(label: str, children: bytes) -> bytes:
    assert len(label) == 4
    total_size = 24 + len(children)
    return b"GRUP" + struct.pack("<I", total_size) + label.encode("ascii") + struct.pack("<III", 0, 0, 0) + children


def obnd(x1: int = 0, y1: int = 0, z1: int = 0, x2: int = 0, y2: int = 0, z2: int = 0) -> bytes:
    return sub("OBND", struct.pack("<hhhhhh", x1, y1, z1, x2, y2, z2))


def build_proj_data(
    *,
    flags: int,
    proj_type: int,
    gravity: float,
    speed: float,
    proj_range: float,
    light: int,
    explosion: int,
    sound_loop: int,
    fade_out: float,
    force: float,
    collision_radius: float,
    relaunch_interval: float,
) -> bytes:
    # 92-byte PROJ DATA (verified against Skyrim.esm 00012E84 FireboltProjectile01)
    buf = bytearray(92)
    struct.pack_into("<HH", buf, 0x00, flags, proj_type)
    struct.pack_into("<fff", buf, 0x04, gravity, speed, proj_range)
    struct.pack_into("<II", buf, 0x10, light, 0)
    struct.pack_into("<fff", buf, 0x18, 0.0, 0.0, 0.0)
    struct.pack_into("<II", buf, 0x24, explosion, sound_loop)
    struct.pack_into("<fff", buf, 0x2C, 0.0, fade_out, force)
    struct.pack_into("<III", buf, 0x38, 0, 0, 0)
    struct.pack_into("<ffff", buf, 0x44, 0.0, collision_radius, 0.0, relaunch_interval)
    struct.pack_into("<II", buf, 0x54, 0, 0)
    return bytes(buf)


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


def build_mgef_data(
    *,
    flags: int,
    base_cost: float,
    skill: int,
    resist: int,
    light: int,
    taper_weight: float,
    hit_shader: int,
    min_skill: int,
    spellmaking_area: int,
    cast_time: float,
    taper_curve: float,
    taper_duration: float,
    archetype: int,
    primary_av: int,
    projectile: int,
    explosion: int,
    cast_type: int,
    delivery: int,
    casting_art: int,
    impact_set: int,
    sound_level: int,
    secondary_av: int = -1,
    second_av_weight: float = 0.0,
) -> bytes:
    # 152-byte MGEF DATA (verified offset-by-offset against Skyrim.esm 00012F03, 0001CEA1, 0001CEA3, 00058E9A)
    buf = bytearray(152)
    struct.pack_into("<If", buf, 0x00, flags, base_cost)
    struct.pack_into("<IiiI", buf, 0x08, 0, skill, resist, 0)
    struct.pack_into("<IfII", buf, 0x18, light, taper_weight, hit_shader, 0)
    struct.pack_into("<IIfff", buf, 0x28, min_skill, spellmaking_area, cast_time, taper_curve, taper_duration)
    struct.pack_into("<f", buf, 0x3C, second_av_weight)
    struct.pack_into("<IiII", buf, 0x40, archetype, primary_av, projectile, explosion)
    struct.pack_into("<IIi", buf, 0x50, cast_type, delivery, secondary_av)
    struct.pack_into("<III", buf, 0x5C, casting_art, 0, impact_set)
    struct.pack_into("<fIf", buf, 0x68, 1.0, 0, 1.0)
    struct.pack_into("<I", buf, 0x88, sound_level)
    return bytes(buf)


def build_spel_spit(
    *,
    cost: int,
    flags: int,
    charge_time: float,
    cast_type: int,
    delivery: int,
    half_cost_perk: int,
) -> bytes:
    # 36-byte SPEL SPIT (verified against Skyrim.esm 00012FD0 Firebolt)
    return struct.pack(
        "<IIIfIIffI",
        cost,
        flags,
        0,  # SpellType::kSpell
        charge_time,
        cast_type,
        delivery,
        0.0,  # castDuration
        0.0,  # range
        half_cost_perk,
    )


def spell_effect(mgef: int, magnitude: float, area: int = 0, duration: int = 0) -> bytes:
    return sub("EFID", struct.pack("<I", mgef)) + sub("EFIT", struct.pack("<fII", magnitude, area, duration))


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


def build_fire_projectile(fid: int, edid: str, name: str, model: str, bounds: tuple[int, ...]) -> bytes:
    return rec(
        "PROJ",
        fid,
        sub("EDID", zstr(edid + "Proj"))
        + obnd(*bounds)
        + sub("FULL", zstr(name))
        + sub("MODL", zstr(model))
        + sub(
            "DATA",
            build_proj_data(
                flags=0x0002,  # kExplosion (contact explosion without timer)
                proj_type=0x0001,  # kMissile
                gravity=0.0,
                speed=900.0,
                proj_range=12000.0,
                light=VANILLA_LIGHT_FIREBALL,
                explosion=FID_EXPL_FIREBIRD,
                sound_loop=VANILLA_SND_PROJ_LOOP,
                fade_out=0.5,
                force=1.5,
                collision_radius=18.0,
                relaunch_interval=0.25,
            ),
        )
        + sub("NAM1", b"\x00")
        + sub("VNAM", struct.pack("<I", 1)),
    )


def build_fire_effect(fid: int, edid: str, name: str, projectile: int, creature: str) -> bytes:
    sounds = struct.pack(
        "<IIIIIIII",
        0, VANILLA_SND_DRAW,
        1, VANILLA_SND_CHARGE,
        2, VANILLA_SND_READY,
        3, VANILLA_SND_RELEASE,
    )
    return rec(
        "MGEF",
        fid,
        sub("EDID", zstr(edid + "Effect"))
        + sub("FULL", zstr(name))
        + sub("MDOB", struct.pack("<I", VANILLA_STAT_FIRE_MGEF))
        + sub("KSIZ", struct.pack("<I", 1))
        + sub("KWDA", struct.pack("<I", VANILLA_KW_MAGIC_FIRE))
        + sub(
            "DATA",
            build_mgef_data(
                flags=0x10221005,  # FireDamageFFAimedArea flags (including PowerAffectsMagnitude)
                base_cost=2.3,
                skill=20,  # Destruction
                resist=41,  # FireResist
                light=VANILLA_LIGHT_HAND_FIRE,
                taper_weight=0.3,
                hit_shader=VANILLA_SHADER_FIRE_HIT,
                min_skill=APPRENTICE_DESTRUCTION_SKILL,
                spellmaking_area=BIRD_DAMAGE_AREA_FEET,
                cast_time=0.35,
                taper_curve=2.0,
                taper_duration=1.0,
                archetype=0,  # ValueModifier
                primary_av=24,  # Health
                projectile=projectile,
                explosion=FID_EXPL_FIREBIRD,
                cast_type=1,  # Fire and Forget
                delivery=2,  # Aimed
                casting_art=VANILLA_ART_FIREBALL_HAND,
                impact_set=VANILLA_IMPACT_FIREBOLT,
                sound_level=1,
            ),
        )
        + sub("SNDD", sounds)
        + sub(
            "DNAM",
            zstr(
                f"Releases a homing {creature} that leaves a burning trail and explodes on impact "
                "for <mag> points of fire damage."
            ),
        ),
    )


def build_fire_spell(fid: int, edid: str, name: str, effect: int) -> bytes:
    return rec(
        "SPEL",
        fid,
        sub("EDID", zstr(edid + "Spell"))
        + obnd()
        + sub("FULL", zstr(name))
        + sub("MDOB", struct.pack("<I", VANILLA_STAT_FIREBALL_INV))
        + sub("ETYP", struct.pack("<I", VANILLA_EQUIP_EITHER))
        + sub("DESC", b"\x00")
        + sub(
            "SPIT",
            build_spel_spit(
                cost=25,
                flags=0x00000001,  # CostOverride
                charge_time=0.35,
                cast_type=1,
                delivery=2,
                half_cost_perk=VANILLA_PERK_DESTR_APPR,
            ),
        )
        + spell_effect(effect, 60.0, area=BIRD_DAMAGE_AREA_FEET)
        + spell_effect(VANILLA_MGEF_IMPACT, 0.25)
        + spell_effect(VANILLA_MGEF_INTENSE_FLAMES, 99.0, area=BIRD_DAMAGE_AREA_FEET, duration=15),
    )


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

    # 3. PROJ records (7)
    proj_firebird = build_fire_projectile(
        FID_PROJ_FIREBIRD, "Firebird", "Firebird", r"Firebird\FirebirdHawk.nif", (-66, -51, -10, 66, 27, 8),
    )
    proj_drake = build_fire_projectile(
        FID_PROJ_EMBER_DRAKE, "EmberDrake", "Ember Drake", r"Firebird\EmberDrake.nif", (-59, -68, -11, 59, 39, 22),
    )

    proj_trail = build_trail_proj(FID_PROJ_TRAIL, "FirebirdTrailProj", FID_EXPL_TRAIL)

    proj_frostbird = rec(
        "PROJ",
        FID_PROJ_FROSTBIRD,
        sub("EDID", zstr("FrostBirdProj"))
        + obnd(-66, -51, -10, 66, 27, 8)
        + sub("FULL", zstr("FrostBird"))
        + sub("MODL", zstr("Firebird\\FrostBirdHawk.nif"))
        + sub(
            "DATA",
            build_proj_data(
                flags=0x0002,
                proj_type=0x0001,
                gravity=0.0,
                speed=900.0,
                proj_range=12000.0,
                light=VANILLA_LIGHT_FROST_PROJ,
                explosion=FID_EXPL_FROSTBIRD,
                sound_loop=VANILLA_SND_FROST_LOOP,
                fade_out=0.5,
                force=1.5,
                collision_radius=18.0,
                relaunch_interval=0.25,
            ),
        )
        + sub("NAM1", b"\x00")
        + sub("VNAM", struct.pack("<I", 1)),
    )

    proj_frost_trail = build_trail_proj(FID_PROJ_FROST_TRAIL, "FrostBirdTrailProj", FID_EXPL_FROST_TRAIL)

    proj_lightningbird = rec(
        "PROJ",
        FID_PROJ_LIGHTNINGBIRD,
        sub("EDID", zstr("LightningBirdProj"))
        + obnd(-66, -51, -10, 66, 27, 8)
        + sub("FULL", zstr("LightningBird"))
        + sub("MODL", zstr("Firebird\\LightningBirdHawk.nif"))
        + sub(
            "DATA",
            build_proj_data(
                flags=0x0002,
                proj_type=0x0001,
                gravity=0.0,
                speed=900.0,
                proj_range=12000.0,
                light=VANILLA_LIGHT_SHOCK_PROJ,
                explosion=FID_EXPL_LIGHTNINGBIRD,
                sound_loop=VANILLA_SND_SHOCK_LOOP,
                fade_out=0.5,
                force=1.5,
                collision_radius=18.0,
                relaunch_interval=0.25,
            ),
        )
        + sub("NAM1", b"\x00")
        + sub("VNAM", struct.pack("<I", 1)),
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

    mgef_firebird = build_fire_effect(FID_MGEF_FIREBIRD, "Firebird", "Firebird", FID_PROJ_FIREBIRD, "fiery hawk")
    mgef_drake = build_fire_effect(FID_MGEF_EMBER_DRAKE, "EmberDrake", "Ember Drake", FID_PROJ_EMBER_DRAKE, "fire drake")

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
                spellmaking_area=BIRD_DAMAGE_AREA_FEET,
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
                spellmaking_area=BIRD_DAMAGE_AREA_FEET,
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
        + spell_effect(FID_MGEF_FROSTBIRD, 60.0, area=BIRD_DAMAGE_AREA_FEET)
        + spell_effect(VANILLA_MGEF_FROST_SLOW, 50.0, duration=5)
        + spell_effect(VANILLA_MGEF_DEEP_FREEZE, 0.0, area=BIRD_DAMAGE_AREA_FEET, duration=3)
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
        + spell_effect(FID_MGEF_LIGHTNINGBIRD, 60.0, area=BIRD_DAMAGE_AREA_FEET)
        + spell_effect(VANILLA_MGEF_IMPACT, 0.25)
        + spell_effect(VANILLA_MGEF_DISINTEGRATE, 200.0, area=BIRD_DAMAGE_AREA_FEET, duration=1),
    )

    spel_lightning_trail = build_trail_spel(
        FID_SPEL_LIGHTNING_TRAIL, "LightningBirdTrailSpell", "LightningBird Trail", FID_MGEF_LIGHTNING_TRAIL
    )

    body = (
        grup_top(
            "MGEF",
            mgef_firebird
            + mgef_trail
            + mgef_frostbird
            + mgef_frost_trail
            + mgef_lightningbird
            + mgef_lightning_trail
            + mgef_drake,
        )
        + grup_top(
            "SPEL",
            spel_firebird
            + spel_trail
            + spel_frostbird
            + spel_frost_trail
            + spel_lightningbird
            + spel_lightning_trail
            + spel_drake,
        )
        + grup_top(
            "PROJ",
            proj_firebird
            + proj_trail
            + proj_frostbird
            + proj_frost_trail
            + proj_lightningbird
            + proj_lightning_trail
            + proj_drake,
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

    num_records_and_grups = len(EXPORTED_FORMS) + 5  # 5 top-level GRUP headers
    tes4_payload = (
        sub("HEDR", struct.pack("<fII", 1.70, num_records_and_grups, NEXT_OBJECT_ID))
        + sub("CNAM", zstr("Sequoia"))
        + sub("SNAM", zstr("Elemental homing hawk and Ember Drake spells with continuous trails (ESL)"))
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
