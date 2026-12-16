"""Apply verified RF.exe main-menu/UI annotations to the open IDA database.

Run this script under IDAPython and pass the JSON report path as the first
script argument. The open database's original input file must match the retail
RF.exe SHA-256 below. Existing user names and all existing comments are kept.
"""

import hashlib
import json
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import ida_segment
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
REPORT_ENVIRONMENT_VARIABLE = "UNREALRED_MAIN_MENU_ANNOTATION_REPORT"
AUTO_NAME_PATTERN = re.compile(
    r"^(?:sub|loc|locret|nullsub|unknown_libname|byte|word|dword|qword|flt|dbl|"
    r"tbyte|oword|xmmword|ymmword|zmmword|unk|off|seg|asc|stru|algn)_[0-9A-Fa-f]+$"
)


# Each entry is (name, repeatable comment, evidence in the finalized decode).
# The intentionally omitted 0x00458F20 debug/build overlay has an empty Hex-Rays
# body in the evidence export, so it is not safe to name yet.
FUNCTIONS = {
    0x00446100: (
        "rf_ui_request_panel_immediate",
        "Records an immediate panel/action request when none is pending, unless forced; accepted requests clear the deferred transition flags.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:59",
    ),
    0x00446170: (
        "rf_get_active_game_session",
        "Returns the current active-game session handle, or zero when no game session is active.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:47",
    ),
    0x00446460: (
        "rf_ui_request_panel_deferred",
        "Records a deferred panel request together with its two one-byte transition flags.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:57",
    ),
    0x004464A0: (
        "rf_ui_clear_panel_request",
        "Clears pending panel-transition state and resets the requested panel value to zero.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:59",
    ),
    0x00446850: (
        "rf_gamesound_load_table",
        "Loads sounds.tbl, requires its start/end markers, and parses at most 2048 positional game-sound entries.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:122",
    ),
    0x00446960: (
        "rf_gamesound_parse_table_entry",
        "Parses one sounds.tbl row and verifies its positional index against the corresponding gamesound enum handle.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:122",
    ),
    0x004477F0: (
        "rf_ui_poll_and_dispatch_event",
        "Dequeues the pending UI input event, clears the current-event bytes, invokes the registered callback, and clears event 41 after dispatch.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:114",
    ),
    0x004480B0: (
        "rf_prepare_multiplayer_menu_without_session",
        "Prepares the multiplayer menu when no game is active by conditionally clearing session runtime and resetting associated audio/network state.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:61",
    ),
    0x00449B00: (
        "rf_ui_button_set_focus",
        "Sets the UI button record's focus byte.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:71",
    ),
    0x00455F90: (
        "rf_ui_button_clear_focus",
        "Clears the UI button record's focus byte.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:71",
    ),
    0x00458860: (
        "rf_ui_initialize_presentation",
        "Initializes 640x480 logical-to-display scales, loads RF UI fonts, and loads the Mars background and side-bar textures.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:77-79",
    ),
    0x004589C0: (
        "rf_ui_draw_scrolling_mars_background",
        "Draws mars_background.tga across the display and advances its wrapped source-X offset at 15 pixels per second.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:79",
    ),
    0x00458AA0: (
        "rf_ui_draw_side_bars_and_overlays",
        "Draws the left and right bar textures in scaled logical coordinates, then draws the two enabled presentation overlays.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:79",
    ),
    0x00458BE0: (
        "rf_ui_hit_test_enabled_buttons",
        "Hit-tests the pointer against enabled button records using the rendering scale factors and returns the matching index or -1.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:71",
    ),
    0x00459030: (
        "rf_main_menu_quit_current_game_yes",
        "Active-game quit confirmation callback: tears down multiplayer state, requests action 13, marks music for restart, and closes the menu.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:93",
    ),
    0x00459060: (
        "rf_main_menu_begin_close_transition",
        "Starts the main-menu closing motion and plays UI sound event 48.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:85,94",
    ),
    0x004590D0: (
        "rf_main_menu_start_music",
        "Starts the table-selected Main Menu music when allowed and records the owned playback handle for guarded stop/fade operations.",
        "reversed/ida/rf_main_menu_module_complete_report.json:113-123",
    ),
    0x00459120: (
        "rf_main_menu_initialize",
        "Creates the eight menu buttons and title once, computes session-dependent enablement, selects the first enabled entry, and begins opening.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:16-35",
    ),
    0x00459520: (
        "rf_main_menu_begin_open_transition",
        "Starts the main-menu opening motion and plays UI sound event 49.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:18,85,94",
    ),
    0x00459560: (
        "rf_main_menu_is_fully_open",
        "Returns whether the animated menu X position has reached the decoded open bound of 11.",
        "reversed/ida/rf_main_menu_module_complete_report.json:218-234",
    ),
    0x00459580: (
        "rf_main_menu_begin_close_once",
        "Begins closing only while menu interaction is active, then clears that marker so the transition is requested once.",
        "reversed/ida/rf_main_menu_module_complete_report.json:237-247",
    ),
    0x004595A0: (
        "rf_main_menu_is_active_or_fully_closed",
        "Returns true while the shared menu-active marker is set or after the animated X position reaches the closed bound.",
        "reversed/ida/rf_main_menu_module_complete_report.json:250-260",
    ),
    0x004595D0: (
        "rf_main_menu_update_layout_and_draw",
        "Advances clamped menu/status transitions, positions and draws enabled entries, and renders the shared background, bars, and overlays.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:67,97",
    ),
    0x004597E0: (
        "rf_main_menu_frame",
        "Runs one main-menu frame: clears focus, dispatches queued and pointer input when active, reapplies selected focus, then updates layout and drawing.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:98,110",
    ),
    0x00459890: (
        "rf_main_menu_handle_input_event",
        "Handles menu navigation, activation, Escape-to-return, and registered control IDs against the shared selected index and enabled bytes.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:39",
    ),
    0x00459990: (
        "rf_main_menu_dispatch_action",
        "Dispatches menu indices 0 through 7 in construction order: New, Load, Save, Multi, Options, Return, Extras, and Quit.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:24-33,41",
    ),
    0x00459A90: (
        "rf_main_menu_show_new_game_dialog",
        "Shows the New Game choice modal with Cancel, Skip Training, and Go to Training actions.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:49",
    ),
    0x00459B80: (
        "rf_main_menu_start_training",
        "New Game callback that queues train01.rfl, stops owned menu music, and begins closing.",
        "reversed/ida/rf_main_menu_module_complete_report.json:409-420",
    ),
    0x00459BB0: (
        "rf_main_menu_queue_level_load",
        "Builds and submits the level-load request for the supplied RFL filename.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:49,101",
    ),
    0x00459C30: (
        "rf_main_menu_start_campaign",
        "New Game callback that queues l1s1.rfl, stops owned menu music, and begins closing.",
        "reversed/ida/rf_main_menu_module_complete_report.json:451-462",
    ),
    0x00459C60: (
        "rf_main_menu_open_load_panel",
        "Begins closing and requests deferred panel 6 with transition flags (0, 0).",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:57,102",
    ),
    0x00459C80: (
        "rf_main_menu_open_save_panel",
        "Begins closing and requests deferred panel 7 with transition flags (0, 0).",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:57,102",
    ),
    0x00459CA0: (
        "rf_main_menu_handle_multiplayer_action",
        "Applies launcher-network and Internet-connectivity gates, showing the decoded dialogs or continuing to the Multiplayer panel.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:51,103",
    ),
    0x00459DD0: (
        "rf_main_menu_multiplayer_cancel",
        "No-op callback used by the multiplayer Internet-connectivity choice modal's Cancel action.",
        "reversed/ida/rf_main_menu_module_complete_report.json:540-545",
    ),
    0x00459DE0: (
        "rf_main_menu_continue_to_multiplayer",
        "Prepares no-session multiplayer state, requests panel 15 with transition flags (1, 1), and begins closing.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:51,103",
    ),
    0x00459E10: (
        "rf_main_menu_open_options_panel",
        "Requests deferred panel 14 with transition flags (0, 0) and begins closing.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:57,102",
    ),
    0x00459E30: (
        "rf_main_menu_open_extras_panel",
        "Requests deferred panel 3 with transition flags (0, 0) and begins closing.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:57,102",
    ),
    0x00459E50: (
        "rf_main_menu_return_to_game",
        "Stops owned menu music, clears the pending panel request, marks music for restart on re-entry, and begins closing.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:59,104",
    ),
    0x00459E80: (
        "rf_main_menu_quit_application_yes",
        "No-session quit confirmation callback: requests immediate action 17 and begins closing.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:53,105",
    ),
    0x00459EA0: (
        "rf_main_menu_show_quit_game_dialog",
        "Shows the active-session Quit current game confirmation whose Yes callback requests action 13.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:53,105",
    ),
    0x00459EF0: (
        "rf_main_menu_select_next_enabled",
        "Advances the selected index cyclically to the next enabled entry and plays UI event 40.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:43,106",
    ),
    0x00459F70: (
        "rf_main_menu_select_previous_enabled",
        "Moves the selected index cyclically to the previous enabled entry and plays UI event 40.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:43,106",
    ),
    0x00459FE0: (
        "rf_main_menu_update_pointer",
        "Hit-tests the pointer, updates hover selection with UI event 40, and dispatches the shared action when pointer activation is reported.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:107,110",
    ),
    0x0045A0D0: (
        "rf_main_menu_fade_owned_music",
        "Fades the current playback over 1000 ms only when its handle matches the menu-owned music handle.",
        "reversed/ida/rf_main_menu_module_complete_report.json:680-690",
    ),
    0x0045A0F0: (
        "rf_main_menu_stop_owned_music",
        "Stops the current playback only when its handle matches the menu-owned music handle.",
        "reversed/ida/rf_main_menu_module_complete_report.json:693-719",
    ),
    0x0046F150: (
        "rf_ui_show_ok_modal",
        "Builds a one-action modal with the fixed OK action; refuses creation while another modal is active.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:81",
    ),
    0x0046F2A0: (
        "rf_ui_show_yes_no_modal",
        "Builds a confirmation modal with fixed No and Yes actions; refuses creation while another modal is active.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:81",
    ),
    0x0046F3E0: (
        "rf_ui_show_choice_modal",
        "Builds a modal with up to four supplied actions, callbacks, and optional metadata; refuses creation while another modal is active.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:81",
    ),
    0x0046F520: (
        "rf_ui_activate_modal",
        "Activates the common modal runtime, installs its input callback, applies initial focus, and runs the modal lifecycle.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:83",
    ),
    0x0046F5C0: (
        "rf_ui_modal_handle_input",
        "Handles cyclic enabled-only modal focus, activation, direct control IDs, and optional cancellation using UI events 42 and 43.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:83",
    ),
    0x0046FFB0: (
        "rf_ui_text_widget_initialize",
        "Initializes a logical-position text widget, creates its text surface, and wraps text when measured width requires it.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:65",
    ),
    0x00470270: (
        "rf_ui_modal_text_surface_initialize",
        "Creates a modal text surface sized to at least the dimensions of its source image before rendering text.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:73",
    ),
    0x00470C50: (
        "rf_ui_image_button_initialize",
        "Loads normal and selected button textures, creates a text surface, and centers a one- or two-line label.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:63",
    ),
    0x00471000: (
        "rf_ui_button_build_centered_label",
        "Builds the button label in its derived text surface and centers it.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:73",
    ),
    0x004710E0: (
        "rf_ui_image_button_draw",
        "Draws the normal texture, selected overlay when focused and enabled, and label brightness 240, 192, or 96 by state.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:73",
    ),
    0x0048DC80: (
        "rf_multiplayer_runtime_initialize",
        "Initializes multiplayer runtime and sets the shared multiplayer-mode flag.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:124",
    ),
    0x0048ED40: (
        "rf_multiplayer_runtime_teardown",
        "Tears down multiplayer runtime and clears the shared multiplayer-mode flag.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:124",
    ),
    0x0048FEE0: (
        "rf_clear_startup_session_flag",
        "Clears the shared startup/session byte at 0x00704E80.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:61",
    ),
    0x004F0D70: (
        "rf_ui_dispatch_panel_initialize",
        "Dispatches a panel ID to its panel initializer; panel 2 enters the Main Menu initializer.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:16,128",
    ),
    0x00567FB0: (
        "rf_gamesound_resolve_and_load",
        "Resolves a UI game-sound event ID to its positional table entry and lazily loads the referenced sound.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:120",
    ),
    0x00568050: (
        "rf_gamesound_play_event",
        "Lazily resolves a game-sound event and plays it in one of 30 voice slots after evicting finished voices.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:122",
    ),
    0x00568A20: (
        "rf_music_play_filename",
        "Resolves and loads a supplied music filename, starts playback, and stores the active playback handle.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:120",
    ),
    0x0058AE00: (
        "rf_input_process_key_state_change",
        "Remaps a scan code, tracks press/release timing and counts, adds modifier bits, and enqueues nonduplicate press events into the 16-slot FIFO.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:118",
    ),
    0x0058B060: (
        "rf_input_remap_scan_code",
        "Applies the configured input-layout remap to a raw scan code before queue processing.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:118",
    ),
    0x0058B440: (
        "rf_input_window_message_callback",
        "Routes WM_KEYDOWN/WM_SYSKEYDOWN and key-up messages into RF's shared input queue and resets input on focus transitions.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:39,118",
    ),
    0x0058B9E0: (
        "rf_input_dequeue_event",
        "Dequeues one unsigned 16-bit event from the synchronized 16-slot input FIFO and wraps its read index.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:116",
    ),
    0x0058BC40: (
        "rf_input_event_queue_not_empty",
        "Reports under the input critical section whether the shared 16-slot event FIFO contains an event.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:116",
    ),
    0x005C0220: (
        "rf_sound_find_or_register",
        "Performs a case-insensitive sound filename lookup and registers a new sound entry only when absent.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:122",
    ),
    0x005C04C0: (
        "rf_sound_load_entry",
        "Streams a registered sound entry's referenced file on first use.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:122",
    ),
}


GLOBALS = {
    0x00661E34: (
        "rf_ui_scale_x",
        "Logical-to-display horizontal scale initialized as display width divided by 640.0.",
        "reversed/ida/rf_main_menu_presentation_ida_report.json:5-14",
    ),
    0x00661E38: (
        "rf_ui_scale_y",
        "Logical-to-display vertical scale initialized as display height divided by 480.0.",
        "reversed/ida/rf_main_menu_presentation_ida_report.json:5-14",
    ),
    0x00661E3C: (
        "rf_main_menu_open_x_speed_scale",
        "Decoded main-menu horizontal opening speed multiplier: 4.0.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:67",
    ),
    0x00661E40: (
        "rf_main_menu_close_x_speed_scale",
        "Decoded main-menu horizontal closing speed multiplier: -4.0.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:67",
    ),
    0x00661E44: (
        "rf_main_menu_open_x",
        "Decoded main-menu horizontal open bound: logical X 11.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:67",
    ),
    0x00661E48: (
        "rf_main_menu_first_enabled_row_y",
        "Decoded Y position of the first enabled main-menu row: 58.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:67",
    ),
    0x00661E4C: (
        "rf_main_menu_row_step_y",
        "Decoded vertical step between enabled main-menu rows: 61.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:67",
    ),
    0x00661E50: (
        "rf_main_menu_open_vertical_speed",
        "Decoded signed opening speed for the main-menu status/title vertical transition: -2048.0 logical units per second.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:67",
    ),
    0x00661E54: (
        "rf_main_menu_vertical_lower_bound",
        "Decoded lower clamp for the main-menu status/title vertical transition: logical Y 125.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:67",
    ),
    0x00661E5C: (
        "rf_main_menu_title_y",
        "Decoded logical Y position supplied when constructing main_title.tga: 58.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:35,67",
    ),
    0x00661E68: (
        "rf_ui_mars_background_bitmap",
        "Bitmap handle for mars_background.tga; initialized to -1 and loaded by the shared UI presentation initializer.",
        "reversed/ida/rf_main_menu_presentation_ida_report.json:5-14",
    ),
    0x00661E6C: (
        "rf_ui_left_bar_bitmap",
        "Bitmap handle for bar_left.tga; initialized to -1 and loaded by the shared UI presentation initializer.",
        "reversed/ida/rf_main_menu_presentation_ida_report.json:5-14",
    ),
    0x00661E70: (
        "rf_ui_right_bar_bitmap",
        "Bitmap handle for bar_right.tga; initialized to -1 and loaded by the shared UI presentation initializer.",
        "reversed/ida/rf_main_menu_presentation_ida_report.json:5-14",
    ),
    0x00661E74: (
        "rf_ui_mars_background_width",
        "Width returned for mars_background.tga and used to wrap its 640-pixel source window.",
        "reversed/ida/rf_main_menu_presentation_ida_report.json:17-58",
    ),
    0x00661E78: (
        "rf_ui_mars_scroll_speed",
        "Decoded Mars background source-X scroll rate: 15.0 pixels per second.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:79",
    ),
    0x00661E94: (
        "rf_main_menu_music_handle",
        "Playback handle owned by Main Menu music; guarded stop/fade helpers act only while it matches the current playback handle.",
        "reversed/ida/rf_main_menu_module_complete_report.json:113-123,680-719",
    ),
    0x00661E98: (
        "rf_main_menu_restart_music_pending",
        "Set by return/quit-current-game routes so Main Menu restarts its table-selected music on re-entry.",
        "reversed/ida/rf_main_menu_module_complete_report.json:39-49,126-202,591-601",
    ),
    0x006F29A0: (
        "rf_main_menu_closed_x",
        "Off-screen closed X bound computed as open X 11 minus the button width.",
        "reversed/ida/rf_main_menu_module_complete_report.json:126-202",
    ),
    0x006F29BC: (
        "rf_ui_mars_background_source_x",
        "Animated source-X offset for the scrolling Mars background; wraps to zero after image width minus 640.",
        "reversed/ida/rf_main_menu_presentation_ida_report.json:17-58",
    ),
    0x006F29D8: (
        "rf_main_menu_status_y",
        "Current animated Y position assigned to the Main Menu status text widget.",
        "reversed/ida/rf_main_menu_module_complete_report.json:263-294",
    ),
    0x006F29DC: (
        "rf_main_menu_has_active_session",
        "Boolean snapshot of whether a game session was active when Main Menu initialized.",
        "reversed/ida/rf_main_menu_module_complete_report.json:126-202",
    ),
    0x006F29E0: (
        "rf_main_menu_current_x",
        "Current animated horizontal position shared by all enabled Main Menu entries.",
        "reversed/ida/rf_main_menu_module_complete_report.json:218-294",
    ),
    0x006F29E4: (
        "rf_main_menu_button_pointers",
        "Eight-entry pointer array populated with the Main Menu's 68-byte button records.",
        "reversed/ida/rf_main_menu_module_complete_report.json:126-202",
    ),
    0x006F2A04: (
        "rf_main_menu_x_velocity",
        "Current horizontal transition velocity integrated by the Main Menu frame update.",
        "reversed/ida/rf_main_menu_module_complete_report.json:52-110,205-215,263-294",
    ),
    0x006F2A08: (
        "rf_main_menu_status_y_velocity",
        "Current vertical transition velocity integrated for the Main Menu status/title path.",
        "reversed/ida/rf_main_menu_module_complete_report.json:52-110,205-215,263-294",
    ),
    0x006F2A0C: (
        "rf_main_menu_selected_index",
        "Selected Main Menu entry index; navigation wraps across eight entries and skips disabled records.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:39-43",
    ),
    0x006F2A10: (
        "rf_main_menu_interaction_active",
        "Enables Main Menu input/pointer processing and is cleared when the closing transition is requested.",
        "reversed/ida/rf_main_menu_module_complete_report.json:237-247,297-313",
    ),
    0x006F2A11: (
        "rf_main_menu_widgets_initialized",
        "One-time initialization flag for the Main Menu buttons, title, text widget, and pointer array.",
        "reversed/ida/rf_main_menu_module_complete_report.json:126-202",
    ),
    0x006F2A58: (
        "rf_main_menu_buttons",
        "Base of eight contiguous 68-byte Main Menu button records.",
        "reversed/ida/rf_main_menu_module_complete_report.json:126-202,297-321",
    ),
    0x00704E80: (
        "rf_startup_session_flag",
        "Shared startup/session byte cleared when Main Menu initializes without an active game session.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:61",
    ),
    0x00704E81: (
        "rf_multiplayer_runtime_mode",
        "Multiplayer-runtime mode flag set during multiplayer initialization and cleared during teardown.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:124",
    ),
    0x00704E82: (
        "rf_multiplayer_server_authority",
        "Persistent multiplayer server/authority flag; it is set by the dedicated/server startup route but is not dedicated-only or startup-only.",
        "reversed/reports/rf_exe_main_menu_ida_decode.md:124",
    ),
}


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def is_auto_name(name):
    return not name or bool(AUTO_NAME_PATTERN.match(name))


def get_report_path():
    if len(idc.ARGV) >= 2 and idc.ARGV[1]:
        report_path = idc.ARGV[1]
    else:
        report_path = os.environ.get(REPORT_ENVIRONMENT_VARIABLE, "")
    if not report_path:
        raise RuntimeError(
            "Expected a JSON report path as the first script argument or in %s."
            % REPORT_ENVIRONMENT_VARIABLE
        )
    report_path = os.path.abspath(report_path)
    report_directory = os.path.dirname(report_path)
    if report_directory:
        os.makedirs(report_directory, exist_ok=True)
    return report_path


def name_target(ea, desired_name, public=False):
    before = ida_name.get_name(ea) or ""
    result = {
        "before": before,
        "desired": desired_name,
        "after": before,
        "status": "",
    }
    if before == desired_name:
        result["status"] = "already_present"
        return result
    if not is_auto_name(before):
        result["status"] = "preserved_existing"
        return result

    existing_ea = idc.get_name_ea_simple(desired_name)
    if existing_ea != idc.BADADDR and existing_ea != ea:
        result["status"] = "desired_name_conflict"
        result["conflict_address"] = hex_ea(existing_ea)
        return result

    flags = ida_name.SN_NOWARN
    if public:
        flags |= ida_name.SN_PUBLIC
    if not ida_name.set_name(ea, desired_name, flags):
        result["status"] = "apply_failed"
        return result

    result["after"] = ida_name.get_name(ea) or ""
    result["status"] = (
        "applied" if result["after"] == desired_name else "verification_failed"
    )
    return result


def comment_function(function, desired_comment):
    before = ida_funcs.get_func_cmt(function, True) or ""
    result = {
        "before": before,
        "desired": desired_comment,
        "after": before,
        "status": "",
    }
    if before == desired_comment:
        result["status"] = "already_present"
        return result
    if before:
        result["status"] = "preserved_existing"
        return result
    if not ida_funcs.set_func_cmt(function, desired_comment, True):
        result["status"] = "apply_failed"
        return result
    result["after"] = ida_funcs.get_func_cmt(function, True) or ""
    result["status"] = (
        "applied" if result["after"] == desired_comment else "verification_failed"
    )
    return result


def comment_global(ea, desired_comment):
    before = ida_bytes.get_cmt(ea, True) or ""
    result = {
        "before": before,
        "desired": desired_comment,
        "after": before,
        "status": "",
    }
    if before == desired_comment:
        result["status"] = "already_present"
        return result
    if before:
        result["status"] = "preserved_existing"
        return result
    if not ida_bytes.set_cmt(ea, desired_comment, True):
        result["status"] = "apply_failed"
        return result
    result["after"] = ida_bytes.get_cmt(ea, True) or ""
    result["status"] = (
        "applied" if result["after"] == desired_comment else "verification_failed"
    )
    return result


def preflight_targets():
    for ea, (desired_name, _, _) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing function start at %s" % hex_ea(ea))
        if is_auto_name(ida_funcs.get_func_name(ea)):
            existing_ea = idc.get_name_ea_simple(desired_name)
            if existing_ea != idc.BADADDR and existing_ea != ea:
                raise RuntimeError(
                    "Desired function name %s at %s is already used at %s"
                    % (desired_name, hex_ea(ea), hex_ea(existing_ea))
                )
    for ea, (desired_name, _, _) in sorted(GLOBALS.items()):
        if ida_segment.getseg(ea) is None:
            raise RuntimeError("Global target is not mapped at %s" % hex_ea(ea))
        if is_auto_name(idc.get_name(ea)):
            existing_ea = idc.get_name_ea_simple(desired_name)
            if existing_ea != idc.BADADDR and existing_ea != ea:
                raise RuntimeError(
                    "Desired global name %s at %s is already used at %s"
                    % (desired_name, hex_ea(ea), hex_ea(existing_ea))
                )


def summarize_status(entries, field):
    counts = {}
    for entry in entries:
        status = entry[field]["status"]
        counts[status] = counts.get(status, 0) + 1
    return dict(sorted(counts.items()))


def main():
    report_path = get_report_path()
    ida_auto.auto_wait()

    executable_path = os.path.abspath(ida_nalt.get_input_file_path())
    executable_sha256 = sha256_file(executable_path)
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    preflight_targets()

    function_results = []
    for ea, (desired_name, desired_comment, evidence) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        function_results.append(
            {
                "address": hex_ea(ea),
                "evidence": evidence,
                "name": name_target(ea, desired_name),
                "comment": comment_function(function, desired_comment),
            }
        )

    global_results = []
    for ea, (desired_name, desired_comment, evidence) in sorted(GLOBALS.items()):
        global_results.append(
            {
                "address": hex_ea(ea),
                "evidence": evidence,
                "name": name_target(ea, desired_name, public=True),
                "comment": comment_global(ea, desired_comment),
            }
        )

    failures = []
    for kind, entries in (("function", function_results), ("global", global_results)):
        for entry in entries:
            for annotation_kind in ("name", "comment"):
                if entry[annotation_kind]["status"] in (
                    "apply_failed",
                    "desired_name_conflict",
                    "verification_failed",
                ):
                    failures.append(
                        {
                            "kind": kind,
                            "annotation": annotation_kind,
                            "address": entry["address"],
                            "status": entry[annotation_kind]["status"],
                        }
                    )

    if failures:
        raise RuntimeError(
            "Annotation application failed before save: %s"
            % json.dumps(failures, sort_keys=True)
        )

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save the canonical database.")

    report = {
        "database": idc.get_idb_path(),
        "database_saved": True,
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "expected_sha256": EXPECTED_SHA256,
        "preservation_policy": {
            "names": "Only empty/IDA-auto names are replaced; existing non-auto names are preserved.",
            "comments": "Only empty repeatable comments are populated; every existing comment is preserved.",
        },
        "functions": function_results,
        "globals": global_results,
        "summary": {
            "function_count": len(function_results),
            "global_count": len(global_results),
            "function_name_status": summarize_status(function_results, "name"),
            "function_comment_status": summarize_status(function_results, "comment"),
            "global_name_status": summarize_status(global_results, "name"),
            "global_comment_status": summarize_status(global_results, "comment"),
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_MAIN_MENU_ANNOTATIONS functions=%d globals=%d sha256=%s report=%s"
        % (
            len(function_results),
            len(global_results),
            executable_sha256,
            report_path,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
