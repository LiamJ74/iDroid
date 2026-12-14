// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"os"
	"path/filepath"
	"reflect"
	"syscall"

	"github.com/blacktop/go-plist"
)

const macClipboardAgentKey = "/System/Library/LaunchAgents/dev.idroid.clipboard.plist"

// ensureMacClipboardAgent registers dev.idroid.clipboard, the clipboard shared with Android
// (guest/clipboard/mac.m), as a LaunchAgent of the user's session in launchd's cache and in
// System/Library/LaunchAgents while /usr/libexec/idroid-clipboard is installed (GuestFiles),
// and removes it once the binary is gone.
func ensureMacClipboardAgent(root string) error {
	oldMask := syscall.Umask(0)
	defer syscall.Umask(oldMask)

	_, binErr := os.Stat(filepath.Join(root, "usr/libexec/idroid-clipboard"))
	if binErr != nil && !os.IsNotExist(binErr) {
		return binErr
	}
	cachePath := filepath.Join(root, "System/Library/xpc/launchd.plist")
	raw, err := os.ReadFile(cachePath)
	if os.IsNotExist(err) {
		return nil
	}
	if err != nil {
		return err
	}
	if binErr != nil && !bytes.Contains(raw, []byte(macClipboardAgentKey)) {
		return nil
	}
	var doc map[string]any
	if _, err := plist.Unmarshal(raw, &doc); err != nil {
		return err
	}
	lds, _ := doc["LaunchDaemons"].(map[string]any)
	if lds == nil {
		return nil
	}
	agentPath := filepath.Join(root, macClipboardAgentKey)
	job := map[string]any{
		"Label":                  "dev.idroid.clipboard",
		"ProgramArguments":       []any{"/usr/libexec/idroid-clipboard"},
		"LimitLoadToSessionType": "Aqua",
		"ProcessType":            "Background",
		"RunAtLoad":              true,
		"KeepAlive":              true,
	}
	if binErr != nil {
		delete(lds, macClipboardAgentKey)
		job = nil
	} else if _, err := os.Stat(agentPath); err == nil && reflect.DeepEqual(lds[macClipboardAgentKey], job) {
		return nil
	} else {
		lds[macClipboardAgentKey] = job
	}
	out, err := plist.Marshal(doc, plist.BinaryFormat)
	if err != nil {
		return err
	}
	if err := writeFileAtomic(cachePath, out); err != nil {
		return err
	}
	_ = os.Chmod(cachePath, 0o444)
	if job == nil {
		if err := os.Remove(agentPath); err != nil && !os.IsNotExist(err) {
			return err
		}
		return nil
	}
	b, err := plist.Marshal(job, plist.XMLFormat)
	if err != nil {
		return err
	}
	if err := os.MkdirAll(filepath.Dir(agentPath), 0o755); err != nil {
		return err
	}
	if err := writeFileAtomic(agentPath, b); err != nil {
		return err
	}
	return os.Chmod(agentPath, 0o444)
}
