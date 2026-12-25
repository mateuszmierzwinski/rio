package stats

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"math"
	"strconv"
)

// The layout of /dev/system_info, kernel/src/core/sysinfo.h: little-endian,
// a 256-byte header and three tables it names.
const (
	// SystemInfoBytes is the size of the area a reader maps.
	SystemInfoBytes = 8 * 4096

	sysinfoMagic   = 0x534f4952 // "RIOS"
	sysinfoVersion = 1
	sysinfoHeader  = 256
	cpuRecord      = 24
	procRecord     = 80
	mountRecord    = 112
)

// areaPicture is one decoded picture: the snapshot less its CPU shares,
// which need the picture before, and each hart's times to make them from.
type areaPicture struct {
	snap Snapshot
	cpus []cpuTimes
}

// table is one of the header's three: how many records, where, how long each.
type table struct{ count, at, size uint32 }

func le32(b []byte, at uint32) uint32 { return binary.LittleEndian.Uint32(b[at:]) }
func le64(b []byte, at uint32) uint64 { return binary.LittleEndian.Uint64(b[at:]) }

// signed is a 32-bit two's-complement field's value (a niceness, a
// temperature below zero).
func signed(v uint32) int64 {
	if v < 1<<31 {
		return int64(v)
	}
	return int64(v) - 1<<32
}

// text is a NUL-ended field.
func text(b []byte) string {
	if i := bytes.IndexByte(b, 0); i >= 0 {
		b = b[:i]
	}
	return string(b)
}

// records is a table's records, each at least min bytes; ErrSystemInfoCut
// when the table does not lie inside b.
func records(b []byte, at uint32, min uint32) ([][]byte, error) {
	t := table{le32(b, at), le32(b, at+4), le32(b, at+8)}
	end := uint64(t.at) + uint64(t.count)*uint64(t.size)
	if t.size < min || end > uint64(len(b)) {
		return nil, ErrSystemInfoCut
	}
	out := make([][]byte, 0, t.count)
	for i := uint32(0); i < t.count; i++ {
		out = append(out, b[t.at+i*t.size:t.at+(i+1)*t.size])
	}
	return out, nil
}

// decodeSystemInfo reads one consistent copy of the area.
func decodeSystemInfo(b []byte) (areaPicture, error) {
	if len(b) < sysinfoHeader || le32(b, 0) != sysinfoMagic || le32(b, 4) != sysinfoVersion {
		return areaPicture{}, ErrNotSystemInfo
	}
	cpus, err1 := records(b, 104, cpuRecord)
	procs, err2 := records(b, 116, procRecord)
	mounts, err3 := records(b, 128, mountRecord)
	for _, err := range []error{err1, err2, err3} {
		if err != nil {
			return areaPicture{}, err
		}
	}
	p := areaPicture{snap: headerOf(b)}
	for _, r := range cpus {
		p.cpus = append(p.cpus, cpuTimes{busy: le64(r, 0) + le64(r, 8), idle: le64(r, 16)})
	}
	for _, r := range procs {
		p.snap.Processes = append(p.snap.Processes, processOf(r))
	}
	for _, r := range mounts {
		p.snap.Mounts = append(p.snap.Mounts, Mount{Source: text(r[:32]), At: text(r[32:96]), Type: text(r[96:112])})
	}
	return p, nil
}

// headerOf is what the header alone says. Load is written as /proc/loadavg
// writes it, which is what the page and top parse.
func headerOf(b []byte) Snapshot {
	s := Snapshot{
		Kernel:    text(b[144:208]),
		UptimeSec: float64(le64(b, 16)) / 1e9,
		Switches:  le64(b, 24),
		Memory: Memory{TotalKB: le64(b, 32), FreeKB: le64(b, 40), AvailableKB: le64(b, 48),
			CachedKB: le64(b, 56), DirtyKB: le64(b, 64)},
		Load: fmt.Sprintf("%s %s %s %d/%d 0", hundredths(le32(b, 72)), hundredths(le32(b, 76)),
			hundredths(le32(b, 80)), le32(b, 84), le32(b, 88)),
	}
	if le32(b, 100) != 0 {
		celsius := math.Round(float64(signed(le32(b, 96)))/100) / 10
		s.TempC = &celsius
	}
	return s
}

// hundredths writes 465 as "4.65".
func hundredths(v uint32) string {
	return fmt.Sprintf("%d.%02d", v/100, v%100)
}

// processOf is one process record, its numbers as the text the /proc files gave.
func processOf(r []byte) Process {
	u := func(at uint32) string { return strconv.FormatUint(uint64(le32(r, at)), 10) }
	return Process{
		PID: u(0), PPID: u(4), UID: u(8), FDs: u(12),
		Niceness:    strconv.FormatInt(signed(le32(r, 16)), 10),
		State:       string(rune(le32(r, 20) & 0x7f)),
		MemoryBytes: strconv.FormatUint(le64(r, 24), 10),
		AliveSec:    strconv.FormatUint(le64(r, 32), 10),
		CPUNs:       strconv.FormatUint(le64(r, 40), 10),
		Name:        text(r[48:80]),
	}
}
