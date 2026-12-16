# DK2VR Dev Menu toggle

Leave **DK2VR open and running**, then open the Dev Menu with **M** and enable **VR (DK2VR)**. Its headset view automatically switches to UnrealRed. UnrealRed renders two perspective eye views with a 64 mm IPD. DK2 USB head rotation drives the in-game camera. The companion captures only this game window and applies DK2 lens/chromatic correction once. Use the usual keyboard/mouse movement controls. **Recenter VR** resets the current heading.

This is rotational **3DOF** tracking: the installed DK2VR program does not supply optical position tracking or motion controllers. Physical leaning does not move the camera. The ordinary game window displays side-by-side eye images while VR is enabled. This custom macOS bridge does not require an OpenXR runtime.

The Dev Menu retains its desktop Slate presentation; use the monitor to operate it and close it with **M** before playing. The existing Canvas HUD has not been converted to binocular VR layers. HUD/menu adaptation and headset comfort remain follow-up work.

The status below the toggle shows startup, calibration, or a specific failure. Screen Recording permission must be allowed for **DK2VR** in macOS Privacy & Security. The companion needs the DK2 USB tracker and HDMI display. Keep the headset still during initial tracking calibration. Turning the toggle off disables Unreal stereo and restores the running app’s previous view, tuning, and video position/play state. Its USB tracker and virtual desktop stay alive. If no DK2VR app was running, UnrealRed starts one owned companion; disabling VR closes that owned session instead. VR starts off each game session.

The session belongs to the game instance, survives map travel/respawn, and stays local in LAN games. Repeated enable requests cannot create extra sessions. One local game instance owns the Unreal stereo renderer, and one game connection owns the companion presentation. Other games receive a busy response. The running app is never terminated by the game. Game exit or connection loss releases the borrowed view; only a companion process actually started by UnrealRed receives SIGTERM. Tracking loss or capture restart releases VR and requires explicit re-enabling.

**One-time update:** an already-running older DK2VR process must be restarted once after installing bridge version 3. Updating its files cannot add a listener to code already in memory. Subsequent toggles connect to the open app automatically, without relaunching it. Implementation/build work does not stop or restart the current headset session.

## Companion location

Discovery checks `/Applications/DK2VR.app`, `~/Applications/DK2VR.app`, and `~/Documents/ChatGPT/DK2/psvr-mac/build/DK2VR.app`. When starting a companion, a custom location can be supplied with `-RFDK2VRApp="/path/to/DK2VR.app"` or console variable `rf.VR.DK2VRApp` before enabling VR. An older app in the first search location must be updated or overridden.

The companion needs bridge **version 3**, written into its signed bundle by its build script:

```sh
cd "$HOME/Documents/ChatGPT/DK2/psvr-mac"
./scripts/build-app.sh
```

The Mac-only `UnrealRedDK2` plugin must be enabled, with no `-nohmd` or `-noxrstereo` launch flag. It starts inactive and does not start the companion itself. The Dev Menu owns the opt-in presentation lease.

The current test app can be opened manually with:

```sh
open "/Volumes/macOS External HDD/UnrealRed/Binaries/Mac/UnrealRed.app"
```

The current app uses a fresh Mac cook and package. The native-only build initially reused older cooked content and failed during global shader verification: enabling XRBase introduces global shader types even when VR starts off. Plugin discovery metadata alone is insufficient. After changing renderer plugins or shader types, run a cook/stage/package pass with the current project descriptor before testing the standalone app. The full cook rebuilt 1,764 packages, and the normal cooked plugin manifest now includes XRBase and UnrealRedDK2; the temporary additive manifest is no longer needed.

## Transport and rendering

An open player listens on the same-user Unix socket `~/Library/Caches/local.dk2.vr/unrealred.sock` (directory 0700, socket 0600). Both endpoints verify the peer user; the player also checks the claimed game PID against macOS peer credentials. The private token identifies attach/present/detach commands. Pending/malformed clients time out or disconnect; another live player’s listener is not overwritten. Closing the connection restores the previous presentation. An owned child retains the stdout/stdin protocol as a fallback.

The token-scoped transport supplies startup/ready/error and 90 Hz quaternion samples. Each pose carries a monotonically increasing sequence and USB packet `mach_absolute_time` timestamp. Unreal rejects invalid, future, out-of-order, and older-than-300 ms packets. The conversion from DK2 right/up/back axes to Unreal forward/right/up is quaternion `(z, -x, -y, w)`.

ScreenCaptureKit readiness alone does not enable presentation. Unreal waits for calibrated fresh tracking, enables its stereo camera, and sends a private presentation command after subsequent game frames. Until that command, the compositor stays black. Its external-eye shader samples the corresponding SBS half with lens correction and bypasses virtual-screen head rotation and stereo offsets, avoiding double tracking.

A unique temporary game-window title selects the capture target and is restored once capture owns a native window ID or the session ends. Cleanup preserves newer titles set elsewhere. Tracking loss or capture restart releases the borrowed view, or shuts down an owned child; no identity or held pose is presented as live tracking.

## Validation limits

Native Editor/Game builds, controlled session/pose fixtures, companion Swift tests, GPU shader checks, and CLI early exits do not establish a tested headset experience. Actual VR menu interaction, Screen Recording permission, stereo image/camera behavior, HUD placement, latency, and physical headset cleanup require user testing. The subsequent package repair used one headless cook commandlet and a live windowed game startup check: engine initialization and the Entry world now complete without the shader-cache fatal error. No interactive Editor or headset session was started. RF original AI/Combat work remains paused; the protected Samsung reversed folder and RF.i64 are untouched.

The attach pass adds real Unix-socket tests for credentials, busy clients, EOF, view-lease callbacks, and backpressure, plus a C++ client/Swift server interoperability check. These exercise IPC without starting AppKit playback, USB, capture, or a headset session. Live view switching/restoration still requires user testing.
