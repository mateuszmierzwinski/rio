package main

import (
	"bytes"
	"encoding/binary"
	"errors"
	"strings"
	"syscall"
	"testing"
)

// fakeKernel answers Check with a report built by the test, or err.
type fakeKernel struct {
	raw      [reportBytes]byte
	err      error
	asks     []string
	repaired bool
}

func (f *fakeKernel) Examine(dir string, repair bool) ([reportBytes]byte, error) {
	f.asks = append(f.asks, dir)
	f.repaired = repair
	return f.raw, f.err
}

// rawReport lays a report out as the kernel does.
func rawReport(rc int64, fixes uint64, counts map[int]uint64, refused string) [reportBytes]byte {
	var raw [reportBytes]byte
	binary.LittleEndian.PutUint64(raw[0:], uint64(rc))
	binary.LittleEndian.PutUint64(raw[8:], fixes)
	for i, v := range counts {
		binary.LittleEndian.PutUint64(raw[16+8*i:], v)
	}
	copy(raw[16+8*len(countNames):], refused)
	return raw
}

func run(t *testing.T, f *fakeKernel) (int, string) {
	t.Helper()
	var out bytes.Buffer
	status, err := newChecker(f, &out, false).Run("/")
	if err != nil && f.err == nil {
		t.Fatalf("Run: %v", err)
	}
	return status, out.String()
}

func TestTheLayoutIsTheKernels(t *testing.T) {
	if 16+8*len(countNames)+104 != reportBytes {
		t.Fatalf("report is %d bytes, the kernel's 288", 16+8*len(countNames)+104)
	}
	if (xfscheckRequest>>16)&0x3fff != reportBytes || xfscheckRequest>>30 != 2 {
		t.Fatalf("request %#x does not encode a %d-byte read", xfscheckRequest, reportBytes)
	}
}

func TestACleanVolumeExitsZero(t *testing.T) {
	f := &fakeKernel{raw: rawReport(0, 0, map[int]uint64{6: 4, 7: 250}, "")}
	status, out := run(t, f)
	if status != exitClean || !strings.Contains(out, "clean") || !strings.Contains(out, "inodes_checked     250") {
		t.Fatalf("status %d, out %q", status, out)
	}
	if len(f.asks) != 1 || f.asks[0] != "/" {
		t.Fatalf("asked %v, want [/]", f.asks)
	}
}

func TestDamageExitsNonZeroWithItsCounts(t *testing.T) {
	f := &fakeKernel{raw: rawReport(-errnoUClean, 3, map[int]uint64{8: 1, 16: 1, 12: 1}, "")}
	status, out := run(t, f)
	if status != exitDamaged || !strings.Contains(out, "DAMAGED: 3") || !strings.Contains(out, "inodes_bad         1") {
		t.Fatalf("status %d, out %q", status, out)
	}
}

func TestAnUnfinishedCheckSaysWhy(t *testing.T) {
	f := &fakeKernel{raw: rawReport(-95, 0, nil, "a secondary superblock is damaged")}
	status, out := run(t, f)
	if status != exitUnfinished || !strings.Contains(out, "a secondary superblock is damaged") {
		t.Fatalf("status %d, out %q", status, out)
	}
}

func TestARefusalIsNotAClean(t *testing.T) {
	f := &fakeKernel{err: syscall.EPERM}
	status, err := newChecker(f, &bytes.Buffer{}, false).Run("/")
	if status != exitNotRun || !errors.Is(err, syscall.EPERM) {
		t.Fatalf("status %d, err %v", status, err)
	}
}

func TestFindingsWithoutTheRCAreNotClean(t *testing.T) {
	f := &fakeKernel{raw: rawReport(0, 2, nil, "")}
	if status, _ := run(t, f); status == exitClean {
		t.Fatalf("a report with fixes exited clean")
	}
}

func TestAReasonFillingItsFieldIsKeptWhole(t *testing.T) {
	long := strings.Repeat("x", 104)
	r := decodeReport(rawReport(-12, 0, nil, long))
	if r.Refused != long {
		t.Fatalf("reason %d bytes, want 104", len(r.Refused))
	}
}

func TestARepairThatFinishedExitsZeroAndSaysWhat(t *testing.T) {
	f := &fakeKernel{raw: rawReport(0, 4, map[int]uint64{8: 2, 16: 2}, "")}
	var out bytes.Buffer
	status, err := newChecker(f, &out, true).Run("/")
	if err != nil || status != exitClean || !f.repaired || !strings.Contains(out.String(), "REPAIRED: 4") {
		t.Fatalf("status %d, err %v, repaired %v, out %q", status, err, f.repaired, out.String())
	}
}

func TestARepairThatStoppedIsNotClean(t *testing.T) {
	f := &fakeKernel{raw: rawReport(-95, 3, nil, "a damaged secondary superblock")}
	status, _ := newChecker(f, &bytes.Buffer{}, true).Run("/")
	if status != exitUnfinished {
		t.Fatalf("status %d, want %d", status, exitUnfinished)
	}
}

func TestACheckNeverAsksForARepair(t *testing.T) {
	f := &fakeKernel{raw: rawReport(0, 0, nil, "")}
	if _, _ = newChecker(f, &bytes.Buffer{}, false).Run("/"); f.repaired {
		t.Fatalf("a check sent XFSREPAIR")
	}
}
