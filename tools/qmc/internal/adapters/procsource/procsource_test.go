package procsource

import (
	"errors"
	"os"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// fakeFiles is a filesystem a test chooses: some files present, the rest
// absent with the error a real one would give. Hand-written rather than
// generated (ORG.md §6).
type fakeFiles struct {
	content map[string]string
	reads   int
}

func (f *fakeFiles) ReadFile(path string) ([]byte, error) {
	f.reads++
	text, ok := f.content[path]
	if !ok {
		return nil, &os.PathError{Op: "open", Path: path, Err: os.ErrNotExist}
	}
	return []byte(text), nil
}

// files is a filesystem holding one file.
func files(path, content string) *fakeFiles {
	return &fakeFiles{content: map[string]string{path: content}}
}

// The board's own /proc/thermal, as kernel
// writes it — copied from the kernel's generator rather than invented, so
// this test fails if the format is misremembered.
const boardThermal = "temp_millidegrees: 38299\ntemp_celsius: 38.299\nraw: 2059\nsensor: starfive,jh7110-temp\n"

// The same file when the sensor cannot be believed. The kernel writes the
// word "unreadable" where the number goes, which is exactly the case a
// naive parser turns into 0 °C.
const unreadableThermal = "temp_millidegrees: unreadable\nraw: 0\nsensor: not bound\n"

func read(t *testing.T, src metrics.Source) ([]metrics.Sample, error) {
	t.Helper()
	return src.Read()
}

func TestThermalReadsTheBoardsOwnFormat(t *testing.T) {
	samples, err := read(t, Thermal(files(PathThermal, boardThermal), PathThermal))
	if err != nil {
		t.Fatalf("Read: %v", err)
	}
	if len(samples) != 1 || samples[0].Key != proto.KeyTempCelsius {
		t.Fatalf("samples = %+v", samples)
	}
	// The millidegree line is the authoritative one: 38299 → 38.299 °C.
	if samples[0].Value != 38.299 {
		t.Fatalf("value = %v, want 38.299", samples[0].Value)
	}
	if !strings.Contains(samples[0].Note, "starfive,jh7110-temp") {
		t.Fatalf("the sensor was not reported: %q", samples[0].Note)
	}
}

func TestThermalRefusesAnUnreadableSensor(t *testing.T) {
	_, err := read(t, Thermal(files(PathThermal, unreadableThermal), PathThermal))
	if !errors.Is(err, ErrUnreadable) {
		t.Fatalf("err = %v, want ErrUnreadable", err)
	}
	// The raw value and the sensor's words are what separate a wrong
	// formula from a wrong sensor, so they must be in the reason.
	if !strings.Contains(err.Error(), "not bound") {
		t.Fatalf("the sensor's own words were dropped: %v", err)
	}
}

func TestThermalOnAKernelWithoutIt(t *testing.T) {
	src := Thermal(&fakeFiles{content: map[string]string{}}, PathThermal)
	_, err := src.Read()
	if err == nil || !strings.Contains(err.Error(), PathThermal) {
		t.Fatalf("err = %v, want one naming the missing file", err)
	}
	// It still declares its metrics, which is what makes the console report
	// them as unavailable rather than silently omit them. Three now: the
	// reading and the two extremes the kernel tracks between reads.
	if len(src.Provides()) != 3 {
		t.Fatalf("a source with no file stopped declaring its metrics: %+v", src.Provides())
	}
}

func TestThermalRefusalsOnMalformedFiles(t *testing.T) {
	cases := []struct {
		name, content string
		want          error
	}{
		{"no millidegree line", "temp_celsius: 38.2\nsensor: x\n", ErrNoField},
		{"a value that is not a number", "temp_millidegrees: hot\n", ErrNotANumber},
		{"empty", "", ErrNoField},
		{"not key-value at all", "38299\n", ErrNoField},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			_, err := read(t, Thermal(files(PathThermal, c.content), PathThermal))
			if !errors.Is(err, c.want) {
				t.Fatalf("err = %v, want %v", err, c.want)
			}
		})
	}
}

// A real /proc/meminfo, trimmed to the fields that are read.
const linuxMeminfo = `MemTotal:       16318656 kB
MemFree:          812345 kB
MemAvailable:    8159328 kB
Buffers:          123456 kB
`

func TestMemoryReadsLinuxsFormat(t *testing.T) {
	samples, err := read(t, Memory(files(PathMeminfo, linuxMeminfo), PathMeminfo))
	if err != nil {
		t.Fatalf("Read: %v", err)
	}
	have := map[string]float64{}
	for _, s := range samples {
		have[s.Key] = s.Value
	}
	if have[proto.KeyMemTotalBytes] != 16318656*1024 {
		t.Fatalf("total = %v", have[proto.KeyMemTotalBytes])
	}
	// Used is total minus *available*, not minus free: the caches a kernel
	// would give back are not in use.
	if have[proto.KeyMemUsedBytes] != (16318656-8159328)*1024 {
		t.Fatalf("used = %v", have[proto.KeyMemUsedBytes])
	}
	if have[proto.KeyMemUsedPercent] != 50 {
		t.Fatalf("percent = %v, want 50", have[proto.KeyMemUsedPercent])
	}
}

func TestMemoryFallsBackToFreeOnASimplerKernel(t *testing.T) {
	simple := "MemTotal: 1024 kB\nMemFree: 256 kB\n"
	samples, err := read(t, Memory(files(PathMeminfo, simple), PathMeminfo))
	if err != nil {
		t.Fatalf("Read: %v", err)
	}
	for _, s := range samples {
		if s.Key == proto.KeyMemUsedBytes && s.Value != 768*1024 {
			t.Fatalf("used = %v, want 768 KiB", s.Value)
		}
	}
}

func TestMemoryRefusals(t *testing.T) {
	cases := []struct {
		name, content string
		want          error
	}{
		{"no total", "MemFree: 256 kB\n", ErrNoField},
		{"no free or available", "MemTotal: 1024 kB\n", ErrNoField},
		{"a total that is not a number", "MemTotal: plenty kB\nMemFree: 1 kB\n", ErrNotANumber},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			_, err := read(t, Memory(files(PathMeminfo, c.content), PathMeminfo))
			if !errors.Is(err, c.want) {
				t.Fatalf("err = %v, want %v", err, c.want)
			}
		})
	}
}

func TestMemoryOfATotalOfZeroHasNoPercentage(t *testing.T) {
	samples, err := read(t, Memory(files(PathMeminfo, "MemTotal: 0 kB\nMemFree: 0 kB\n"), PathMeminfo))
	if err != nil {
		t.Fatalf("Read: %v", err)
	}
	for _, s := range samples {
		if s.Key == proto.KeyMemUsedPercent {
			t.Fatalf("a machine reporting no memory was given a percentage: %+v", s)
		}
	}
}

// Two /proc/stat readings, the second with 100 ticks of work and 100 of
// idling on top of the first.
const (
	statFirst  = "cpu  100 0 100 800 0 0 0 0 0 0\ncpu0 50 0 50 400 0 0 0 0 0 0\n"
	statSecond = "cpu  150 0 150 900 0 0 0 0 0 0\ncpu0 75 0 75 450 0 0 0 0 0 0\n"
)

func TestCPUsFirstReadingIsABaselineAndSaysSo(t *testing.T) {
	src := CPU(files(PathStat, statFirst), PathStat)
	_, err := src.Read()
	if !errors.Is(err, ErrBaseline) {
		t.Fatalf("err = %v, want ErrBaseline", err)
	}
	// Not an idle machine: an invented 0 % is the one number a management
	// console must never report.
	if samples, _ := src.Read(); len(samples) != 0 {
		t.Fatalf("the first reading produced a value: %+v", samples)
	}
}

func TestCPUReportsTheBusyShareBetweenTwoReadings(t *testing.T) {
	fs := files(PathStat, statFirst)
	src := CPU(fs, PathStat)
	if _, err := src.Read(); !errors.Is(err, ErrBaseline) {
		t.Fatalf("the first read: %v", err)
	}
	fs.content[PathStat] = statSecond
	samples, err := src.Read()
	if err != nil {
		t.Fatalf("the second read: %v", err)
	}
	if len(samples) != 1 || samples[0].Key != proto.KeyCPUBusyPercent {
		t.Fatalf("samples = %+v", samples)
	}
	// 100 ticks of work out of 200 elapsed.
	if samples[0].Value != 50 {
		t.Fatalf("busy = %v, want 50", samples[0].Value)
	}
}

func TestCPUReportsNoProgressRatherThanAnIdleMachine(t *testing.T) {
	src := CPU(files(PathStat, statFirst), PathStat)
	_, _ = src.Read()
	if _, err := src.Read(); !errors.Is(err, ErrNoProgress) {
		t.Fatalf("err = %v, want ErrNoProgress", err)
	}
}

func TestCPURefusals(t *testing.T) {
	cases := []struct {
		name, content string
		want          error
	}{
		{"no aggregate line", "cpu0 1 2 3 4 0 0 0\nintr 1\n", ErrNoCPULine},
		{"too few numbers", "cpu 1 2 3\n", ErrNoCPULine},
		{"a value that is not a number", "cpu 1 2 3 four 0\n", ErrNotANumber},
		{"empty", "", ErrNoCPULine},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			_, err := read(t, CPU(files(PathStat, c.content), PathStat))
			if !errors.Is(err, c.want) {
				t.Fatalf("err = %v, want %v", err, c.want)
			}
		})
	}
}

func TestCPUOnAKernelWithoutProcStat(t *testing.T) {
	src := CPU(&fakeFiles{content: map[string]string{}}, PathStat)
	_, err := src.Read()
	if err == nil || !strings.Contains(err.Error(), PathStat) {
		t.Fatalf("err = %v, want one naming the missing file", err)
	}
}

// Every source names the file it reads, so the console can say where a
// number came from — or which file is missing.
func TestEverySourceNamesItsFile(t *testing.T) {
	fs := &fakeFiles{content: map[string]string{}}
	for _, src := range []metrics.Source{
		Thermal(fs, PathThermal), Memory(fs, PathMeminfo), CPU(fs, PathStat),
	} {
		if !strings.HasPrefix(src.Name(), "/proc/") {
			t.Fatalf("a source is called %q", src.Name())
		}
		for _, d := range src.Provides() {
			if d.Key == "" || d.Label == "" || d.Unit == "" || d.Scope == "" {
				t.Fatalf("%s declares an incomplete metric: %+v", src.Name(), d)
			}
		}
	}
}

// OSFiles is the one thing here that touches the real filesystem; this is
// the only test that does, and it reads a file every machine has.
func TestOSFilesReadsARealFile(t *testing.T) {
	if _, err := OSFiles().ReadFile("/proc/self/cmdline"); err != nil {
		t.Skipf("no readable /proc on this machine: %v", err)
	}
	if _, err := OSFiles().ReadFile("/proc/definitely-not-a-file"); err == nil {
		t.Fatal("a missing file was read without error")
	}
}

func BenchmarkThermalRead(b *testing.B) {
	src := Thermal(files(PathThermal, boardThermal), PathThermal)
	for b.Loop() {
		_, _ = src.Read()
	}
}

func BenchmarkMemoryRead(b *testing.B) {
	src := Memory(files(PathMeminfo, linuxMeminfo), PathMeminfo)
	for b.Loop() {
		_, _ = src.Read()
	}
}

func BenchmarkCPURead(b *testing.B) {
	src := CPU(files(PathStat, statFirst), PathStat)
	for b.Loop() {
		_, _ = src.Read()
	}
}

// The peak is the number a radiator is judged on, and it is the kernel's to
// track: the die moves faster than anything sampling it from outside, so a
// reader that polls sees neither the spike nor the recovery. These two cases
// are the whole contract — collect the range when the kernel offers it, and
// offer nothing rather than a plausible substitute when it does not.
func TestThermalCollectsTheKernelsRange(t *testing.T) {
	src := Thermal(&fakeFiles{content: map[string]string{PathThermal: "temp_millidegrees: 38299\n" +
		"sensor: starfive,jh7110-temp\nlowest_millidegrees: 36954\n" +
		"highest_millidegrees: 41500\nreadings: 1841\n"}}, PathThermal)
	got := map[string]float64{}
	notes := map[string]string{}
	samples, err := src.Read()
	if err != nil {
		t.Fatalf("Read: %v", err)
	}
	for _, s := range samples {
		got[s.Key] = s.Value
		notes[s.Key] = s.Note
	}
	if got[proto.KeyTempPeakCelsius] != 41.5 {
		t.Fatalf("peak = %v, want 41.5", got[proto.KeyTempPeakCelsius])
	}
	if got[proto.KeyTempLowCelsius] != 36.954 {
		t.Fatalf("lowest = %v, want 36.954", got[proto.KeyTempLowCelsius])
	}
	// The reading count travels with it: a range over four samples is not a
	// range, and the note is what lets a reader tell.
	if !strings.Contains(notes[proto.KeyTempPeakCelsius], "1841") {
		t.Fatalf("the peak's note does not say how many readings: %q", notes[proto.KeyTempPeakCelsius])
	}
}

// A kernel that tracks no range must not be given one. Reporting the current
// reading as the peak would be a number nobody measured, and it would look
// right — the worst combination.
func TestThermalInventsNoPeak(t *testing.T) {
	src := Thermal(&fakeFiles{content: map[string]string{
		PathThermal: "temp_millidegrees: 38299\nsensor: starfive,jh7110-temp\n"}}, PathThermal)
	samples, err := src.Read()
	if err != nil {
		t.Fatalf("Read: %v", err)
	}
	for _, s := range samples {
		if s.Key != proto.KeyTempCelsius {
			t.Fatalf("a kernel with no range yielded %s = %v", s.Key, s.Value)
		}
	}
}
