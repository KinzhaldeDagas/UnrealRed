import traceback

import ida_auto
import ida_loader
import ida_name
import idc


ANNOTATIONS = {
    0x00586890: (
        "rf_character_instance_advance_animations",
        "Advances CharacterInstance state/action records at 4800 ticks/sec, selects animation-alone by ramped root ownership, retires ordinary completed actions, and freezes the designated record at its exact endpoint.",
    ),
    0x00587260: (
        "rf_character_instance_find_or_add_action_record",
        "Finds an active record by exact resolved VMesh animation index or appends one within the 16-record capacity. Identity is not the entity action slot/name; aliases resolving to one animation index share one record.",
    ),
    0x005873C0: (
        "rf_character_instance_remove_action_record",
        "Removes the record owning the exact resolved VMesh animation index, compacts 12-byte records, and repairs animation-alone, freeze, and related record indices.",
    ),
    0x005875B0: (
        "rf_character_instance_start_action",
        "Starts/restarts the record for an exact resolved VMesh animation index: clears global hold, writes mix and authored start tick, assigns freeze only when hold==1, and leaves an older freeze designation unchanged on a non-held start.",
    ),
    0x00587840: (
        "rf_character_instance_reset_actions",
        "Clears freeze/animation-alone ownership and global hold, then retires all non-state action contributions without inventing per-semantic action priority.",
    ),
}


def require_comment(ea, comment):
    if not idc.set_cmt(ea, comment, 1):
        raise RuntimeError("Failed to comment 0x%08X" % ea)


def main():
    ida_auto.auto_wait()
    for ea, (name, comment) in ANNOTATIONS.items():
        if not ida_name.set_name(ea, name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name 0x%08X as %s" % (ea, name))
        if not idc.set_func_cmt(ea, comment, 1):
            raise RuntimeError("Failed to comment 0x%08X" % ea)

    require_comment(
        0x00587299,
        "Compares active_record.animation_index against the requested resolved VMesh animation index; this is the record identity contract.",
    )
    require_comment(
        0x00587664,
        "Assigns animation_to_freeze_record_index only for hold==1. The non-held branch deliberately does not clear a prior designation.",
    )

    ida_loader.save_database()
    print("UNREALRED_IDA_ANIMATION_RECORD_IDENTITY_ANNOTATIONS count=%d" % (len(ANNOTATIONS) + 2))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
