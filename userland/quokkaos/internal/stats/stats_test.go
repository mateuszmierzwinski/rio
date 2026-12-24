package stats

import (
	"errors"
	"strings"
	"testing"
)

type fakeSource map[string]string

func (f fakeSource) ReadFile(p string) ([]byte, error) {
	if v, ok := f[p]; ok {
		return []byte(v), nil
	}
	return nil, errors.New("absent")
}

func (f fakeSource) ReadDir(p string) ([]string, error) {
	seen := map[string]bool{}
	var out []string
	for k := range f {
		rest, ok := strings.CutPrefix(k, p+"/")
		if !ok {
			continue
		}
		name, _, _ := strings.Cut(rest, "/")
		if !seen[name] {
			seen[name] = true
			out = append(out, name)
		}
	}
	return out, nil
}

func TestASnapshotReadsTheKernelsFiles(t *testing.T) {
	src := fakeSource{
		"/proc/version":           "minikern version 1.0\n",
		"/proc/uptime":            "22.37 0.00\n",
		"/proc/meminfo":           "MemTotal: 8000 kB\nMemFree: 6000 kB\nMemAvailable: 6500 kB\nCached: 700 kB\nDirty: 12 kB\n",
		"/proc/mounts":            "ROOT / xfs rw 0 0\nnetfs /net netfs rw 0 0\n",
		"/proc/stat":              "cpu  0 0 10 90\ncpu0 0 0 10 90\nctxt 42\n",
		"/proc/ps/by-pid/1/pid":   "1\n",
		"/proc/ps/by-pid/1/state": "R\n",
		"/proc/ps/by-pid/1/name":  "init\n",
		"/proc/thermal":           "temp_millidegrees: 41708\n",
	}
	c := New(src)
	s := c.Take()
	if s.Kernel != "minikern version 1.0" || s.UptimeSec != 22.37 || s.Memory.FreeKB != 6000 {
		t.Fatalf("snapshot %+v", s)
	}
	if m := s.Memory; m.AvailableKB != 6500 || m.CachedKB != 700 || m.DirtyKB != 12 {
		t.Fatalf("memory %+v", m)
	}
	if len(s.Mounts) != 2 || s.Mounts[1].At != "/net" || s.Switches != 42 {
		t.Fatalf("mounts %+v switches %d", s.Mounts, s.Switches)
	}
	if s.TempC == nil || *s.TempC != 41.7 {
		t.Fatalf("temp_c %v, want 41.7", s.TempC)
	}
	if len(s.Processes) != 1 || s.Processes[0].State != "R" || s.Processes[0].Name != "init" {
		t.Fatalf("processes %+v", s.Processes)
	}
	if len(s.CPUs) != 1 || s.CPUs[0].BusyPct != 0 {
		t.Fatalf("first sample must read 0%%: %+v", s.CPUs)
	}
	src["/proc/stat"] = "cpu0 0 0 40 100\n"
	if got := c.Take().CPUs[0].BusyPct; got < 74.9 || got > 75.1 {
		t.Fatalf("busy %v, want 75 (30 busy of 40)", got)
	}
}

func TestAMissingFileLeavesItsPartEmpty(t *testing.T) {
	s := New(fakeSource{}).Take()
	if s.Kernel != "" || s.TempC != nil || len(s.Processes) != 0 || len(s.CPUs) != 0 {
		t.Fatalf("snapshot %+v", s)
	}
}

func TestBusyBetweenRefusesACounterThatWentBackwards(t *testing.T) {
	if busyBetween(cpuTimes{busy: 10, idle: 10}, cpuTimes{busy: 5, idle: 20}) != 0 {
		t.Fatal("a reset counter must not read as a negative or huge share")
	}
}
