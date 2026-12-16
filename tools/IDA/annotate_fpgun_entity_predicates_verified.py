import traceback

import ida_auto
import ida_hexrays
import ida_loader
import ida_name
import idc


FUNCTIONS = {
    0x00433EE0: (
        "rf_entity_resolve_handle",
        "Resolves an object identifier through the shared object table and returns the record only when it is non-null and runtime type dword +0x24 is zero.",
    ),
    0x00431740: (
        "rf_entity_reload_in_progress",
        "Returns true when fpgun reload slot 8 has remaining time or Entity +0x810 reload bit 0x100 is set. Shared fire and weapon-switch owners use this predicate before mutation.",
    ),
    0x00436710: (
        "rf_entity_weapon_is_holstered_for_actions",
        "Returns false for null and for an entity attached through +0x200 to exact $Use: turret classification 4; otherwise returns Entity +0x810 holstered bit 0x800.",
    ),
    0x00436A80: (
        "rf_entity_has_attached_use_vehicle",
        "Resolves Entity +0x200 through rf_entity_resolve_handle and returns true only when the attached owner's shared $Use classification is exact authored vehicle value 1.",
    ),
    0x00437E30: (
        "rf_entity_has_attached_use_turret",
        "Resolves Entity +0x200 through rf_entity_resolve_handle and returns true only when the attached owner's shared $Use classification is exact authored turret value 4.",
    ),
    0x004B7C30: (
        "rf_object_get_use_classification",
        "Returns the shared $Use classification by runtime object type. Entity and clutter definitions own authored values; runtime types 2 and 5 return fixed values 8 and 7.",
    ),
    0x004DF6C0: (
        "rf_player_handle_weapon_fire_input",
        "Owns shared primary/alternate player fire admission. Rejects reload, pending selection/draw/holster, custom actions, holstered state, and gameplay/weapon gates before any launch; attached $Use vehicle/turret predicates provide only the exact branch exceptions present here.",
    ),
    0x004E6DD0: (
        "rf_fpgun_weapon_transition_blocks_fire",
        "For the local fpgun player, returns true when pending weapon index +0xF80 is valid or semantic draw slot 6 or holster slot 7 has remaining time.",
    ),
}


INSTRUCTION_COMMENTS = {
    0x004319D5: "Ordinary reload conflict group: semantic fire slot 0 with remaining time; forced arg_8 bypasses this group only.",
    0x004319F0: "Ordinary reload conflict group: semantic alt_fire slot 1 with remaining time; forced arg_8 bypasses this group only.",
    0x00431A0B: "Ordinary reload conflict group: separate resident operation index 2; this is not evidence that fpgun fire_fail slot 2 owns the predicate.",
    0x00431A45: "Reload-already-active rejection remains outside the forced conflict bypass.",
    0x00431A60: "Dead-entity rejection remains outside the forced conflict bypass.",
    0x00431A7B: "Attached exact $Use: vehicle rejection remains outside the forced conflict bypass.",
    0x004DF718: "Shared fire admission rejects reload action/bit before launch for both fire modes.",
    0x004DF7B1: "Pending weapon selection or live draw/holster blocks fire unless the following attached vehicle/turret exception succeeds.",
    0x004DF7C5: "Attached exact $Use: vehicle exception to the pending-selection/draw/holster fire blocker.",
    0x004DF7D8: "Attached exact $Use: turret exception to the pending-selection/draw/holster fire blocker.",
    0x004DF7F0: "Live custom_start or custom_leave blocks both fire modes with no attached-owner exception.",
    0x004DF809: "Holstered-state fire blocker; the predicate itself excludes attached exact $Use: turret.",
    0x004DF81D: "Attached exact $Use: vehicle exception to the holstered-state fire blocker.",
}


def main():
    ida_auto.auto_wait()
    for ea, (name, comment) in FUNCTIONS.items():
        if not ida_name.set_name(ea, name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name 0x%08X as %s" % (ea, name))
        if not idc.set_func_cmt(ea, comment, 1):
            raise RuntimeError("Failed to comment function 0x%08X" % ea)
        ida_hexrays.mark_cfunc_dirty(ea, False)

    for ea, comment in INSTRUCTION_COMMENTS.items():
        if not idc.set_cmt(ea, comment, 1):
            raise RuntimeError("Failed to comment instruction 0x%08X" % ea)

    ida_loader.save_database()
    print(
        "UNREALRED_IDA_FPGUN_ENTITY_PREDICATE_ANNOTATIONS functions=%d instructions=%d"
        % (len(FUNCTIONS), len(INSTRUCTION_COMMENTS))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
