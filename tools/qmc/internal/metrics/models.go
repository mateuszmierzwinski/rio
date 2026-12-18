package metrics

// Descriptor is what a source says about a metric before it is asked for a
// value: its key, how to label it, what the number means, and whose number
// it is.
type Descriptor struct {
	Key   string
	Label string
	Unit  string
	Scope string
}

// Sample is one value a source actually has.
type Sample struct {
	Key   string
	Value float64
	// Note is what is worth knowing about this value — which sensor
	// answered, what it was measured against.
	Note string
}

// Reading is a descriptor joined with what came back for it: a value, or
// the reason there is none.
type Reading struct {
	Descriptor
	Source    string
	Available bool
	Value     float64
	Note      string
}

// Snapshot is one pass over every source.
//
// Processes is the board's process table when a ProcessLister was wired
// and answered; ProcessesNote is why there is none when it did not. Both
// are empty when no lister was wired at all.
type Snapshot struct {
	Board         string
	UptimeNS      int64
	Readings      []Reading
	Processes     []Process
	ProcessesNote string
}

// Process is one running (or exited, unreaped) program on the board.
type Process struct {
	PID         uint64
	PPID        uint64
	Name        string
	State       string
	MemoryBytes uint64
	AliveSec    uint64
	FDs         uint64
}

// The scopes, mirroring the wire's. They are defined here as well because
// the core may not import the wire package — a source describes its own
// metric without knowing it will ever be serialised.
const (
	ScopeSystem = "system"
	ScopeDaemon = "daemon"
)

// The units, for the same reason.
const (
	UnitPercent = "percent"
	UnitBytes   = "bytes"
	UnitCelsius = "celsius"
	UnitCount   = "count"
)
