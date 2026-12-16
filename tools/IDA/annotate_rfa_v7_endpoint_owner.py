import traceback

import ida_auto
import ida_loader
import ida_name
import idc


ANNOTATIONS = {
    0x00586890: (
        "rf_character_instance_advance_active_anims",
        "Advances 4800 Hz active records. Cyclic phase wraps below 1; ordinary completed actions retire; hold-last clamps to exact end and freezes the instance.",
    ),
    0x005873C0: (
        "rf_character_instance_remove_active_anim",
        "Removes an active animation record, compacts the 12-byte array, and repairs freeze/alone/dominant indices.",
    ),
    0x005A2570: (
        "rf_character_render_select_morph_anim",
        "Selects the first active record whose RFA skeleton has morph data; does not filter mix, endpoint, or hold-last state.",
    ),
    0x005A4410: (
        "rf_character_dispatch_morph_sample",
        "Forwards the selected active record's raw integer current_tick to the RFA morph sampler without endpoint adjustment.",
    ),
    0x005BAC50: (
        "rf_rfa_sample_morph_vertices",
        "Samples RFA morph vertices. Version 7 uses key_count * normalized clip time and assumes a half-open tick interval.",
    ),
    0x005BB380: ("rf_rfa_get_start_tick", "Returns the authored RFA start tick."),
    0x005BB3A0: ("rf_rfa_get_end_tick", "Returns the authored RFA end tick."),
}


def main():
    ida_auto.auto_wait()
    for ea, (name, comment) in ANNOTATIONS.items():
        if not ida_name.set_name(ea, name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name 0x%08X as %s" % (ea, name))
        if not idc.set_func_cmt(ea, comment, 1):
            raise RuntimeError("Failed to comment 0x%08X" % ea)
    ida_loader.save_database()
    print("UNREALRED_IDA_RFA_V7_ENDPOINT_ANNOTATIONS count=%d" % len(ANNOTATIONS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
