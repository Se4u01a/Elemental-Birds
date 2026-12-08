"""Shared Skyrim record writers and the Apprentice fire spell template."""
import struct

RECORD_VERSION = 44  # Skyrim SE / AE / VR
VANILLA_EQUIP_EITHER        = 0x00013F44  # EitherHand
VANILLA_LIGHT_HAND_FIRE     = 0x000140EC  # MagicLightFire01 (from FireDamageFFAimed)
VANILLA_ART_FIREBALL_HAND   = 0x0001B211  # Fireball01HandEffects
VANILLA_SHADER_FIRE_HIT     = 0x0001B212  # FireFXS
VANILLA_IMPACT_FIREBOLT     = 0x0001C2AF  # MAGFirebolt01ImpactSet
VANILLA_LIGHT_FIREBALL      = 0x0001CBB3  # MagicLightFireball01
VANILLA_KW_MAGIC_FIRE       = 0x0001CEAD  # MagicDamageFire
VANILLA_SND_DRAW            = 0x0003C8F8  # MAGFireboltDrawSheatheLPMSD
VANILLA_SND_CHARGE          = 0x0003C8F9  # MAGFirebolt01ChargeSD
VANILLA_SND_READY           = 0x0003C8FA  # MAGFirebolt02ReadyLPSD
VANILLA_SND_RELEASE         = 0x0003C8FB  # MAGFirebolt03FireSD
VANILLA_SND_PROJ_LOOP       = 0x0003C8FE  # MAGFireboltProjectileSD
VANILLA_STAT_FIRE_MGEF      = 0x000435A5  # MAGINVFireballArt (MGEF menu object)
VANILLA_STAT_FIREBALL_INV   = 0x0004E264  # MAGINVFireballArt (SPEL menu object)
VANILLA_PERK_DESTR_APPR     = 0x000C44BF  # DestructionApprentice25
VANILLA_MGEF_IMPACT         = 0x000153D3  # PerkImpactStaggerPushFFAimed
VANILLA_MGEF_INTENSE_FLAMES = 0x000F3930  # PerkIntenseFlamesConfDownFFAimedArea (Fireball)
APPRENTICE_DESTRUCTION_SKILL = 25
DAMAGE_AREA_FEET = 15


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
    collision_layer: int = 0,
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
    struct.pack_into("<II", buf, 0x54, 0, collision_layer)
    return bytes(buf)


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


def build_fire_projectile(fid: int, edid: str, name: str, model: str, bounds: tuple[int, ...], *,
                          explosion: int = 0) -> bytes:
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
                flags=0x0002 if explosion else 0,  # kExplosion (contact explosion without timer)
                proj_type=0x0001,  # kMissile
                gravity=0.0,
                speed=900.0,
                proj_range=12000.0,
                light=VANILLA_LIGHT_FIREBALL,
                explosion=explosion,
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


def build_fire_effect(fid: int, edid: str, name: str, projectile: int, creature: str, *,
                      explosion: int = 0, description: str | None = None) -> bytes:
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
                spellmaking_area=DAMAGE_AREA_FEET,
                cast_time=0.35,
                taper_curve=2.0,
                taper_duration=1.0,
                archetype=0,  # ValueModifier
                primary_av=24,  # Health
                projectile=projectile,
                explosion=explosion,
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
                description or f"Releases a homing {creature} that leaves a burning trail and explodes on impact "
                "for <mag> points of fire damage."
            ),
        ),
    )


def build_fire_spell(fid: int, edid: str, name: str, effect: int, *, cost: int = 25, magnitude: float = 60.0) -> bytes:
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
                cost=cost,
                flags=0x00000001,  # CostOverride
                charge_time=0.35,
                cast_type=1,
                delivery=2,
                half_cost_perk=VANILLA_PERK_DESTR_APPR,
            ),
        )
        + spell_effect(effect, magnitude, area=DAMAGE_AREA_FEET)
        + spell_effect(VANILLA_MGEF_IMPACT, 0.25)
        + spell_effect(VANILLA_MGEF_INTENSE_FLAMES, 99.0, area=DAMAGE_AREA_FEET, duration=15),
    )
