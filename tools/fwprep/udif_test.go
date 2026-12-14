// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"crypto/rand"
	"os"
	"os/exec"
	"path/filepath"
	"testing"
)

// Each of hdiutil's UDIF formats, made from one APFS folder, reads back as that folder. Only
// on a Mac, where hdiutil makes them.
func TestUDIFFormats(t *testing.T) {
	if _, err := exec.LookPath("hdiutil"); err != nil {
		t.Skip("no hdiutil")
	}
	dir := t.TempDir()
	src := filepath.Join(dir, "src")
	big := make([]byte, 3<<20) // spans several chunks
	rand.Read(big[:1<<20])     // and some of it does not compress
	files := map[string][]byte{
		"hello.txt":       []byte("hello, disk image\n"),
		"App.app/big.bin": big,
		"App.app/empty":   nil,
	}
	for name, data := range files {
		p := filepath.Join(src, name)
		if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(p, data, 0o644); err != nil {
			t.Fatal(err)
		}
	}
	for _, format := range []string{"UDRO", "UDCO", "UDZO", "UDBZ", "ULFO", "ULMO"} {
		t.Run(format, func(t *testing.T) {
			dmg := filepath.Join(dir, format+".dmg")
			out, err := exec.Command("hdiutil", "create", "-quiet", "-fs", "APFS", "-volname", "Test",
				"-srcfolder", src, "-format", format, dmg).CombinedOutput()
			if err != nil {
				t.Skipf("hdiutil create: %v: %s", err, out)
			}
			img, err := openImage(dmg)
			if err != nil {
				t.Fatal(err)
			}
			defer img.Close()
			dest := filepath.Join(dir, format)
			if err := extract(img, "", dest, extractOptions{}, func(int64, int64) {}); err != nil {
				t.Fatal(err)
			}
			for name, want := range files {
				got, err := os.ReadFile(filepath.Join(dest, name))
				if err != nil {
					t.Fatal(err)
				}
				if !bytes.Equal(got, want) {
					t.Fatalf("%s: %d bytes differ from the %d written", name, len(got), len(want))
				}
			}
		})
	}
}

func TestADC(t *testing.T) {
	// "ab" as a literal, then a short match of 4 at distance 2 (overlapping), then a long
	// match of 4 at distance 6.
	in := []byte{0x81, 'a', 'b', 0x04, 0x01, 0x40, 0x00, 0x05}
	out := make([]byte, 10)
	if err := adcDecode(in, out); err != nil {
		t.Fatal(err)
	}
	if string(out) != "abababab"+"ab" {
		t.Fatalf("got %q", out)
	}
}
