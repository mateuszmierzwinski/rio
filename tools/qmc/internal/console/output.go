package console

import (
	"fmt"
	"io"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// Where text meant for a person is built: the plain-text report and the
// About box. The drawing code asks for strings; it does not compose them.

// Report writes a snapshot as plain text, for `qmc -once` and for anything
// that wants a board's state without a terminal — a script, a log, a test.
//
// It shows the same thing the window does, including the unavailable
// metrics and their reasons: a report that silently omitted them would let
// a reader conclude a board has no temperature sensor when it has one that
// cannot be read.
func Report(w io.Writer, addr string, snap proto.Snapshot) error {
	if _, err := fmt.Fprintf(w, "%s\nBoard: %s   daemon up %s\n", addr, boardOf(snap), Short(uptimeOf(snap))); err != nil {
		return err
	}
	for _, sec := range Sections(snap) {
		if _, err := fmt.Fprintf(w, "\n%s\n", sec.Title); err != nil {
			return err
		}
		if err := reportRows(w, sec.Metrics); err != nil {
			return err
		}
	}
	return reportProcesses(w, snap)
}

// reportProcesses writes the process table, or why there is none.
func reportProcesses(w io.Writer, snap proto.Snapshot) error {
	if _, err := fmt.Fprintf(w, "\n%s\n", ProcessesTitle(snap)); err != nil {
		return err
	}
	if why := ProcessesAbsence(snap); why != "" {
		_, err := fmt.Fprintf(w, "  %s\n", why)
		return err
	}
	lines := append([]string{ProcessHeader()}, processLines(snap.Processes)...)
	for _, line := range lines {
		if _, err := fmt.Fprintf(w, "%s\n", line); err != nil {
			return err
		}
	}
	return nil
}

// processLines is every process as a row of the table.
func processLines(list []proto.Process) []string {
	out := make([]string, 0, len(list))
	for _, p := range list {
		out = append(out, ProcessLine(p))
	}
	return out
}

// reportRows writes one section's metrics, aligned in columns.
func reportRows(w io.Writer, rows []proto.Metric) error {
	for _, m := range rows {
		if _, err := fmt.Fprintf(w, "  %-26s %-14s %s\n", m.Label, FormatValue(m), tailText(m)); err != nil {
			return err
		}
	}
	return nil
}

// boardOf is what a snapshot calls its machine, or a dash.
func boardOf(snap proto.Snapshot) string {
	if snap.Board == "" {
		return "—"
	}
	return snap.Board
}

// uptimeOf is a snapshot's daemon uptime as a duration. It is the
// daemon's, not the machine's: the board has no real-time clock and the
// kernel does not yet report its own uptime (ROADMAP.md §2).
func uptimeOf(snap proto.Snapshot) time.Duration {
	return time.Duration(snap.UptimeNS)
}

// aboutLines is the About box.
//
// It names the missing authentication on purpose. The hole is in the
// ROADMAP and the README, and neither is in front of the person who is
// actually using the thing — so the program says it too, where it cannot
// be missed.
func aboutLines(a *app) []string {
	return []string{
		a.deps.Brand + " " + a.deps.Version + " — the Quokka Management Console",
		"A console for a VisionFive 2 running minikern.",
		"",
		"Watching " + a.address,
		"Reading every " + Short(a.deps.Interval) + "; when the board is away it",
		"retries, backing off to " + Short(a.deps.Retry.Max) + " and never giving up.",
		"",
		"This link is NOT authenticated and NOT encrypted.",
		"Anyone who can reach the board can read its state.",
		"See ROADMAP.md §1 before using it off a lab network.",
	}
}
