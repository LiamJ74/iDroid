// SPDX-License-Identifier: GPL-3.0-or-later

package main

// A reader of Apple's UDIF disk images (.dmg), written from the format's public
// descriptions: a 512-byte "koly" trailer points at an XML property list whose blkx
// resources each carry a "mish" table of chunks, every chunk a run of 512-byte sectors
// stored raw, as zeros, or compressed (ADC, zlib, bzip2, LZFSE or LZMA). The image's disk
// is read through it as an io.ReaderAt; a GPT on it gives the APFS partition, which the
// image's APFS reader takes like any other.

import (
	"bytes"
	"compress/bzip2"
	"compress/zlib"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"sort"
	"sync"

	"github.com/blacktop/go-plist"
	"github.com/blacktop/lzfse-cgo"
	lru "github.com/hashicorp/golang-lru/v2"
	"github.com/ulikunitz/xz"
	"github.com/ulikunitz/xz/lzma"
)

const (
	udifSector   = 512
	udifZero     = 0x00000000
	udifRaw      = 0x00000001
	udifIgnore   = 0x00000002
	udifADC      = 0x80000004
	udifZlib     = 0x80000005
	udifBzip2    = 0x80000006
	udifLZFSE    = 0x80000007
	udifLZMA     = 0x80000008
	udifComment  = 0x7ffffffe
	udifEnd      = 0xffffffff
	udifMishHead = 204
	udifChunkLen = 40
)

type udifChunk struct {
	kind            uint32
	sector, sectors uint64 // on the disk
	offset, length  uint64 // in the file
}

// udif is the disk of a UDIF image. Decompressed chunks are kept in a small cache: a reader
// asks for blocks one by one, and many fall in the same chunk.
type udif struct {
	src    io.ReaderAt
	chunks []udifChunk // by sector
	size   int64
	cache  *lru.Cache[int, []byte]
	locks  []sync.Mutex // a chunk is decompressed once, chunks in parallel
}

// isUDIF reports whether the file ends in a UDIF trailer.
func isUDIF(src io.ReaderAt, size int64) bool {
	if size < udifSector {
		return false
	}
	magic := make([]byte, 4)
	_, err := src.ReadAt(magic, size-udifSector)
	return err == nil && string(magic) == "koly"
}

func openUDIF(src io.ReaderAt, size int64) (*udif, error) {
	koly := make([]byte, udifSector)
	if _, err := src.ReadAt(koly, size-udifSector); err != nil {
		return nil, err
	}
	be := binary.BigEndian
	if string(koly[:4]) != "koly" {
		return nil, errors.New("not a UDIF image")
	}
	dataFork := be.Uint64(koly[24:])
	xmlOff, xmlLen := be.Uint64(koly[216:]), be.Uint64(koly[224:])
	if xmlLen == 0 || xmlLen > 64<<20 || int64(xmlOff+xmlLen) > size {
		return nil, errors.New("UDIF image without its property list")
	}
	raw := make([]byte, xmlLen)
	if _, err := src.ReadAt(raw, int64(xmlOff)); err != nil {
		return nil, err
	}
	doc := map[string]any{}
	if _, err := plist.Unmarshal(raw, &doc); err != nil {
		return nil, fmt.Errorf("UDIF property list: %w", err)
	}
	fork, _ := doc["resource-fork"].(map[string]any)
	blkx, _ := fork["blkx"].([]any)
	d := &udif{src: src}
	for _, b := range blkx {
		entry, _ := b.(map[string]any)
		m, _ := entry["Data"].([]byte)
		if len(m) < udifMishHead || string(m[:4]) != "mish" {
			return nil, errors.New("UDIF block table without its mish header")
		}
		first, dataOff := be.Uint64(m[8:]), be.Uint64(m[24:])
		n := int(be.Uint32(m[200:]))
		if len(m) < udifMishHead+n*udifChunkLen {
			return nil, errors.New("UDIF block table cut short")
		}
		for i := 0; i < n; i++ {
			c := m[udifMishHead+i*udifChunkLen:]
			ch := udifChunk{
				kind:    be.Uint32(c),
				sector:  first + be.Uint64(c[8:]),
				sectors: be.Uint64(c[16:]),
				offset:  dataFork + dataOff + be.Uint64(c[24:]),
				length:  be.Uint64(c[32:]),
			}
			if ch.kind == udifComment || ch.kind == udifEnd || ch.sectors == 0 {
				continue
			}
			d.chunks = append(d.chunks, ch)
			if end := int64(ch.sector+ch.sectors) * udifSector; end > d.size {
				d.size = end
			}
		}
	}
	sort.Slice(d.chunks, func(i, j int) bool { return d.chunks[i].sector < d.chunks[j].sector })
	var err error
	d.locks = make([]sync.Mutex, len(d.chunks))
	if d.cache, err = lru.New[int, []byte](4 * workers); err != nil {
		return nil, err
	}
	return d, nil
}

func (d *udif) Size() int64 { return d.size }

func (d *udif) ReadAt(p []byte, off int64) (int, error) {
	n := 0
	for n < len(p) {
		pos := off + int64(n)
		if pos >= d.size {
			return n, io.EOF
		}
		sector := uint64(pos / udifSector)
		i := sort.Search(len(d.chunks), func(i int) bool { return d.chunks[i].sector+d.chunks[i].sectors > sector })
		if i == len(d.chunks) || d.chunks[i].sector > sector {
			// A hole between chunks reads as zeros, as an unwritten disk does.
			end := d.size
			if i < len(d.chunks) {
				end = int64(d.chunks[i].sector) * udifSector
			}
			k := int(min(int64(len(p)-n), end-pos))
			clear(p[n : n+k])
			n += k
			continue
		}
		data, err := d.chunk(i)
		if err != nil {
			return n, err
		}
		from := pos - int64(d.chunks[i].sector)*udifSector
		n += copy(p[n:], data[from:])
	}
	return n, nil
}

func (d *udif) chunk(i int) ([]byte, error) {
	if b, ok := d.cache.Get(i); ok {
		return b, nil
	}
	d.locks[i].Lock()
	defer d.locks[i].Unlock()
	if b, ok := d.cache.Get(i); ok {
		return b, nil
	}
	c := d.chunks[i]
	out := make([]byte, c.sectors*udifSector)
	if c.kind != udifZero && c.kind != udifIgnore {
		in := make([]byte, c.length)
		if _, err := d.src.ReadAt(in, int64(c.offset)); err != nil {
			return nil, fmt.Errorf("UDIF chunk at sector %d: %w", c.sector, err)
		}
		if err := udifDecode(c.kind, in, out); err != nil {
			return nil, fmt.Errorf("UDIF chunk at sector %d: %w", c.sector, err)
		}
	}
	d.cache.Add(i, out)
	return out, nil
}

func udifDecode(kind uint32, in, out []byte) error {
	var r io.Reader
	switch kind {
	case udifRaw:
		copy(out, in)
		return nil
	case udifADC:
		return adcDecode(in, out)
	case udifLZFSE:
		if n := lzfse.DecodeBufferInto(in, out); n != len(out) {
			return fmt.Errorf("LZFSE gave %d bytes of %d", n, len(out))
		}
		return nil
	case udifZlib:
		z, err := zlib.NewReader(bytes.NewReader(in))
		if err != nil {
			return err
		}
		r = z
	case udifBzip2:
		r = bzip2.NewReader(bytes.NewReader(in))
	case udifLZMA:
		var err error
		if bytes.HasPrefix(in, []byte("\xfd7zXZ\x00")) {
			r, err = xz.NewReader(bytes.NewReader(in))
		} else {
			r, err = lzma.NewReader(bytes.NewReader(in))
		}
		if err != nil {
			return err
		}
	default:
		return fmt.Errorf("unknown chunk type %#x", kind)
	}
	_, err := io.ReadFull(r, out)
	return err
}

// adcDecode undoes Apple Data Compression, an LZ77 of three kinds of op: a literal run
// (high bit set), a long match (0x40 set, 16-bit distance) and a short one (10-bit
// distance).
func adcDecode(in, out []byte) error {
	o := 0
	for i := 0; i < len(in) && o < len(out); {
		b := in[i]
		var length, dist int
		switch {
		case b&0x80 != 0:
			length = int(b&0x7f) + 1
			if i+1+length > len(in) || o+length > len(out) {
				return errors.New("ADC literal past the end")
			}
			copy(out[o:], in[i+1:i+1+length])
			i, o = i+1+length, o+length
			continue
		case b&0x40 != 0:
			if i+2 >= len(in) {
				return errors.New("ADC match cut short")
			}
			length, dist = int(b&0x3f)+4, int(in[i+1])<<8|int(in[i+2])
			i += 3
		default:
			if i+1 >= len(in) {
				return errors.New("ADC match cut short")
			}
			length, dist = int(b>>2&0xf)+3, int(b&3)<<8|int(in[i+1])
			i += 2
		}
		from := o - dist - 1
		if from < 0 || o+length > len(out) {
			return errors.New("ADC match outside the output")
		}
		for k := 0; k < length; k++ { // may overlap its own output
			out[o+k] = out[from+k]
		}
		o += length
	}
	return nil
}

// apfsGUID is the APFS partition type as a GPT stores it (the first three fields little-endian).
var apfsGUID = []byte{0xef, 0x57, 0x34, 0x7c, 0x00, 0x00, 0xaa, 0x11, 0xaa, 0x11, 0x00, 0x30, 0x65, 0x43, 0xec, 0xac}

// apfsPartition finds the APFS container on a disk: a GPT's APFS partition, or the whole
// disk when it is one container with no partition map. HFS+ disks are not read.
func apfsPartition(disk io.ReaderAt, size int64) (io.ReaderAt, int64, error) {
	isNX := func(off int64) bool {
		m := make([]byte, 4)
		_, err := disk.ReadAt(m, off+32)
		return err == nil && string(m) == "NXSB"
	}
	hdr := make([]byte, 92)
	if _, err := disk.ReadAt(hdr, udifSector); err == nil && string(hdr[:8]) == "EFI PART" {
		le := binary.LittleEndian
		table, count, entry := int64(le.Uint64(hdr[72:])), int(le.Uint32(hdr[80:])), int64(le.Uint32(hdr[84:]))
		if entry < 128 || count > 1024 {
			return nil, 0, errors.New("GPT with a malformed partition table")
		}
		e := make([]byte, entry)
		for i := 0; i < count; i++ {
			if _, err := disk.ReadAt(e, table*udifSector+int64(i)*entry); err != nil {
				return nil, 0, err
			}
			first, last := int64(le.Uint64(e[32:])), int64(le.Uint64(e[40:]))
			if !bytes.Equal(e[:16], apfsGUID) || last < first {
				continue
			}
			off, n := first*udifSector, (last-first+1)*udifSector
			if off+n > size || !isNX(off) {
				continue
			}
			return io.NewSectionReader(disk, off, n), n, nil
		}
		return nil, 0, errors.New("no APFS partition in the disk image (HFS+ images are not read yet)")
	}
	if isNX(0) {
		return disk, size, nil
	}
	return nil, 0, errors.New("neither a GPT nor an APFS container in the disk image")
}
