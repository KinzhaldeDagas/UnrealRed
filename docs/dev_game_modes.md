# Developer game modes

In a loaded level, press **M → Game Modes**. Select **Deathmatch** or
**Team Deathmatch** to restart the current RFL with those rules. Only one mode
can be active. Uncheck the active mode, or select **Off / Free Play**, to reload
the level without frag scoring, match timer, or automatic match-limit endings.
**Restart Round / Level** repeats the current rules and fully reloads the RFL,
including destruction, pickups, player bodies, scores, and round notifications.
The developer menu scrolls within the viewport so these controls remain usable
alongside the other developer options.

On an ordinary standalone multiplayer RFL, enabling a scored mode starts an
offline match in the same game process with 7 normal-skill bots (see **Initial
bot fill** below). This uses
the existing multiplayer lifecycle without a listen option or network driver.
The initial transition uses world travel; subsequent mode changes and restarts
use the existing imported-level generation/readiness protocol. On a LAN host,
the same controls preserve connections, participant identities, configured bot
count, skill, time limit, and frag limit. Remote clients cannot change rules.
Changes are blocked during loading and concurrent travel requests.

Campaign RFLs can be restarted using their authored player start. Scored modes
require a multiplayer RFL with an authored respawn; failed preflight leaves the
loaded campaign level intact. Off in an offline/LAN match retains the session
and opponents as unscored Free Play. It does not leave the session. The normal
multiplayer leave action still returns to the menu.

Team Deathmatch balances players and bots across red and blue teams at round
reset, assigns new entrants to the smaller team, and admits bots' opposing-team
targets while protecting teammates. The team total, rather than an individual
player's score, is used for the frag limit. This developer adapter awards one
frag for an opponent kill and subtracts one for a suicide or friendly kill.
This scoring policy and unconditional developer-round team balancing are host
extensions; exact native Team DM scoring/balancing parity has not been claimed.
CTF remains unavailable because flag objectives have not been implemented.

Existing saved RF evidence is reused: `tmp/lan_match_flow_20261028/annotation_manifest.json`
records native authority limits at **0x48F490** (DM player score versus Team DM
team totals), the one-entry rotation/reload at **0x48FEF0**, the panel-5 teardown
and reload chain at **0x4F11E0**, and score reset on surviving player records at
**0x48EF50**. Native mode numbering (**DM 0, CTF 1, Team DM 2**) and mode-specific
spawn admission are already recorded beside the respawn selector in the player
controller. The developer Off state intentionally bypasses match limits; it is
not represented as a recovered native unlimited-zero setting. No new IDA
findings were made or saved, and the protected Samsung reversed folder and
RF.i64 were not accessed or changed for this feature.

Primary implementation: `RedFactionDeveloperGameModes.cpp`, the browser player
controller's menu/respawn integration, `RedFactionBrowserGameMode`,
`RedFactionLocalMultiplayerSubsystem`, and shared bot team/opponent admission.

Validation entry point: a Development game launched with
`-RFDevGameModeProbe -RFInstallDir="<install>" -nullrhi -nosound -unattended`.
The opt-in probe uses the production controller methods against `dm01.rfl`:
ordinary-level restart, offline DM startup, CTF and non-local rejection, Team DM
switch/balance/targeting, team frag-limit intermission, same-mode restart, Off,
and Off restart. It checks player identity preservation, fresh bodies, cleared
scores, one round advance per action, exactly three bot controllers, and no
network driver, then exits with a PASS/FAIL log marker and process status.
Visual layout and multi-computer LAN mode changes require interactive testing.

## Validation result — December 18, 2026

The standalone Mac Development build passed with the Samsung UE 5.7 engine
(`Game_DevModes_20261218_02`, source snapshot unchanged). The headless production
probe passed every stage and exited normally with status 0 in 11.07 seconds.
It completed five offline rounds on the same imported-level actor with advancing
generations, preserved all four participant identities, retained exactly three
bot controllers, and verified both Team DM and unscored Free Play transitions.
No interactive Editor, computer-use automation, or headset session was started.

Logs and the verification record are in
`Saved/BuildLogs/DevGameModes_20261218/validation.json` and
`Saved/BuildLogs/DevGameModes_20261218/runtime_excerpt.log`.
The probe exercises the team-limit path by setting the team total through the
real game-state API; it does not claim a live friendly-kill scoring test.
Campaign-map rejection/restart and cross-computer replication remain untested.

## Bot count setter

The dev menu now has a non-negative bot count field and **Apply Bot Count /
Restart Round**. Zero removes all bots. There is no gameplay cap and bots no
longer consume the configured human player slots. The integer field accepts
counts up to the engine integer representation. Applying a count reloads the
round; reduced counts retire surplus bodies/controllers, increased counts reuse
existing identities and add the missing RF multiplayer bots in batches of eight
per tick. Offline matches use the selected count, which defaults to 7.
These are the existing RF multiplayer bot controllers with their existing RF
body/loadout/respawn and combat adapter, not new native Original AI parity.
Console equivalent: `RFBotCount <count>`. A plain level stores the selection for
when a scored mode is enabled. The count also applies in active Free Play.

Bot count validation: Mac Development build `Game_BotCount_20261218_02` passed.
The extended headless probe passed 3 → 40 → 0 → 3, including exact bot
controller/roster counts after each restart, in 14.44 seconds. See
`Saved/BuildLogs/DevGameModes_20261218/bot_count_validation.json`.

## Initial bot fill

A new multiplayer level starts with 7 bots plus the player, 8 in total. PC Red
Faction has no bots, so the number is a project choice. The retail player maximum
is 32: the create-game selector table at **0x661EF8** ends there and
`dedicated_server.txt` allows 2 to 32. `DefaultBots` and the maximum are in
`RedFactionRetailPlayerLimits.h`.

This applies to a directly loaded multiplayer RFL (preview bots) and is the
default for the LAN host form, `RFHostLAN`, and the developer bot count. A host
can still choose another count. Campaign RFLs keep their authored characters.

Retail levels can author fewer respawns than a host asks for (8 on dm02).
`RedFactionMultiplayerSpawnSlots` keeps each authored point when free and places
the rest on connected floor beside them. A directly loaded level waits for its
collision to cook before placing anyone.

Tests: `UnrealRed.Multiplayer.Fill.DirectLoad` and `.OfflineMatch`, run with
`-RFInstallDir="<install>"`.
