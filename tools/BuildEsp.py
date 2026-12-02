#!/usr/bin/env python3
"""Deterministic generator for FirebirdSpell.esp (Skyrim SE/AE/VR ESL-flagged plugin).

Master #0: Skyrim.esm (0x00xxxxxx).
All new records defined by FirebirdSpell.esp use master index 0x01 in the ESL local range 0x01000800..0x01000814:
  0x01000800 PROJ FirebirdProj         - Homing hawk missile (Critters\\fcHawk\\fcHawkGO.nif, contact explosion)
  0x01000801 EXPL FirebirdExplosion    - Fireball impact explosion (Magic\\FireBallExp01.nif)
  0x01000802 MGEF FirebirdEffect       - Destruction Fire & Forget Aimed AoE fire damage linked to FirebirdProj
  0x01000803 SPEL FirebirdSpell        - Playable Firebird spell (EitherHand, 25 magicka, 60 fire damage, 15ft AoE)
  0x01000810 SPEL FirebirdTrailSpell   - Hidden silent drop spell used by FireTrail (0 magicka)
  0x01000811 MGEF FirebirdTrailEffect  - Silent Aimed Script effect linked to FirebirdTrailProj
  0x01000812 PROJ FirebirdTrailProj    - Fast invisible downward missile (4000 u/s) triggering FirebirdTrailExpl
  0x01000813 EXPL FirebirdTrailExpl    - Silent invisible explosion placing FirebirdTrailHazard on contact
  0x01000814 HAZD FirebirdTrailHazard  - Burning ground flame patch (Magic\\FireWallFX01.nif, 5s, DropToGround)

Every vanilla Skyrim.esm FormID, NIF path, and binary subrecord layout was audited directly against Skyrim.esm.
"""

from __future__ import annotations

import pathlib
import struct
import sys

RECORD_VERSION = 44  # Skyrim SE / AE / VR

# Local FormIDs (master index 0x01 = self; Skyrim remaps 0x800..0xFFF into FE xxx ESL slot).
FID_PROJ_FIREBIRD      = 0x01000800
FID_EXPL_FIREBIRD      = 0x01000801
FID_MGEF_FIREBIRD      = 0x01000802
FID_SPEL_FIREBIRD      = 0x01000803

FID_SPEL_TRAIL         = 0x01000810
FID_MGEF_TRAIL         = 0x01000811
FID_PROJ_TRAIL         = 0x01000812
FID_EXPL_TRAIL         = 0x01000813
FID_HAZD_TRAIL         = 0x01000814

NEXT_OBJECT_ID         = 0x00000815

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
}

# Verified vanilla Skyrim.esm FormIDs (master index 0x00)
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
    # 40-byte HAZD DATA (verified against Skyrim.esm 000EE9F5 FireBarrierHazardDropCatapult)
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
) -> bytes:
    # 152-byte MGEF DATA (verified offset-by-offset against Skyrim.esm 00012F03 & 0001CEA1)
    buf = bytearray(152)
    struct.pack_into("<If", buf, 0x00, flags, base_cost)
    struct.pack_into("<IiiI", buf, 0x08, 0, skill, resist, 0)
    struct.pack_into("<IfII", buf, 0x18, light, taper_weight, hit_shader, 0)
    struct.pack_into("<IIfff", buf, 0x28, min_skill, spellmaking_area, cast_time, taper_curve, taper_duration)
    struct.pack_into("<f", buf, 0x3C, 0.0)
    struct.pack_into("<IiII", buf, 0x40, archetype, primary_av, projectile, explosion)
    struct.pack_into("<IIi", buf, 0x50, cast_type, delivery, -1)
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


def build_firebird_esp() -> bytes:
    # 1. EXPL records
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

    expl_trail = rec(
        "EXPL",
        FID_EXPL_TRAIL,
        sub("EDID", zstr("FirebirdTrailExpl"))
        + obnd()
        + sub("FULL", zstr("Firebird Trail Impact"))
        + sub("MODL", zstr("Effects\\FXEmptyObject.nif"))
        + sub(
            "DATA",
            build_expl_data(
                light=0,
                sound1=0,
                sound2=0,
                impact_set=0,
                placed_object=FID_HAZD_TRAIL,
                force=0.0,
                damage=0.0,
                radius=16.0,
                is_radius=0.0,
                flags=0x00000142,  # AlwaysUsesWorldOrientation | IgnoreImageSpaceSwap | NoControllerVibration
                sound_level=0,  # Quiet
            ),
        ),
    )

    # 2. HAZD record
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
                limit=24,
                radius_feet=3.5,
                lifetime=5.0,
                target_interval=0.3,
                flags=0x00000014,  # kAlignToNormal | kDropToGround
                spell=VANILLA_SPEL_WALL_HAZARD,
                light=0,
                sound=VANILLA_SND_FIREWALL_LOOP,
            ),
        ),
    )

    # 3. PROJ records
    proj_firebird = rec(
        "PROJ",
        FID_PROJ_FIREBIRD,
        sub("EDID", zstr("FirebirdProj"))
        + obnd(-80, -47, -10, 79, 21, 1)
        + sub("FULL", zstr("Firebird"))
        + sub("MODL", zstr("Critters\\fcHawk\\fcHawkGO.nif"))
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

    proj_trail = rec(
        "PROJ",
        FID_PROJ_TRAIL,
        sub("EDID", zstr("FirebirdTrailProj"))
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
                explosion=FID_EXPL_TRAIL,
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

    # 4. MGEF records
    sndd_firebird = struct.pack(
        "<IIIIIIII",
        0, VANILLA_SND_DRAW,
        1, VANILLA_SND_CHARGE,
        2, VANILLA_SND_READY,
        3, VANILLA_SND_RELEASE,
    )

    mgef_firebird = rec(
        "MGEF",
        FID_MGEF_FIREBIRD,
        sub("EDID", zstr("FirebirdEffect"))
        + sub("FULL", zstr("Firebird"))
        + sub("MDOB", struct.pack("<I", VANILLA_STAT_FIRE_MGEF))
        + sub("KSIZ", struct.pack("<I", 1))
        + sub("KWDA", struct.pack("<I", VANILLA_KW_MAGIC_FIRE))
        + sub(
            "DATA",
            build_mgef_data(
                flags=0x10221005,  # Hostile | Detrimental | NoDuration | FXPersist | PowerAffectsMagnitude (AoE enabled)
                base_cost=2.3,
                skill=20,  # Destruction
                resist=41,  # FireResist
                light=VANILLA_LIGHT_HAND_FIRE,
                taper_weight=0.3,
                hit_shader=VANILLA_SHADER_FIRE_HIT,
                min_skill=0,
                spellmaking_area=15,
                cast_time=0.35,
                taper_curve=2.0,
                taper_duration=1.0,
                archetype=0,  # ValueModifier
                primary_av=24,  # Health
                projectile=FID_PROJ_FIREBIRD,
                explosion=FID_EXPL_FIREBIRD,
                cast_type=1,  # Fire and Forget
                delivery=2,  # Aimed
                casting_art=VANILLA_ART_FIREBALL_HAND,
                impact_set=VANILLA_IMPACT_FIREBOLT,
                sound_level=1,
            ),
        )
        + sub("SNDD", sndd_firebird)
        + sub(
            "DNAM",
            zstr(
                "Releases a homing fiery bird that leaves a burning trail and explodes on impact "
                "for <mag> points of fire damage."
            ),
        ),
    )

    mgef_trail = rec(
        "MGEF",
        FID_MGEF_TRAIL,
        sub("EDID", zstr("FirebirdTrailEffect"))
        + sub("FULL", zstr("Firebird Trail Drop"))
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
                archetype=1,  # Script (no direct actor hit; explosion places FirebirdTrailHazard)
                primary_av=-1,
                projectile=FID_PROJ_TRAIL,
                explosion=FID_EXPL_TRAIL,
                cast_type=1,  # Fire and Forget
                delivery=2,  # Aimed
                casting_art=0,
                impact_set=0,
                sound_level=0,  # Silent
            ),
        ),
    )

    # 5. SPEL records
    spel_firebird = rec(
        "SPEL",
        FID_SPEL_FIREBIRD,
        sub("EDID", zstr("FirebirdSpell"))
        + obnd()
        + sub("FULL", zstr("Firebird"))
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
        + sub("EFID", struct.pack("<I", FID_MGEF_FIREBIRD))
        + sub("EFIT", struct.pack("<fII", 60.0, 15, 0)),
    )

    spel_trail = rec(
        "SPEL",
        FID_SPEL_TRAIL,
        sub("EDID", zstr("FirebirdTrailSpell"))
        + obnd()
        + sub("FULL", zstr("Firebird Trail"))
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
        + sub("EFID", struct.pack("<I", FID_MGEF_TRAIL))
        + sub("EFIT", struct.pack("<fII", 0.0, 0, 0)),
    )

    body = (
        grup_top("MGEF", mgef_firebird + mgef_trail)
        + grup_top("SPEL", spel_firebird + spel_trail)
        + grup_top("PROJ", proj_firebird + proj_trail)
        + grup_top("EXPL", expl_firebird + expl_trail)
        + grup_top("HAZD", hazd_trail)
    )

    # 9 non-TES4 records + 5 top-level GRUP headers = 14
    num_records_and_grups = 9 + 5
    tes4_payload = (
        sub("HEDR", struct.pack("<fII", 1.70, num_records_and_grups, NEXT_OBJECT_ID))
        + sub("CNAM", zstr("Sequoia"))
        + sub("SNAM", zstr("Firebird homing phoenix spell, fire-trail drop spell, and ground hazard (ESL)"))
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
