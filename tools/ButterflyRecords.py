"""Elemental butterfly swarm record builders for FirebirdSpell.esp."""

from __future__ import annotations

import struct
from dataclasses import dataclass

from SpellRecords import (
    APPRENTICE_DESTRUCTION_SKILL,
    VANILLA_ART_FIREBALL_HAND,
    VANILLA_EQUIP_EITHER,
    VANILLA_IMPACT_FIREBOLT,
    VANILLA_KW_MAGIC_FIRE,
    VANILLA_LIGHT_FIREBALL,
    VANILLA_LIGHT_HAND_FIRE,
    VANILLA_PERK_DESTR_APPR,
    VANILLA_SHADER_FIRE_HIT,
    VANILLA_SND_CHARGE,
    VANILLA_SND_DRAW,
    VANILLA_SND_PROJ_LOOP,
    VANILLA_SND_READY,
    VANILLA_SND_RELEASE,
    VANILLA_STAT_FIREBALL_INV,
    VANILLA_STAT_FIRE_MGEF,
    build_mgef_data,
    build_proj_data,
    build_spel_spit,
    obnd,
    rec,
    spell_effect,
    sub,
    zstr,
)

# Verified vanilla Skyrim.esm FormIDs for Frost & Shock visuals/sounds/effects.
VANILLA_KW_MAGIC_FROST          = 0x0001CEAE  # MagicDamageFrost
VANILLA_SHADER_FROST_HIT        = 0x0001F03A  # FrostFXShader
VANILLA_LIGHT_FROST_PROJ        = 0x00020BF4  # MagicLightFrost01
VANILLA_LIGHT_HAND_FROST        = 0x00032DAA  # MagicLightFrostHand01
VANILLA_ART_FROST_HAND          = 0x000334B9  # FrostBoltHandFX01
VANILLA_SND_FROST_LOOP          = 0x0003E5CB  # MAGFrostBiteFireLPMSD
VANILLA_SND_FROST_DRAW          = 0x0003E5E3  # MAGFrostbiteDrawSheatheLPMSD
VANILLA_SND_FROST_RELEASE       = 0x0003EAC6  # MAGIcicleFire2DSD
VANILLA_SND_FROST_CHARGE        = 0x0003EDD5  # MAGIcicleChargeSD
VANILLA_SND_FROST_READY         = 0x0003F1F0  # MAGIcicleReadyLPSD
VANILLA_IMPACT_FROST_STORM      = 0x00049B64  # MAGFrostIceStorm01ImpactSet
VANILLA_STAT_FROST_INV          = 0x0009DB72  # MAGINVIceSpellArt
VANILLA_MGEF_FROST_SLOW_CONTACT = 0x000B72A0  # FrostSlowFFContact

VANILLA_KW_MAGIC_SHOCK          = 0x0001CEAF  # MagicDamageShock
VANILLA_SND_SHOCK_READY         = 0x0003F1F0  # MAGShockReadyLPSD
VANILLA_SND_SHOCK_RELEASE       = 0x0003F206  # MAGShockFFFireSD
VANILLA_SND_SHOCK_DRAW          = 0x0003F208  # MAGShockDrawSheatheLPMSD
VANILLA_SND_SHOCK_CHARGE        = 0x0003F20C  # MAGShockChargeSD
VANILLA_LIGHT_SHOCK_PROJ        = 0x00056ACA  # MagicLightShockProjectile
VANILLA_SHADER_SHOCK_HIT        = 0x00057C67  # ShockFXShader
VANILLA_LIGHT_HAND_SHOCK        = 0x00057C68  # MagicLightShockInHand
VANILLA_SND_SHOCK_LOOP          = 0x00058E2E  # MAGShockConcentrationProjectileLPSD
VANILLA_ART_SHOCK_HAND          = 0x00058E9B  # ShockHandEffects
VANILLA_IMPACT_SHOCK            = 0x00059ED9  # MAGShockImpactSet
VANILLA_STAT_SHOCK_INV          = 0x0009FA64  # MAGINVShockSpellArt


@dataclass(frozen=True)
class ButterflyElementSpec:
    proj_fid: int
    cast_mgef_fid: int
    cast_spel_fid: int
    det_mgef_fid: int
    det_spel_fid: int
    prefix: str
    spell_name: str
    model: str
    element_label: str
    keyword: int
    resist_av: int
    archetype: int
    secondary_av: int
    second_av_weight: float
    taper_weight: float
    taper_curve: float
    taper_duration: float
    proj_light: int
    proj_sound: int
    hand_light: int
    hand_art: int
    hit_shader: int
    impact_set: int
    mgef_menu_obj: int
    spel_menu_obj: int
    snd_draw: int
    snd_charge: int
    snd_ready: int
    snd_release: int
    detonate_damage: float
    cast_desc: str
    detonate_desc: str
    extra_det_effects: tuple[tuple[int, float, int, int], ...] = ()


BUTTERFLY_SPECS: tuple[ButterflyElementSpec, ...] = (
    ButterflyElementSpec(
        proj_fid=0x010008B0,
        cast_mgef_fid=0x010008B1,
        cast_spel_fid=0x010008B2,
        det_mgef_fid=0x010008B3,
        det_spel_fid=0x010008B4,
        prefix="FireButterfly",
        spell_name="Fire Butterflies",
        model=r"Firebird\FireButterfly.nif",
        element_label="fire",
        keyword=VANILLA_KW_MAGIC_FIRE,
        resist_av=41,  # FireResist
        archetype=0,  # ValueModifier (Health)
        secondary_av=-1,
        second_av_weight=0.0,
        taper_weight=0.3,
        taper_curve=2.0,
        taper_duration=1.0,
        proj_light=VANILLA_LIGHT_FIREBALL,
        proj_sound=VANILLA_SND_PROJ_LOOP,
        hand_light=VANILLA_LIGHT_HAND_FIRE,
        hand_art=VANILLA_ART_FIREBALL_HAND,
        hit_shader=VANILLA_SHADER_FIRE_HIT,
        impact_set=VANILLA_IMPACT_FIREBOLT,
        mgef_menu_obj=VANILLA_STAT_FIRE_MGEF,
        spel_menu_obj=VANILLA_STAT_FIREBALL_INV,
        snd_draw=VANILLA_SND_DRAW,
        snd_charge=VANILLA_SND_CHARGE,
        snd_ready=VANILLA_SND_READY,
        snd_release=VANILLA_SND_RELEASE,
        detonate_damage=120.0,
        cast_desc=(
            "Summons a cloud of 12 fire butterflies around the caster that flutter slowly and "
            "periodically perch on nearby enemies. When 3 fire butterflies land on the same target, "
            "they detonate in flames 1 second later."
        ),
        detonate_desc="Ignites in a burst of fire for <mag> points of fire damage.",
    ),
    ButterflyElementSpec(
        proj_fid=0x010008C0,
        cast_mgef_fid=0x010008C1,
        cast_spel_fid=0x010008C2,
        det_mgef_fid=0x010008C3,
        det_spel_fid=0x010008C4,
        prefix="FrostButterfly",
        spell_name="Frost Butterflies",
        model=r"Firebird\FrostButterfly.nif",
        element_label="frost",
        keyword=VANILLA_KW_MAGIC_FROST,
        resist_av=43,  # FrostResist
        archetype=5,  # DualValueModifier (Health + Stamina)
        secondary_av=26,  # Stamina
        second_av_weight=1.0,
        taper_weight=0.0,
        taper_curve=0.0,
        taper_duration=0.0,
        proj_light=VANILLA_LIGHT_FROST_PROJ,
        proj_sound=VANILLA_SND_FROST_LOOP,
        hand_light=VANILLA_LIGHT_HAND_FROST,
        hand_art=VANILLA_ART_FROST_HAND,
        hit_shader=VANILLA_SHADER_FROST_HIT,
        impact_set=VANILLA_IMPACT_FROST_STORM,
        mgef_menu_obj=VANILLA_STAT_FROST_INV,
        spel_menu_obj=VANILLA_STAT_FROST_INV,
        snd_draw=VANILLA_SND_FROST_DRAW,
        snd_charge=VANILLA_SND_FROST_CHARGE,
        snd_ready=VANILLA_SND_FROST_READY,
        snd_release=VANILLA_SND_FROST_RELEASE,
        detonate_damage=120.0,
        cast_desc=(
            "Summons a cloud of 12 frost butterflies around the caster that flutter slowly and "
            "periodically perch on nearby enemies. When 3 frost butterflies land on the same target, "
            "they shatter in a freezing blast 1 second later."
        ),
        detonate_desc="Shatters in a blast of frost for <mag> points of frost damage to Health and Stamina.",
        extra_det_effects=((VANILLA_MGEF_FROST_SLOW_CONTACT, 50.0, 0, 5),),
    ),
    ButterflyElementSpec(
        proj_fid=0x010008D0,
        cast_mgef_fid=0x010008D1,
        cast_spel_fid=0x010008D2,
        det_mgef_fid=0x010008D3,
        det_spel_fid=0x010008D4,
        prefix="LightningButterfly",
        spell_name="Lightning Butterflies",
        model=r"Firebird\LightningButterfly.nif",
        element_label="lightning",
        keyword=VANILLA_KW_MAGIC_SHOCK,
        resist_av=42,  # ElectricResist
        archetype=5,  # DualValueModifier (Health + half Magicka)
        secondary_av=25,  # Magicka
        second_av_weight=0.5,
        taper_weight=0.0,
        taper_curve=0.0,
        taper_duration=0.0,
        proj_light=VANILLA_LIGHT_SHOCK_PROJ,
        proj_sound=VANILLA_SND_SHOCK_LOOP,
        hand_light=VANILLA_LIGHT_HAND_SHOCK,
        hand_art=VANILLA_ART_SHOCK_HAND,
        hit_shader=VANILLA_SHADER_SHOCK_HIT,
        impact_set=VANILLA_IMPACT_SHOCK,
        mgef_menu_obj=VANILLA_STAT_SHOCK_INV,
        spel_menu_obj=VANILLA_STAT_SHOCK_INV,
        snd_draw=VANILLA_SND_SHOCK_DRAW,
        snd_charge=VANILLA_SND_SHOCK_CHARGE,
        snd_ready=VANILLA_SND_SHOCK_READY,
        snd_release=VANILLA_SND_SHOCK_RELEASE,
        detonate_damage=120.0,
        cast_desc=(
            "Summons a cloud of 12 lightning butterflies around the caster that flutter slowly and "
            "periodically perch on nearby enemies. When 3 lightning butterflies land on the same target, "
            "they discharge in a shock blast 1 second later."
        ),
        detonate_desc=(
            "Discharges in a burst of lightning for <mag> points of shock damage to Health and half that to Magicka."
        ),
    ),
)


def build_butterfly_records(spec: ButterflyElementSpec) -> tuple[bytes, bytes, bytes, bytes, bytes]:
    """Build (proj, cast_mgef, cast_spel, det_mgef, det_spel) for one butterfly element."""
    proj = rec(
        "PROJ",
        spec.proj_fid,
        sub("EDID", zstr(spec.prefix + "Proj"))
        + obnd(-12, -12, -6, 12, 12, 6)
        + sub("FULL", zstr(spec.spell_name))
        + sub("MODL", zstr(spec.model))
        + sub(
            "DATA",
            build_proj_data(
                flags=0,  # No contact explosion: butterflies perch and detonate as a group
                proj_type=0x0001,  # kMissile
                gravity=0.0,
                speed=240.0,
                proj_range=12000.0,
                light=spec.proj_light,
                explosion=0,
                sound_loop=spec.proj_sound,
                fade_out=0.25,
                force=0.0,
                collision_radius=8.0,
                relaunch_interval=0.25,
            ),
        )
        + sub("NAM1", b"\x00")
        + sub("VNAM", struct.pack("<I", 1)),
    )

    sounds = struct.pack(
        "<IIIIIIII",
        0, spec.snd_draw,
        1, spec.snd_charge,
        2, spec.snd_ready,
        3, spec.snd_release,
    )

    cast_mgef = rec(
        "MGEF",
        spec.cast_mgef_fid,
        sub("EDID", zstr(spec.prefix + "Effect"))
        + sub("FULL", zstr(spec.spell_name))
        + sub("MDOB", struct.pack("<I", spec.mgef_menu_obj))
        + sub("KSIZ", struct.pack("<I", 1))
        + sub("KWDA", struct.pack("<I", spec.keyword))
        + sub(
            "DATA",
            build_mgef_data(
                flags=0x04000E10,  # kPainless | kNoArea | kNoMagnitude | kNoDuration | kNoHitEvent
                base_cost=1.0,
                skill=20,  # Destruction
                resist=-1,
                light=spec.hand_light,
                taper_weight=0.0,
                hit_shader=0,
                min_skill=APPRENTICE_DESTRUCTION_SKILL,
                spellmaking_area=0,
                cast_time=0.35,
                taper_curve=0.0,
                taper_duration=0.0,
                archetype=1,  # Script carrier (actual detonation is delivered by perched group)
                primary_av=-1,
                projectile=spec.proj_fid,
                explosion=0,
                cast_type=1,  # Fire and Forget
                delivery=2,  # Aimed
                casting_art=spec.hand_art,
                impact_set=0,
                sound_level=1,
            ),
        )
        + sub("SNDD", sounds)
        + sub("DNAM", zstr(spec.cast_desc)),
    )

    cast_spel = rec(
        "SPEL",
        spec.cast_spel_fid,
        sub("EDID", zstr(spec.prefix + "Spell"))
        + obnd()
        + sub("FULL", zstr(spec.spell_name))
        + sub("MDOB", struct.pack("<I", spec.spel_menu_obj))
        + sub("ETYP", struct.pack("<I", VANILLA_EQUIP_EITHER))
        + sub("DESC", b"\x00")
        + sub(
            "SPIT",
            build_spel_spit(
                cost=35,
                flags=0x00000001,  # CostOverride
                charge_time=0.35,
                cast_type=1,  # Fire and Forget
                delivery=2,  # Aimed
                half_cost_perk=VANILLA_PERK_DESTR_APPR,
            ),
        )
        + spell_effect(spec.cast_mgef_fid, 0.0),
    )

    det_mgef = rec(
        "MGEF",
        spec.det_mgef_fid,
        sub("EDID", zstr(spec.prefix + "DetonateEffect"))
        + sub("FULL", zstr(spec.spell_name + " Detonation"))
        + sub("MDOB", struct.pack("<I", spec.mgef_menu_obj))
        + sub("KSIZ", struct.pack("<I", 1))
        + sub("KWDA", struct.pack("<I", spec.keyword))
        + sub(
            "DATA",
            build_mgef_data(
                flags=0x10221005,  # Hostile | Detrimental | FXPersist | NoRecast | PowerAffectsMagnitude | NoDeathDispel
                base_cost=2.3,
                skill=20,  # Destruction
                resist=spec.resist_av,
                light=spec.hand_light,
                taper_weight=spec.taper_weight,
                hit_shader=spec.hit_shader,
                min_skill=APPRENTICE_DESTRUCTION_SKILL,
                spellmaking_area=0,
                cast_time=0.0,
                taper_curve=spec.taper_curve,
                taper_duration=spec.taper_duration,
                archetype=spec.archetype,
                primary_av=24,  # Health
                secondary_av=spec.secondary_av,
                second_av_weight=spec.second_av_weight,
                projectile=0,
                explosion=0,
                cast_type=1,  # Fire and Forget
                delivery=1,  # Touch / Contact (cast directly via CastSpellImmediate)
                casting_art=0,
                impact_set=spec.impact_set,
                sound_level=1,
            ),
        )
        + sub("DNAM", zstr(spec.detonate_desc)),
    )

    det_effects = spell_effect(spec.det_mgef_fid, spec.detonate_damage)
    for extra_mgef, mag, area, dur in spec.extra_det_effects:
        det_effects += spell_effect(extra_mgef, mag, area=area, duration=dur)

    det_spel = rec(
        "SPEL",
        spec.det_spel_fid,
        sub("EDID", zstr(spec.prefix + "DetonateSpell"))
        + obnd()
        + sub("FULL", zstr(spec.spell_name + " Detonation"))
        + sub("ETYP", struct.pack("<I", VANILLA_EQUIP_EITHER))
        + sub("DESC", b"\x00")
        + sub(
            "SPIT",
            build_spel_spit(
                cost=0,
                flags=0x00000001,  # CostOverride
                charge_time=0.0,
                cast_type=1,  # Fire and Forget
                delivery=1,  # Touch / Contact
                half_cost_perk=0,
            ),
        )
        + det_effects,
    )

    return proj, cast_mgef, cast_spel, det_mgef, det_spel
