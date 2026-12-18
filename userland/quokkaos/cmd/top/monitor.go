package main

import (
	"io"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

// monitor draws top's screen every opts.delay until q, the end of input or
// opts.iterations screens.
type monitor struct {
	src    sampler
	fs     files
	term   terminal
	out    io.Writer
	opts   options
	now    func() time.Time
	prev   map[string]uint64 // cpu_ns per pid at the last screen
	prevAt time.Time
}

// newMonitor wires a monitor; now is the clock (time.Now outside tests).
func newMonitor(src sampler, fs files, term terminal, out io.Writer, opts options, now func() time.Time) *monitor {
	return &monitor{src: src, fs: fs, term: term, out: out, opts: opts, now: now, prev: map[string]uint64{}}
}

// Run draws screens until it is told to stop.
func (m *monitor) Run() {
	keys := m.term.Keys()
	for drawn := 1; ; drawn++ {
		m.draw()
		if m.opts.iterations > 0 && drawn >= m.opts.iterations {
			return
		}
		if !m.wait(keys) {
			return
		}
	}
}

// wait sleeps one delay; false when q was typed. The end of input does not
// stop top (ssh -n, a closed pipe), so keys is dropped once it closes.
func (m *monitor) wait(keys <-chan byte) bool {
	timer := time.NewTimer(m.opts.delay)
	defer timer.Stop()
	for {
		select {
		case <-timer.C:
			return true
		case k, open := <-keys:
			if !open {
				keys = nil
				continue
			}
			if k == 'q' || k == 'Q' {
				return false
			}
		}
	}
}

// draw takes a reading and writes one screen.
func (m *monitor) draw() {
	snap, at := m.src.Take(), m.now()
	sc := screen{header: headerLines(snap, at), rows: m.rowsOf(snap.Processes, at)}
	_, _ = io.WriteString(m.out, render(sc, m.term.Rows(), !m.opts.batch))
}

// rowsOf turns the processes into sorted rows and remembers their times.
func (m *monitor) rowsOf(procs []stats.Process, at time.Time) []row {
	names := map[string]string{}
	if passwd, err := m.fs.ReadFile("/etc/passwd"); err == nil {
		names = userNames(string(passwd))
	}
	elapsed := at.Sub(m.prevAt)
	rows := make([]row, 0, len(procs))
	next := make(map[string]uint64, len(procs))
	for _, p := range procs {
		rows = append(rows, toRow(p, names, m.prev, elapsed))
		next[p.PID] = number(p.CPUNs)
	}
	m.prev, m.prevAt = next, at
	sortRows(rows)
	return rows
}
