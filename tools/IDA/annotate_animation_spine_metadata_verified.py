import traceback

import ida_auto
import ida_loader
import ida_name
import idc


ENTITY_INFO_ARRAY = 0x00683548
ENTITY_INFO_PARSER = 0x00423760


def require_name(ea, name):
    if not ida_name.set_name(ea, name, ida_name.SN_FORCE):
        raise RuntimeError("Failed to name 0x%08X as %s" % (ea, name))


def require_comment(ea, comment):
    if not idc.set_cmt(ea, comment, 1):
        raise RuntimeError("Failed to comment 0x%08X" % ea)


def main():
    ida_auto.auto_wait()

    require_name(ENTITY_INFO_ARRAY, "rf_entity_info_definitions")
    require_name(ENTITY_INFO_PARSER, "rf_entity_info_parse_definition")
    if not idc.set_func_cmt(
        ENTITY_INFO_PARSER,
        "Parses one 0x1514-byte EntityInfo. Initializes +0x1414 float[64] to zero; each optional +Weapon Specific/+Spine Adjustment writes only the resolved weapon slot. Full-image dataflow found no non-parser read of this field in the pinned retail RF.exe.",
        1,
    ):
        raise RuntimeError("Failed to comment entity-info parser")

    require_comment(
        0x004238D5,
        "Initializes EntityInfo.weapon_specific_spine_adjustments[weapon_index] at +0x1414 to 0.0.",
    )
    require_comment(
        0x004258B9,
        "Stores parsed +Spine Adjustment float into the current resolved +Weapon Specific slot.",
    )
    require_comment(
        ENTITY_INFO_ARRAY,
        "Pinned RF.exe EntityInfo definition array; 75 records with stride 0x1514. This address, unlike the layout, is not taken from Dash Faction.",
    )

    if not idc.set_func_cmt(
        0x00412740,
        "Runtime Entity constructor. Its numeric +0x1414 access constructs an Entity member and is not an EntityInfo +0x1414 spine-metadata read.",
        1,
    ):
        raise RuntimeError("Failed to document Entity constructor offset collision")
    if not idc.set_func_cmt(
        0x00434670,
        "Object-contact response. Its Entity +0x1414 timestamp accesses are runtime-object members, not reads through Entity +0x294 to EntityInfo spine metadata.",
        1,
    ):
        raise RuntimeError("Failed to document contact-response offset collision")
    require_comment(
        0x0042F1DA,
        "Numeric +0x1414 collision inside Entity runtime construction; this base is the Entity allocation, not EntityInfo.",
    )

    require_name(0x0043B2D0, "rf_entity_request_body_fire_action")
    if not idc.set_func_cmt(
        0x0043B2D0,
        "Resolves standing alternate or crouched body-fire slots, falls back to fire_stand when the selected posture action is unavailable, and suppresses restart only while that exact resolved action remains active. Other ordinary action records may coexist.",
        1,
    ):
        raise RuntimeError("Failed to comment body-fire action owner")

    ida_loader.save_database()
    print("UNREALRED_IDA_ANIMATION_SPINE_METADATA_ANNOTATIONS count=9")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
