// Package metrics is what qmcd is for, with no knowledge of sockets, of
// HTTP, or of any particular file: it asks every source it was given for
// this moment's values and joins them with what those sources said they
// were responsible for.
//
// The honesty rule lives here. A metric a source declares and cannot
// answer comes back `Available: false` with the reason, never as a zero —
// on the board most of /proc does not exist, and a console reporting 0 %
// CPU because /proc/stat is absent would be worse than one reporting
// nothing at all.
package metrics

// collector is the Collector port's implementation: a board's name, the
// only clock the board has, and the sources, in the order they were given.
type collector struct {
	board   string
	clock   Clock
	sources []Source
}

// New wires a collector over some sources and returns the port, so no
// caller can reach past it at a concrete source.
//
// It refuses an empty set rather than answering empty snapshots: a console
// showing no metrics is indistinguishable from a board that has none, and
// those want opposite reactions from whoever is looking.
func New(board string, clock Clock, sources ...Source) (Collector, error) {
	if len(sources) == 0 {
		return nil, ErrNoSources
	}
	return &collector{board: board, clock: clock, sources: sources}, nil
}

// Collect asks every source once, in order, and returns one snapshot.
//
// A source that fails does not stop the others: its own metrics come back
// unavailable and the rest of the board is still reported. That is the
// behaviour the board needs, where a missing /proc file is the normal case
// rather than an incident.
func (c *collector) Collect() Snapshot {
	snap := Snapshot{Board: c.board, UptimeNS: c.clock.UptimeNanos()}
	for _, src := range c.sources {
		snap.Readings = append(snap.Readings, readSource(src)...)
	}
	return snap
}

// readSource asks one source and returns a reading for each metric it
// declares — the value when it came back, the reason when it did not.
func readSource(src Source) []Reading {
	samples, err := src.Read()
	if err != nil {
		return allUnavailable(src, err.Error())
	}
	return join(src, samples)
}

// processCollector decorates a Collector with the board's process table.
type processCollector struct {
	inner  Collector
	lister ProcessLister
}

// WithProcesses decorates a collector so that every snapshot also carries
// the process table. A lister that fails leaves the table empty and says
// why in ProcessesNote — the metrics are still reported, because a missing
// table on a kernel without /proc/ps is ordinary rather than an incident.
func WithProcesses(inner Collector, lister ProcessLister) Collector {
	return &processCollector{inner: inner, lister: lister}
}

// Collect is the inner snapshot with the process table attached.
func (c *processCollector) Collect() Snapshot {
	snap := c.inner.Collect()
	list, err := c.lister.Processes()
	if err != nil {
		snap.ProcessesNote = c.lister.Name() + ": " + err.Error()
		return snap
	}
	snap.Processes = list
	return snap
}
