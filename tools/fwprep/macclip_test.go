// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"os"
	"path/filepath"
	"testing"

	"github.com/blacktop/go-plist"
)

func TestEnsureMacClipboardAgent(t *testing.T) {
	root := t.TempDir()
	for _, rel := range []string{"System/Library/xpc", "usr/libexec"} {
		if err := os.MkdirAll(filepath.Join(root, rel), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	cachePath := filepath.Join(root, "System/Library/xpc/launchd.plist")
	if err := writePlist(cachePath, map[string]any{"LaunchDaemons": map[string]any{}}); err != nil {
		t.Fatal(err)
	}
	agentPath := filepath.Join(root, macClipboardAgentKey)
	cached := func() map[string]any {
		raw, err := os.ReadFile(cachePath)
		if err != nil {
			t.Fatal(err)
		}
		var doc map[string]any
		if _, err := plist.Unmarshal(raw, &doc); err != nil {
			t.Fatal(err)
		}
		job, _ := doc["LaunchDaemons"].(map[string]any)[macClipboardAgentKey].(map[string]any)
		return job
	}

	// Without the binary, nothing.
	if err := ensureMacClipboardAgent(root); err != nil {
		t.Fatal(err)
	}
	if cached() != nil {
		t.Fatal("agent registered without its binary")
	}

	// With it, the agent in the cache and its plist, both for the user's session; twice is the same.
	bin := filepath.Join(root, "usr/libexec/idroid-clipboard")
	if err := os.WriteFile(bin, []byte("bin"), 0o755); err != nil {
		t.Fatal(err)
	}
	for i := 0; i < 2; i++ {
		if err := ensureMacClipboardAgent(root); err != nil {
			t.Fatal(err)
		}
	}
	if job := cached(); job["LimitLoadToSessionType"] != "Aqua" || job["RunAtLoad"] != true {
		t.Fatalf("cached agent: %#v", job)
	}
	if _, err := os.Stat(agentPath); err != nil {
		t.Fatalf("agent plist: %v", err)
	}
	if !macCoreAgents["dev.idroid.clipboard"] {
		t.Fatal("launchd pruning would strip the agent's RunAtLoad")
	}

	// The binary gone, the agent too.
	if err := os.Remove(bin); err != nil {
		t.Fatal(err)
	}
	if err := ensureMacClipboardAgent(root); err != nil {
		t.Fatal(err)
	}
	if cached() != nil {
		t.Fatal("agent still registered")
	}
	if _, err := os.Stat(agentPath); !os.IsNotExist(err) {
		t.Fatalf("agent plist still there: %v", err)
	}
}
