// Package procsource reads metrics out of /proc.
//
// It is written for a kernel where most of /proc does not exist. The
// VisionFive 2's from-scratch kernel has /proc/thermal and, at the time of
// writing, neither /proc/meminfo nor /proc/stat — so the memory and CPU
// readers here are **not** dead code and **not** aspirational: they are the
// honest answer to "what would the console show if the kernel had them",
// they are exercised on this workstation where the files are real, and on
// the board they report precisely which file is missing. ROADMAP.md §2
// lists what the kernel has to grow for them to start answering.
//
// The adapter knows both the core's Source port and the wire's metric keys
// — the outer ring is allowed to know both, and the keys are the one thing
// the console and the daemon must spell identically.
package procsource

import (
	"fmt"
	"os"

	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// osFiles is the real filesystem.
type osFiles struct{}

// ReadFile reads a whole file.
func (osFiles) ReadFile(path string) ([]byte, error) { return os.ReadFile(path) }

// ReadDir is a directory's entry names.
func (osFiles) ReadDir(path string) ([]string, error) {
	entries, err := os.ReadDir(path)
	if err != nil {
		return nil, err
	}
	names := make([]string, 0, len(entries))
	for _, e := range entries {
		names = append(names, e.Name())
	}
	return names, nil
}

// OSFiles is the real filesystem as the Files port.
func OSFiles() Files { return osFiles{} }

// OSTree is the real filesystem as the Tree port.
func OSTree() Tree { return osFiles{} }

// Thermal reads the die temperature from a file of `key: value` lines —
// the format the board's /proc/thermal uses, which is also how Linux's own
// thermal zone reads once its single number is given a name.
func Thermal(files Files, path string) metrics.Source {
	return &thermalSource{files: files, path: path}
}

// Name is the file this source reads, so the console can say where a
// number came from.
func (s *thermalSource) Name() string { return s.path }

// Provides is the one metric this source is responsible for.
func (s *thermalSource) Provides() []metrics.Descriptor {
	return []metrics.Descriptor{
		{
			Key:   proto.KeyTempCelsius,
			Label: "Die temperature",
			Unit:  metrics.UnitCelsius,
			Scope: metrics.ScopeSystem,
		},
		{
			Key:   proto.KeyTempPeakCelsius,
			Label: "Die temperature, peak",
			Unit:  metrics.UnitCelsius,
			Scope: metrics.ScopeSystem,
		},
		{
			Key:   proto.KeyTempLowCelsius,
			Label: "Die temperature, lowest",
			Unit:  metrics.UnitCelsius,
			Scope: metrics.ScopeSystem,
		},
	}
}

// Read answers the temperature in degrees, converted from the
// millidegrees line — which is the authoritative one, the celsius line
// being the same number formatted for a person.
//
// A sensor that says "unreadable" is a failure with a reason, not a zero:
// the raw conversion and the sensor's own words go into the note, because
// those are what separate a wrong formula from a wrong sensor.
func (s *thermalSource) Read() ([]metrics.Sample, error) {
	text, err := s.files.ReadFile(s.path)
	if err != nil {
		return nil, err
	}
	fields := keyValues(string(text))
	raw, ok := fields[fieldMillidegrees]
	if !ok {
		return nil, fmt.Errorf("%w: %s", ErrNoField, fieldMillidegrees)
	}
	if raw == unreadable {
		return nil, fmt.Errorf("%w (raw %s, sensor %s)", ErrUnreadable, fields[fieldRaw], fields[fieldSensor])
	}
	milli, err := number(raw)
	if err != nil {
		return nil, err
	}
	out := []metrics.Sample{{
		Key:   proto.KeyTempCelsius,
		Value: milli / 1000,
		Note:  "sensor " + fields[fieldSensor],
	}}
	return append(out, extremes(fields)...), nil
}

// extremes is the peak and the floor, when the kernel tracks them.
//
// The reading count goes in the note because a range drawn from a handful of
// samples is not a range: it says whether the kernel's periodic sampling was
// actually running, which a plausible-looking pair of numbers would not.
// A kernel without these fields yields nothing here rather than an invented
// peak equal to the current reading.
func extremes(fields map[string]string) []metrics.Sample {
	note := ""
	if n, ok := fields[fieldReadings]; ok {
		note = "over " + n + " kernel readings"
	}
	out := make([]metrics.Sample, 0, 2)
	for key, field := range map[string]string{
		proto.KeyTempPeakCelsius: fieldHighest,
		proto.KeyTempLowCelsius:  fieldLowest,
	} {
		raw, ok := fields[field]
		if !ok || raw == unreadable {
			continue
		}
		milli, err := number(raw)
		if err != nil {
			continue
		}
		out = append(out, metrics.Sample{Key: key, Value: milli / 1000, Note: note})
	}
	return out
}

// Memory reads the system's memory from a /proc/meminfo-shaped file.
func Memory(files Files, path string) metrics.Source {
	return &memorySource{files: files, path: path}
}

// Name is the file this source reads.
func (s *memorySource) Name() string { return s.path }

// Provides is the three memory metrics, all of them the machine's own —
// the daemon's heap is a different question and a different source.
func (s *memorySource) Provides() []metrics.Descriptor {
	return []metrics.Descriptor{
		{Key: proto.KeyMemTotalBytes, Label: "Memory installed", Unit: metrics.UnitBytes, Scope: metrics.ScopeSystem},
		{Key: proto.KeyMemUsedBytes, Label: "Memory in use", Unit: metrics.UnitBytes, Scope: metrics.ScopeSystem},
		{Key: proto.KeyMemUsedPercent, Label: "Memory in use", Unit: metrics.UnitPercent, Scope: metrics.ScopeSystem},
	}
}

// Read answers what the file says about memory.
//
// "In use" is total minus *available*, not total minus free: a kernel's
// free figure excludes the caches it would give back under pressure, so
// reading it as used reports a machine as nearly full whenever it has been
// doing any work. MemFree is the fallback for a kernel too simple to
// compute availability — the board's will be, when it grows this file.
func (s *memorySource) Read() ([]metrics.Sample, error) {
	text, err := s.files.ReadFile(s.path)
	if err != nil {
		return nil, err
	}
	fields := keyValues(string(text))
	total, err := kilobytes(fields, fieldMemTotal)
	if err != nil {
		return nil, err
	}
	free, err := spare(fields)
	if err != nil {
		return nil, err
	}
	return memorySamples(total, total-free), nil
}

// spare is how much memory the kernel says is there to be had: what it
// calls available, or — on a kernel that does not compute that — what it
// calls free.
func spare(fields map[string]string) (float64, error) {
	if _, ok := fields[fieldMemAvailable]; ok {
		return kilobytes(fields, fieldMemAvailable)
	}
	return kilobytes(fields, fieldMemFree)
}

// memorySamples is the three memory numbers, with the percentage left out
// when it has no answer: a machine reporting no memory at all is a missing
// measurement rather than a full or an empty one.
func memorySamples(total, used float64) []metrics.Sample {
	out := []metrics.Sample{
		{Key: proto.KeyMemTotalBytes, Value: total},
		{Key: proto.KeyMemUsedBytes, Value: used},
	}
	if percent, ok := metrics.Percent(used, total); ok {
		out = append(out, metrics.Sample{Key: proto.KeyMemUsedPercent, Value: percent})
	}
	return out
}

// CPU reads how busy the processors are from a /proc/stat-shaped file.
func CPU(files Files, path string) metrics.Source {
	return &cpuSource{files: files, path: path}
}

// Name is the file this source reads.
func (s *cpuSource) Name() string { return s.path }

// Provides is the busy percentage. The processor *count* is not here: this
// file does not carry it, and a source must only declare what it can
// answer for.
func (s *cpuSource) Provides() []metrics.Descriptor {
	return []metrics.Descriptor{{
		Key:   proto.KeyCPUBusyPercent,
		Label: "Processors busy",
		Unit:  metrics.UnitPercent,
		Scope: metrics.ScopeSystem,
	}}
}

// Read answers how much of the time since the previous reading went to
// work rather than to idling.
//
// The first call has no previous reading and says so (ErrBaseline) rather
// than reporting an idle machine — the one number a management console
// must never invent is the one that says there is nothing to worry about.
func (s *cpuSource) Read() ([]metrics.Sample, error) {
	text, err := s.files.ReadFile(s.path)
	if err != nil {
		return nil, err
	}
	now, err := parseCPUTimes(string(text))
	if err != nil {
		return nil, err
	}
	return s.against(now)
}

// against compares a reading with the one before it and keeps it for the
// next comparison.
func (s *cpuSource) against(now cpuTimes) ([]metrics.Sample, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	prev, had := s.prev, s.have
	s.prev, s.have = now, true
	if !had {
		return nil, ErrBaseline
	}
	percent, ok := metrics.Percent(now.busy-prev.busy, now.total-prev.total)
	if !ok {
		return nil, ErrNoProgress
	}
	return []metrics.Sample{{Key: proto.KeyCPUBusyPercent, Value: percent, Note: "since the previous reading"}}, nil
}
