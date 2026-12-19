# macOS guest: status

Updated 2026-12-19, on upstream v0.11.0. Tested on a Galaxy Z Fold3 (Snapdragon 888).

## Works

| Feature | Commit (macos-upstream) | PR branch |
| --- | --- | --- |
| Clipboard both ways with Android | macOS: one clipboard with Android | mac-clipboard (#3810) |
| Microphone (Android's as the Mac's input) | macOS: Android's microphone as the Mac's input | mac-microphone (#3809) |
| Restart / Shut Down from the Apple menu | macOS: audit() discards records so Restart reaches launchd | mac-restart (#3807) |
| Safari on Armv8.2 hosts (DIT, SB, FRINTTS for the JS JIT) | isa_compat: DIT and SB… + FRINT{32,64}{Z,X} in software | hw-dit-sb (#3808) |
| Changing a user's password | kernel: the Secure Enclave's FileVault keys… (+2) | mac-password (#3811) |
| Soft keyboard typing | app: a soft keyboard types into macOS as it does on Android | mac-soft-keyboard (#3812) |
| kern.bootuuid (AppSSODaemon) | kernel: kern.bootuuid gives the system volume's UUID | mac-bootuuid (#3813) |
| Finder opens on the home folder (no Recents spinner) | fwprep: open a new macOS user's Finder windows on the home folder | mac-finder-home (#3814) |
| Desktop widgets draw (Calendar, Weather) | kernel: honor a sandbox's absolute-path file exception for "/" | mac-widgets (#3829) |
| Admin user, DMG mounting | (earlier) | — |

## To do

- Control Center's controls (Screenshot, Display, Stage Manager) trap at boot: no CHSIntentReference, siriactionsd is off on macOS (it fails in WFSandboxEnter, #3236).
- The phone's internal storage and USB drives in Finder: plan: host-folder volumes (to_host/strip_root aliases) for /storage/emulated/0 and /storage/XXXX-XXXX, with All files access.
- The phone's internal storage as a network drive in Finder.
- Peripherals, all of them; first USB: storage (keys, hard drives), phones, serial (COM) ports. Then Bluetooth.
- Camera.
- Network reachability says offline (upstream issue #210).
- Safari's window opens mostly below the screen (seen on the Fold3).
