import traceback

import ida_auto
import ida_bytes
import ida_name
import idc


FUNCTIONS = {
    0x004E1060: (
        "rf_player_dispatch_action_input",
        "Dispatches one sampled player action. Alternate input handles alt-zoom before custom/lock/fire behavior; Player+0x114C is read and cleared here.",
    ),
    0x004EB880: (
        "rf_player_toggle_alt_zoom",
        "Toggles retail alternate-zoom transition state after local-player, alive, reload, custom-animation, and entity-state gates; also plays the authored zoom sound.",
    ),
    0x004EB430: (
        "rf_player_update_alt_zoom_factor",
        "Advances retail alternate-zoom factor asymmetrically: zoom-in +15/sec, zoom-out -80/sec, clamped to [1, 12].",
    ),
    0x004EAE70: (
        "rf_player_query_alt_zoom_factor",
        "Returns the active alternate-zoom factor consumed by camera FOV and presentation code.",
    ),
    0x004EBC00: (
        "rf_player_reset_alt_zoom_state",
        "Resets alternate-zoom transition flags and factor to the retail neutral state.",
    ),
    0x004953A0: (
        "rf_player_copy_runtime_state",
        "Copies Player runtime state, including the latent/deferred alternate-zoom byte at +0x114C.",
    ),
}


INSTRUCTION_COMMENTS = {
    0x00495695: "Read source Player+0x114C for runtime-state copy.",
    0x0049569B: "Copy source Player+0x114C into destination Player+0x114C.",
    0x004E1324: "Read latent/deferred alternate-zoom request byte Player+0x114C.",
    0x004E1355: "Consume the latent/deferred alternate-zoom request by clearing Player+0x114C.",
}


def main():
    ida_auto.auto_wait()
    renamed = 0
    for ea, (name, comment) in FUNCTIONS.items():
        if ida_name.set_name(ea, name, ida_name.SN_FORCE | ida_name.SN_NOWARN):
            renamed += 1
        idc.set_func_cmt(ea, comment, 1)
    for ea, comment in INSTRUCTION_COMMENTS.items():
        ida_bytes.set_cmt(ea, comment, True)
    print(
        "UNREALRED_IDA_ALT_ZOOM_ANNOTATIONS functions=%d instruction_comments=%d"
        % (renamed, len(INSTRUCTION_COMMENTS))
    )
    idc.save_database(idc.get_idb_path())


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
