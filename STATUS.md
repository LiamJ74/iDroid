# macOS guest: status

Updated 2026-12-20, on upstream main 60710777. Tested on a Galaxy Z Fold3 (Snapdragon 888).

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
| Soft keyboard keeps typing (served input connection) | app: the soft keyboard types into macOS through whichever connection it is served by | mac-ime-connection (#3844) |
| Windows stay put on a tap on the wallpaper (Safari "below the screen") | fwprep: macOS's click on the wallpaper no longer slides the windows away | mac-click-wallpaper (#3845) |
| Mac boots again after the phone restarted mid-setup (launch job files left zero-filled) | fwprep: flush macOS's launch job files, and make lost ones again | mac-launch-jobs-sync (#3984) |
| Settings' padlock takes darwin's password (Apple Credential Manager on macOS) | kernel: Settings' padlock takes an administrator's password on macOS | mac-admin-padlock (#3998, on #3811) |
| Control Center controls no longer crash at login (siriactionsd runs; its sandbox profile vault refused once sandboxed) | macos: refuse the sandbox profile vault once sandboxed, run siriactionsd | mac-siriactions-sandbox (#4020) |
| Settings panes and wallpaper providers no longer shed at 11 % free memory (Mac: interactive extensions only at the severe level) | kernel: on a Mac, keep interactive extensions until the severe memory level | mac-jetsam-interactive (#4027) |
| Admin user, DMG mounting | (earlier) | — |

## To do

- Right after login, about 25 widget extensions start at once (Podcasts, Home, Find My, Photos, Stocks, Weather...), each near a full core, with AvatarPickerMemoji and geod, for over a minute: measured on the Fold7 while the user browsed menus. Aerial wallpapers decode video (WallpaperAerial ~57 %); darwin's is a still Goa Beaches frame now. Android swap held 1.4 GB of the guest on the Fold7. Not seen in 90 s after login on the Fold3, whose widget state is older (relevance cache 53 vs 4): likely a young setup re-discovering widgets; recheck the Fold7 after a few boots. The 9 control crashes per boot it also had are fixed (#4020).
- System Settings reopened at login (window restoration) can stay on a spinner for its pane: seen on the Fold3 with Settings left on Général; quitting and reopening it from the Dock shows Général in about 3 s, and Moniteurs opens in 1.1 s. Not yet found.
- Unlocking the lock screen (after display sleep): the first key typed after tapping the password field is lost, so the password is refused (seen on the Fold7, AppleKeyStore 75 got 5 of 6 characters). The lock screen also shows the aerial video (WallpaperAerial), not the still desktop picture.
- Fold7, 1 h after boot: System Settings opens on General in 4.8 s from the Dock, Displays fills in 2.5-4 s.
- Clicks feel slow (reported by the user). Measured on the Fold3 at idle: a click in Finder's sidebar shows its highlight in the first frame that changes and the folder about 0.26 s later; 4.4 GB of guest PSS, 2.9 GB available. Not yet found.

- The phone's internal storage and USB drives in Finder. Plan: the app (All files access) writes `files/mac/android-volumes` (name, Android folder); ikernel maps `/Volumes/NAME` to that folder in `path::to_host` and back in `strip_root` and the other host-to-guest sites (bsd_proc `host_to_guest_path`, `volume_dev`), and lists it in `active_mounts`. Not the disk-image table: a DMG's eject deletes its folder. Eject refused. The clipboard agent posts `com.apple.system.kernel.mount` when the list changes.
- The phone's internal storage as a network drive in Finder.
- Peripherals, all of them; first USB: storage (keys, hard drives), phones, serial (COM) ports. Then Bluetooth.
- Camera.
- Network reachability says offline (upstream issue #210).
