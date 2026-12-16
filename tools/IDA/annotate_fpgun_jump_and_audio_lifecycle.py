import traceback

import ida_auto
import ida_loader
import ida_name
import idc


ANNOTATIONS = {
    0x00420D00: (
        "rf_entity_resolve_landing_animation",
        "Resolves landing/fall body presentation; for the local player sets Player +0xB0 so the fpgun frame requests semantic jump presentation.",
    ),
    0x00435F80: (
        "rf_entity_try_jump_launch",
        "Applies accepted jump vertical velocity, sets Entity +0x810 bit 0x2 for fpgun jump presentation, and starts the authored jump sound.",
    ),
    0x004E7A10: (
        "rf_player_update_fpgun_presentation",
        "Advances fpgun presentation and consumes Entity +0x810 bit 0x2 or Player +0xB0 as semantic jump requests under zoom/acceleration/custom-action gates.",
    ),
    0x004EAD50: (
        "rf_fpgun_shutdown_presentation_assets",
        "Destroys loaded fpgun presentation wrappers. Retail does not call action-sound replacement cleanup from this shutdown path.",
    ),
}


def main():
    ida_auto.auto_wait()
    idc.set_func_cmt(0x0041FCB0, "", 1)
    for ea, (name, comment) in ANNOTATIONS.items():
        if not ida_name.set_name(ea, name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name 0x%08X as %s" % (ea, name))
        if not idc.set_func_cmt(ea, comment, 1):
            raise RuntimeError("Failed to comment 0x%08X" % ea)
    if not ida_name.set_name(0x0041FDC0, "rf_player_death_extension_stub", ida_name.SN_FORCE):
        raise RuntimeError("Failed to name retail death callback stub")
    if not idc.set_cmt(
        0x0041FDC0,
        "Retail callback is a direct return; RF.exe performs no fpgun action or action-sound cleanup here.",
        1,
    ):
        raise RuntimeError("Failed to comment retail death callback stub")
    ida_loader.save_database()
    print("UNREALRED_IDA_FPGUN_JUMP_AUDIO_ANNOTATIONS count=%d" % (len(ANNOTATIONS) + 1))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
