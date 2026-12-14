// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"os"
	"path/filepath"
	"reflect"
	"testing"

	"github.com/blacktop/go-plist"
)

func macNetFixture(t *testing.T, ipv4 map[string]any, v4 []byte) (root, path string) {
	t.Helper()
	home := t.TempDir()
	root = filepath.Join(home, "root")
	path = filepath.Join(root, macSCPrefsRelPath)
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		t.Fatal(err)
	}
	doc := map[string]any{"NetworkServices": map[string]any{
		"S1": map[string]any{
			"Interface": map[string]any{"DeviceName": "en0", "Type": "Ethernet"},
			"IPv4":      ipv4,
		},
		"S2": map[string]any{
			"Interface": map[string]any{"DeviceName": "en1"},
			"IPv4":      map[string]any{"ConfigMethod": "DHCP"},
		},
	}}
	b, err := plist.Marshal(doc, plist.XMLFormat)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, b, 0o644); err != nil {
		t.Fatal(err)
	}
	if v4 != nil {
		if err := os.WriteFile(filepath.Join(home, "network-v4"), v4, 0o600); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.WriteFile(filepath.Join(home, "network-dns"), []byte("192.168.1.1\nfe80::1\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	return root, path
}

func readServices(t *testing.T, path string) map[string]any {
	t.Helper()
	raw, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	doc := map[string]any{}
	if _, err := plist.Unmarshal(raw, &doc); err != nil {
		t.Fatal(err)
	}
	return doc["NetworkServices"].(map[string]any)
}

// 192.168.1.105/24 via 192.168.1.1 with a default route, after an address without one.
var testV4 = []byte{
	10, 0, 0, 9, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	192, 168, 1, 105, 255, 255, 255, 0, 192, 168, 1, 1, 0, 0, 0, 1,
}

func TestSyncMacEthernet(t *testing.T) {
	root, path := macNetFixture(t, map[string]any{"ConfigMethod": "DHCP"}, testV4)
	if err := syncMacEthernet(root); err != nil {
		t.Fatal(err)
	}
	s := readServices(t, path)
	en0 := s["S1"].(map[string]any)
	want := map[string]any{
		"ConfigMethod": "Manual", "Addresses": []any{"192.168.1.105"},
		"SubnetMasks": []any{"255.255.255.0"}, "Router": "192.168.1.1", macAutoIPv4Key: true,
	}
	if !reflect.DeepEqual(en0["IPv4"], want) {
		t.Fatalf("en0 IPv4 = %v", en0["IPv4"])
	}
	if got := en0["DNS"].(map[string]any)["ServerAddresses"]; !reflect.DeepEqual(got, []any{"192.168.1.1"}) {
		t.Fatalf("DNS = %v", got)
	}
	if got := s["S2"].(map[string]any)["IPv4"].(map[string]any)["ConfigMethod"]; got != "DHCP" {
		t.Fatalf("en1 changed: %v", got)
	}

	// The next boot's network replaces an address this function wrote.
	next := append([]byte{}, testV4...)
	next[19] = 42
	if err := os.WriteFile(filepath.Join(filepath.Dir(root), "network-v4"), next, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := syncMacEthernet(root); err != nil {
		t.Fatal(err)
	}
	if got := readServices(t, path)["S1"].(map[string]any)["IPv4"].(map[string]any)["Addresses"]; !reflect.DeepEqual(got, []any{"192.168.1.42"}) {
		t.Fatalf("not followed: %v", got)
	}
}

func TestSyncMacEthernetKeepsUserManual(t *testing.T) {
	mine := map[string]any{"ConfigMethod": "Manual", "Addresses": []any{"10.1.2.3"}}
	root, path := macNetFixture(t, mine, testV4)
	if err := syncMacEthernet(root); err != nil {
		t.Fatal(err)
	}
	if got := readServices(t, path)["S1"].(map[string]any)["IPv4"]; !reflect.DeepEqual(got, mine) {
		t.Fatalf("user's config changed: %v", got)
	}
}

func TestSyncMacEthernetOffline(t *testing.T) {
	root, path := macNetFixture(t, map[string]any{"ConfigMethod": "DHCP"}, nil)
	before, _ := os.ReadFile(path)
	if err := syncMacEthernet(root); err != nil {
		t.Fatal(err)
	}
	if after, _ := os.ReadFile(path); string(after) != string(before) {
		t.Fatal("changed with no network")
	}
}
