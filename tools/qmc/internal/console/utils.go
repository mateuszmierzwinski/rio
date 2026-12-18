package console

import (
	"fmt"
	"math"
	"strconv"
	"strings"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// The pure transforms: how long to wait, how to read a number, how to
// group a snapshot. None of them touches a terminal or a clock of its own,
// which is why each is tested on its own and benchmarked.

// groups are the sections the console draws, in order, each claiming the
// metric keys it shows. The daemon's order is deliberately not used: it is
// the order sources happened to be wired in, and what an operator wants is
// the machine's figures first and the daemon's own last.
var groups = []group{
	{Title: "Processors", Keys: []string{proto.KeyCPUCount, proto.KeyCPUBusyPercent}},
	{Title: "Memory", Keys: []string{proto.KeyMemTotalBytes, proto.KeyMemUsedBytes, proto.KeyMemUsedPercent}},
	{Title: "Temperature", Keys: []string{proto.KeyTempCelsius}},
	{Title: "The daemon itself", Keys: []string{proto.KeyDaemonHeapBytes, proto.KeyDaemonSysBytes, proto.KeyDaemonRoutines}},
}

// Sections is a snapshot's metrics in the order and grouping the console
// draws them.
//
// Anything the console has never heard of is collected at the end rather
// than dropped, so a daemon newer than the console still shows everything
// it sends — the metric list is a list, and that is the point of it.
func Sections(snap proto.Snapshot) []Section {
	out := make([]Section, 0, len(groups)+1)
	claimed := make(map[string]bool, len(snap.Metrics))
	for _, g := range groups {
		s := Section{Title: g.Title}
		for _, key := range g.Keys {
			m, ok := snap.Find(key)
			if !ok {
				continue
			}
			s.Metrics, claimed[key] = append(s.Metrics, m), true
		}
		if len(s.Metrics) > 0 {
			out = append(out, s)
		}
	}
	return withRest(out, snap, claimed)
}

// withRest adds the metrics no group claimed, under one heading.
func withRest(out []Section, snap proto.Snapshot, claimed map[string]bool) []Section {
	rest := Section{Title: "Other"}
	for _, m := range snap.Metrics {
		if !claimed[m.Key] {
			rest.Metrics = append(rest.Metrics, m)
		}
	}
	if len(rest.Metrics) > 0 {
		out = append(out, rest)
	}
	return out
}

// Backoff is how long to wait before the nth consecutive attempt: the
// first wait, doubled for each failure, never longer than the cap.
//
// It grows because a board that has been off for ten minutes is probably
// still off, and it is capped because a board that has been off for an
// hour may come back at any moment and nobody should have to restart the
// console to notice.
func Backoff(fails int, r Retry) time.Duration {
	first, longest := r.First, r.Max
	if first <= 0 {
		first = time.Second
	}
	if longest < first {
		longest = first
	}
	wait := first
	for range max(fails-1, 0) {
		wait *= 2
		if wait >= longest {
			return longest
		}
	}
	return wait
}

// seconds is a duration as whole seconds of text — the general form the
// two phrasings below are built on. A positive duration never reads as
// zero: "in 0s" would say the console is waiting for nothing.
func seconds(d time.Duration, zero string) string {
	if d <= 0 {
		return zero
	}
	rounded := d.Round(time.Second)
	if rounded == 0 {
		rounded = time.Second
	}
	return rounded.String()
}

// Short is how long until something happens.
func Short(d time.Duration) string { return seconds(d, "now") }

// Age is how long ago a reading arrived, by the console's own clock —
// never by the board's, which has none.
func Age(now, at time.Time) string {
	if now.Sub(at) < time.Second {
		return "just now"
	}
	return seconds(now.Sub(at), "just now") + " ago"
}

// FormatValue is a metric's value as it is shown. An unavailable metric
// reads "n/a" and never a number: the zero in an unavailable metric is
// padding, not a measurement.
func FormatValue(m proto.Metric) string {
	if !m.Available {
		return "n/a"
	}
	switch m.Unit {
	case proto.UnitPercent:
		return strconv.FormatFloat(m.Value, 'f', 1, 64) + " %"
	case proto.UnitBytes:
		return HumanBytes(m.Value)
	case proto.UnitCelsius:
		return strconv.FormatFloat(m.Value, 'f', 1, 64) + " °C"
	case proto.UnitCount:
		return strconv.FormatFloat(m.Value, 'f', -1, 64)
	}
	return strconv.FormatFloat(m.Value, 'f', -1, 64) + " " + m.Unit
}

// byteUnits are the binary multiples, which is what a kernel's figures
// are in.
var byteUnits = []string{"B", "KiB", "MiB", "GiB", "TiB", "PiB"}

// HumanBytes is a byte count as a person reads it.
func HumanBytes(v float64) string {
	if v < 0 || math.IsNaN(v) {
		return "n/a"
	}
	unit := 0
	for v >= 1024 && unit < len(byteUnits)-1 {
		v, unit = v/1024, unit+1
	}
	if unit == 0 {
		return strconv.FormatFloat(v, 'f', 0, 64) + " B"
	}
	return strconv.FormatFloat(v, 'f', 1, 64) + " " + byteUnits[unit]
}

// Bar is a percentage as a gauge of a given width, brackets included. A
// width too small for a gauge draws none rather than a misleading stub.
func Bar(width int, percent float64) string {
	if width < 4 || math.IsNaN(percent) {
		return ""
	}
	inner := width - 2
	filled := int(math.Round(min(max(percent, 0), 100) / 100 * float64(inner)))
	return "[" + strings.Repeat("█", filled) + strings.Repeat("░", inner-filled) + "]"
}

// ClipHead is a text cut to a width keeping its *beginning*.
//
// termkit's ui.Clip keeps the end, which is right for a file path — the
// end is what tells two files apart — and wrong for a sentence whose first
// word is the one that matters. The outage line begins "UNREACHABLE", and
// clipping from the front hid exactly that word on a narrow terminal.
func ClipHead(text string, width int) string {
	runes := []rune(text)
	if len(runes) <= width {
		return text
	}
	if width < 2 {
		return string(runes[:max(width, 0)])
	}
	return string(runes[:width-1]) + "…"
}

// maxMessage bounds a message shown on one line. A board's error can be a
// paragraph (a Go URL error quotes the whole request), and the status line
// is one row.
const maxMessage = 160

// oneLine is a message fit to be shown on one line: newlines folded, tabs
// gone, and cut to a length. Control bytes cannot reach the terminal from
// here — termkit draws them as spaces — but a message that wrapped the
// screen would still be unreadable.
func oneLine(text string) string {
	text = strings.TrimSpace(text)
	text = strings.ReplaceAll(text, "\n", "; ")
	text = strings.ReplaceAll(text, "\t", " ")
	if len(text) <= maxMessage {
		return text
	}
	return text[:maxMessage] + "…"
}

// nameWidth is how much of a process name the table shows; minikern's
// names are a program's base name and fit easily.
const nameWidth = 16

// processColumns is the general row of the process table: every cell
// already text, laid out in fixed columns so the header and the rows line
// up. ProcessHeader and ProcessLine are the facades over it (Rule 5.2).
func processColumns(pid, ppid, name, state, memory, alive, fds string) string {
	return fmt.Sprintf("%7s %7s  %-*s %-5s %10s %10s %5s",
		pid, ppid, nameWidth, ClipHead(name, nameWidth), state, memory, alive, fds)
}

// ProcessHeader is the process table's heading row.
func ProcessHeader() string {
	return processColumns("PID", "PPID", "NAME", "STATE", "MEMORY", "ALIVE", "FDS")
}

// ProcessLine is one process as a row of the table.
func ProcessLine(p proto.Process) string {
	return processColumns(
		strconv.FormatUint(p.PID, 10), strconv.FormatUint(p.PPID, 10), p.Name, p.State,
		HumanBytes(float64(p.MemoryBytes)), Alive(p.AliveSec), strconv.FormatUint(p.FDs, 10))
}

// Alive is how long a process has existed, from whole seconds.
func Alive(sec uint64) string {
	return (time.Duration(min(sec, maxAliveSec)) * time.Second).String()
}

// maxAliveSec keeps a nonsense alive time from overflowing a Duration.
const maxAliveSec = uint64(1 << 33)

// ProcessesTitle is the process section's heading, with the count when
// there is a table.
func ProcessesTitle(snap proto.Snapshot) string {
	if snap.Processes == nil {
		return "Processes"
	}
	return "Processes (" + strconv.Itoa(len(snap.Processes)) + ")"
}

// ProcessesAbsence is why a snapshot has no process table, or "" when it
// has one. A daemon that tried and failed says why; one that predates the
// table sends nothing, which is not the same as a board with no processes.
func ProcessesAbsence(snap proto.Snapshot) string {
	switch {
	case snap.ProcessesNote != "":
		return "unavailable (" + snap.ProcessesNote + ")"
	case snap.Processes == nil:
		return "not reported by this daemon"
	case len(snap.Processes) == 0:
		return "the board lists no processes"
	}
	return ""
}
