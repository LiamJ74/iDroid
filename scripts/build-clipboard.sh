#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds macOS's clipboard agent (guest/clipboard/mac.m, arm64e, macOS SDK) into
# build/guest-clipboard/idroid-clipboard-mac, ad hoc signed. The app puts it into the root's
# /usr/libexec at every boot (GuestFiles) and fwprep registers its LaunchAgent.
set -eu
cd "$(dirname "$0")/.."
O=build/guest-clipboard
mkdir -p "$O"
T="$O/idroid-clipboard-mac.new"
rm -f "$T"
trap 'rm -f "$T"' EXIT
xcrun -sdk macosx clang -arch arm64e -mmacosx-version-min=27.0 -O1 -Wall -fobjc-arc \
  -framework AppKit guest/clipboard/mac.m -o "$T"
codesign -f -s - "$T"
mv "$T" "$O/idroid-clipboard-mac"
ls -l "$O/idroid-clipboard-mac"
