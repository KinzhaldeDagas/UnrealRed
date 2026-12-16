import traceback

import ida_auto
import ida_loader
import ida_name
import idc


ANNOTATIONS = {
    0x0041CD30: (
        "rf_corpse_refresh_vmesh_geometry",
        "Synchronizes corpse segment/collision data from its VMesh and refreshes bounds after pose reconstruction.",
    ),
    0x0041D2D0: (
        "rf_corpse_create_from_entity",
        "Creates a distinct type-7 corpse; transfers state/death/drop/carry VMesh indices and direction-derived pose class.",
    ),
    0x0041DB30: (
        "rf_corpse_count_evictable",
        "Counts corpses not excluded by the two retail protection predicates.",
    ),
    0x0041DBE0: (
        "rf_corpse_find_oldest_evictable",
        "Returns the oldest eligible corpse by create_time for the retail five-corpse budget.",
    ),
    0x0041CFF0: (
        "rf_corpse_update_drop_transition",
        "Corpse contact/drop owner. Starts corpse_drop held and advances directly to 75 percent of authored duration.",
    ),
    0x0041DFE0: (
        "rf_corpse_update_animation",
        "Advances corpse VMesh independently; reconstructs transferred held death action and updates fade/lifetime state.",
    ),
    0x0041E310: (
        "rf_corpse_schedule_eviction",
        "Marks an eligible corpse for the one-second fade/removal path.",
    ),
    0x0041E520: (
        "rf_corpse_serialize_animation_state",
        "Serializes corpse flags, lifetime, VMesh identity, segment transforms, and state/death/drop/carry/pose fields.",
    ),
    0x0041E890: (
        "rf_corpse_restore_animation_state",
        "Restores type-7 corpses and reconstructs held death playback from serialized animation identity.",
    ),
    0x004FE270: (
        "rf_script_apply_entity_state_or_action",
        "Applies scripted state/action to entity handles; authored hold resets contexts, requests hold-last, and sets runtime bit 8.",
    ),
    0x004FE3F0: (
        "rf_script_apply_resolved_entity_action",
        "Applies an already-resolved scripted action; records the action and preserves authored hold-last policy.",
    ),
    0x0040BC90: (
        "rf_ai_cancel_tracked_body_action",
        "Explicitly resets action context and clears the AI tracked action under caller-owned activity policy.",
    ),
}


def main():
    ida_auto.auto_wait()
    for ea, (name, comment) in ANNOTATIONS.items():
        if not ida_name.set_name(ea, name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name 0x%08X as %s" % (ea, name))
        if not idc.set_func_cmt(ea, comment, 1):
            raise RuntimeError("Failed to comment 0x%08X" % ea)
    ida_loader.save_database()
    print("UNREALRED_IDA_CORPSE_SCRIPTED_ANNOTATIONS count=%d" % len(ANNOTATIONS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
