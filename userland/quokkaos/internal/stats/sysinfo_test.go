package stats

import (
	"encoding/binary"
	"errors"
	"testing"
)

type fixedPicture struct {
	b   []byte
	err error
}

func (f fixedPicture) Picture() ([]byte, error) { return f.b, f.err }

func put32(b []byte, at int, v uint32) { binary.LittleEndian.PutUint32(b[at:], v) }
func put64(b []byte, at int, v uint64) { binary.LittleEndian.PutUint64(b[at:], v) }

// picture is an area as the kernel lays it out: two harts, one process,
// one mount. busy and idle are hart 0's times.
func picture(busy, idle uint64) []byte {
	b := make([]byte, SystemInfoBytes)
	put32(b, 0, sysinfoMagic)
	put32(b, 4, sysinfoVersion)
	put64(b, 16, 2_500_000_000) // sampled 2.5 s after boot
	put64(b, 24, 777)
	for i, kb := range []uint64{8000, 5000, 6000, 900, 12} {
		put64(b, 32+8*i, kb)
	}
	put32(b, 72, 465)
	put32(b, 76, 149)
	put32(b, 80, 91)
	put32(b, 84, 3)
	put32(b, 88, 307)
	put32(b, 96, 51623)
	put32(b, 100, 1)
	tables := []uint32{2, 256, 24, 1, 448, 80, 1, 20928, 112}
	for i, v := range tables {
		put32(b, 104+4*i, v)
	}
	copy(b[144:], "minikern version 1.1")
	put64(b, 256, busy-1) // user
	put64(b, 264, 1)      // system
	put64(b, 272, idle)
	p := b[448:]
	for i, v := range []uint32{7, 1, 1000, 9, 0xfffffffb, 'Z'} { // nice -5
		put32(p, 4*i, v)
	}
	put64(p, 24, 4096)
	put64(p, 32, 60)
	put64(p, 40, 123456789)
	copy(p[48:], "statsd")
	m := b[20928:]
	copy(m, "ROOT")
	copy(m[32:], "/")
	copy(m[96:], "xfs")
	return b
}

func TestDecodeSystemInfoReadsEveryField(t *testing.T) {
	p, err := decodeSystemInfo(picture(100, 300))
	if err != nil {
		t.Fatal(err)
	}
	s := p.snap
	if s.Kernel != "minikern version 1.1" || s.UptimeSec != 2.5 || s.Switches != 777 ||
		s.Load != "4.65 1.49 0.91 3/307 0" || s.TempC == nil || *s.TempC != 51.6 {
		t.Fatalf("header: %+v", s)
	}
	if s.Memory != (Memory{TotalKB: 8000, FreeKB: 5000, AvailableKB: 6000, CachedKB: 900, DirtyKB: 12}) {
		t.Fatalf("memory: %+v", s.Memory)
	}
	want := Process{PID: "7", PPID: "1", UID: "1000", FDs: "9", Niceness: "-5", State: "Z",
		MemoryBytes: "4096", AliveSec: "60", CPUNs: "123456789", Name: "statsd"}
	if len(s.Processes) != 1 || s.Processes[0] != want {
		t.Fatalf("processes: %+v", s.Processes)
	}
	if len(s.Mounts) != 1 || s.Mounts[0] != (Mount{Source: "ROOT", At: "/", Type: "xfs"}) {
		t.Fatalf("mounts: %+v", s.Mounts)
	}
	if len(p.cpus) != 2 || p.cpus[0] != (cpuTimes{busy: 100, idle: 300}) {
		t.Fatalf("cpus: %+v", p.cpus)
	}
	if _, ok := ParseLoad(s.Load); !ok {
		t.Fatalf("load %q does not parse as /proc/loadavg", s.Load)
	}
}

func TestDecodeSystemInfoRefusesWhatIsNotOne(t *testing.T) {
	wrongMagic, wrongVersion := picture(1, 1), picture(1, 1)
	put32(wrongMagic, 0, 0x12345678)
	put32(wrongVersion, 4, 2)
	for name, b := range map[string][]byte{"short": make([]byte, 100), "magic": wrongMagic, "version": wrongVersion} {
		if _, err := decodeSystemInfo(b); !errors.Is(err, ErrNotSystemInfo) {
			t.Errorf("%s: err = %v, want ErrNotSystemInfo", name, err)
		}
	}
}

func TestDecodeSystemInfoRefusesTablesThatDoNotFit(t *testing.T) {
	past, thin, many := picture(1, 1), picture(1, 1), picture(1, 1)
	put32(past, 120, SystemInfoBytes-40) // the process table starts 40 bytes before the end
	put32(thin, 124, 16)                 // records shorter than their fields
	put32(many, 116, 0xffffffff)         // a count that would wrap a 32-bit product
	for name, b := range map[string][]byte{"past": past, "thin": thin, "many": many} {
		if _, err := decodeSystemInfo(b); !errors.Is(err, ErrSystemInfoCut) {
			t.Errorf("%s: err = %v, want ErrSystemInfoCut", name, err)
		}
	}
}

func TestDecodeSystemInfoWithoutATemperatureSaysNone(t *testing.T) {
	b := picture(1, 1)
	put32(b, 100, 0)
	if p, err := decodeSystemInfo(b); err != nil || p.snap.TempC != nil {
		t.Fatalf("TempC = %v, err %v; want none", p.snap.TempC, err)
	}
}

func TestAreaCollectorSharesNeedTwoPictures(t *testing.T) {
	src := &fixedPicture{b: picture(100, 300)}
	c := NewFromArea(src)
	if first := c.Take(); len(first.CPUs) != 2 || first.CPUs[0].BusyPct != 0 || first.CPUs[0].Name != "cpu0" {
		t.Fatalf("first: %+v", first.CPUs)
	}
	src.b = picture(130, 370) // 30 busy of 100 since
	if second := c.Take(); second.CPUs[0].BusyPct != 30 {
		t.Fatalf("second: %+v", second.CPUs)
	}
}

func TestAreaCollectorGivesNothingForABadPicture(t *testing.T) {
	for name, src := range map[string]fixedPicture{
		"no picture": {err: errors.New("busy")}, "not one": {b: make([]byte, SystemInfoBytes)}} {
		if s := NewFromArea(src).Take(); s.Kernel != "" || s.Processes != nil || s.CPUs != nil {
			t.Errorf("%s: %+v", name, s)
		}
	}
}

func TestSigned(t *testing.T) {
	for v, want := range map[uint32]int64{0: 0, 19: 19, 0x7fffffff: 1<<31 - 1, 0xfffffffb: -5, 0x80000000: -(1 << 31)} {
		if got := signed(v); got != want {
			t.Errorf("signed(%#x) = %d, want %d", v, got, want)
		}
	}
}

func TestHundredths(t *testing.T) {
	for v, want := range map[uint32]string{0: "0.00", 5: "0.05", 465: "4.65", 2528: "25.28"} {
		if got := hundredths(v); got != want {
			t.Errorf("hundredths(%d) = %q, want %q", v, got, want)
		}
	}
}

func BenchmarkDecodeSystemInfo(b *testing.B) {
	p := picture(100, 300)
	for b.Loop() {
		_, _ = decodeSystemInfo(p)
	}
}
