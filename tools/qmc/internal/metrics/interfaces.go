package metrics

// Source is one named place a measurement can come from: a file under
// /proc, the Go runtime, later a sysfs node or a sensor bus.
//
// The split between Provides and Read is the whole design. A source
// *declares* what it is responsible for before it is asked, so when it
// cannot answer — the file does not exist on this kernel, the sensor says
// "unreadable" — the collector still knows which metrics are missing and
// can report them as unavailable with the reason. A source that only
// returned what it had would make an absent file indistinguishable from a
// metric nobody ever implemented.
type Source interface {
	// Name is what the metric's Source field will say: "/proc/thermal",
	// "go runtime". It names a place, so a reader can tell a measurement
	// from an inference.
	Name() string
	// Provides is every metric this source is responsible for, with its
	// label, unit and scope. It must not change between calls.
	Provides() []Descriptor
	// Read is this moment's values. A source may answer with fewer samples
	// than it provides — a first reading that has no baseline yet — and
	// each missing one is reported unavailable rather than zero.
	Read() ([]Sample, error)
}

// Clock is how long the daemon has been running. It is an interface
// because the board has no real-time clock, so this is the only honest
// time the daemon has, and a test must not have to wait for it to pass.
type Clock interface {
	UptimeNanos() int64
}

// Collector gathers every source into one snapshot. The controller depends
// on this and never on the sources themselves.
type Collector interface {
	Collect() Snapshot
}

// ProcessLister is where the process table comes from. It is a port of its
// own rather than a Source because a table is not a set of named numbers:
// it is a list whose length is the board's, not the source's.
type ProcessLister interface {
	// Name is the place the table is read from, for the note that says why
	// there is none.
	Name() string
	// Processes is this moment's table, or the reason there is none.
	Processes() ([]Process, error)
}
