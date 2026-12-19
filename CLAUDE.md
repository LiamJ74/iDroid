@AGENTS.md

# This fork (LiamJ74/iDroid, branch macos-upstream = main)

macOS guest on Android. State of each feature: [STATUS.md](STATUS.md). Fill it in when a feature
is done.

## Workflow

- Before each feature: `git fetch upstream --tags --force`. If upstream moved:
  `git rebase upstream/main macos-upstream && git branch -f main macos-upstream`, rebase the PR
  branches too, and take the latest release APK as the GPU base (`work/apk-base/beta/iDroid-beta.apk`).
- Our features win over upstream's. After a rebase, nothing of ours may be lost:
  - `git range-diff OLD_BASE..OLD_TIP upstream/main..macos-upstream` must keep every commit;
  - a commit only adapted to upstream is fine; a dropped one is not.
  - When upstream does the same thing its own way, keep ours unless upstream's is measured
    equal or better on the Fold3. Record the call in STATUS.md.
  - Before installing, re-check on the Fold3: login, clipboard both ways, microphone, Safari,
    Restart.
- Each fix: a commit on macos-upstream (signed off, `Co-Authored-By` trailer), `main` moved to it,
  and its own branch from `upstream/main` (cherry-pick) for a PR to tiann/iDroid from
  LiamJ74/iDroid. Fill `.github/PULL_REQUEST_TEMPLATE.md`, no @-mention. CLAUDE.md and STATUS.md
  stay out of PR branches.
- Commit identity: `git -c user.name=LiamJ74 -c user.email=104723680+LiamJ74@users.noreply.github.com`.

## Devices

- Test on the Galaxy Z Fold3 only (`ANDROID_SERIAL=RFCR8077AJA`, Snapdragon 888, Armv8.2: no
  DIT, SB, PAuth; a SIGILL there alone is an instruction for `kernel/isa_compat.cpp`).
- Once a fix passes there, install it on the Z Fold7 too (Wi-Fi adb: `adb mdns services`, the
  `_adb-tls-connect` port). Install only, never test on it.
- App id `dev.liamj74.idroid`; the guest's files are under `files/mac/` (`run-as`).

## Build and run

```sh
export PATH=/opt/homebrew/bin:$PATH ANDROID_NDK=$HOME/Library/Android/sdk/ndk/29.0.14206865 ANDROID_HOME=$HOME/Library/Android/sdk
scripts/build.sh            # ikernel
scripts/build-audio.sh      # guest audio driver (iOS and macOS)
APP_ID=dev.liamj74.idroid scripts/build-apk.sh   # then add the release APK's GPU libs and sign
adb install --no-incremental -r build/apk/idroid-liam.apk
```

- Tracing: `files/mac/ikernel.args`, one argument a line (`--log`, `trap,missing`, `--only`, `NAME`).
  Empty it when done.
- Guest user `darwin`, password `darwin`, admin.
- `adb shell input tap` in trackpad mode clicks where the pointer is, not under the finger. Switch
  the key bar's pointer chip to the touch screen for a test, and back after (`mac_trackpad` in
  `shared_prefs/panel.xml`).
- Symbols: `ipsw dyld a2s work/mac-cache/dyld_shared_cache_arm64e ADDR`.
