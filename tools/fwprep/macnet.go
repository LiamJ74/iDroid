// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/binary"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"reflect"
	"strings"

	"github.com/blacktop/go-plist"
)

const (
	macSCPrefsRelPath = "Library/Preferences/SystemConfiguration/preferences.plist"
	// Marks an en0 IPv4 configuration this file wrote, so a later boot may move it to the
	// next network's address while a configuration the user made stays theirs.
	macAutoIPv4Key = "dev.idroid.auto"
)

// macIPv4 is the Android default network's IPv4 address, as the app's NetworkLink writes it
// beside the root before every boot (network-v4: address, mask, gateway, has-default, each 4
// bytes in network order), and its DNS servers (network-dns, one per line).
type macIPv4 struct {
	addr, mask, router net.IP
	dns                []string
}

func readMacIPv4(home string) (*macIPv4, error) {
	raw, err := os.ReadFile(filepath.Join(home, "network-v4"))
	if err != nil {
		if os.IsNotExist(err) {
			return nil, nil
		}
		return nil, err
	}
	for ; len(raw) >= 16; raw = raw[16:] {
		if binary.BigEndian.Uint32(raw[12:16]) == 0 {
			continue // an address with no default route reaches no Internet
		}
		v := &macIPv4{addr: net.IP(raw[0:4]), mask: net.IP(raw[4:8])}
		if gw := net.IP(raw[8:12]); !gw.Equal(net.IPv4zero.To4()) {
			v.router = gw
		}
		if dns, err := os.ReadFile(filepath.Join(home, "network-dns")); err == nil {
			for _, line := range strings.Fields(string(dns)) {
				if ip := net.ParseIP(line); ip != nil && ip.To4() != nil {
					v.dns = append(v.dns, line)
				}
			}
		}
		return v, nil
	}
	return nil, nil
}

// syncMacEthernet gives macOS's en0 service Android's IPv4 address by hand. Its DHCP client
// cannot run here (an Android app may not bind port 68), so en0 stays without an address and
// macOS shows no network at all, though ikernel carries its sockets over Android's own
// connection (#210). The address only has to be the one Android uses: ikernel answers for en0
// with it. A service the user set up by hand is left alone; one still on DHCP, or one this
// function set up on an earlier boot, follows Android's network of this boot. With no
// network at boot the file stays as it is.
func syncMacEthernet(root string) error {
	path := filepath.Join(root, macSCPrefsRelPath)
	raw, err := os.ReadFile(path)
	if err != nil {
		if os.IsNotExist(err) {
			return nil
		}
		return err
	}
	v, err := readMacIPv4(filepath.Dir(root))
	if err != nil || v == nil {
		return err
	}
	doc := map[string]any{}
	format, err := plist.Unmarshal(raw, &doc)
	if err != nil {
		return fmt.Errorf("read %s: %w", macSCPrefsRelPath, err)
	}
	want := map[string]any{
		"ConfigMethod": "Manual",
		"Addresses":    []any{v.addr.String()},
		"SubnetMasks":  []any{v.mask.String()},
		macAutoIPv4Key: true,
	}
	if v.router != nil {
		want["Router"] = v.router.String()
	}
	changed := false
	services, _ := doc["NetworkServices"].(map[string]any)
	for _, s := range services {
		svc, _ := s.(map[string]any)
		iface, _ := svc["Interface"].(map[string]any)
		if svc == nil || iface["DeviceName"] != "en0" {
			continue
		}
		ipv4, _ := svc["IPv4"].(map[string]any)
		if method, _ := ipv4["ConfigMethod"].(string); method != "" && method != "DHCP" && ipv4[macAutoIPv4Key] != true {
			continue
		}
		if !reflect.DeepEqual(ipv4, want) {
			svc["IPv4"] = want
			changed = true
		}
		if len(v.dns) > 0 {
			dns, _ := svc["DNS"].(map[string]any)
			if dns == nil {
				dns = map[string]any{}
				svc["DNS"] = dns
			}
			servers := make([]any, len(v.dns))
			for i, d := range v.dns {
				servers[i] = d
			}
			if !reflect.DeepEqual(dns["ServerAddresses"], servers) {
				dns["ServerAddresses"] = servers
				changed = true
			}
		}
	}
	if !changed {
		return nil
	}
	out, err := plist.Marshal(doc, format)
	if err != nil {
		return fmt.Errorf("marshal %s: %w", macSCPrefsRelPath, err)
	}
	st, err := os.Stat(path)
	if err != nil {
		return err
	}
	return writeFileAtomicMode(path, out, st.Mode().Perm())
}
