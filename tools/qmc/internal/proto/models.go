package proto

// The wire shapes. Every one of them carries the API version as its first
// field so that a reader can refuse a stranger before trusting the rest —
// see proto.go for why that is the version of the *protocol* and never the
// version of the build.

// Snapshot is one reading of a board: what was asked for, and for each
// metric either a value or the reason there is none.
type Snapshot struct {
	API int `json:"api"`
	// Board is what the daemon calls the machine it runs on. It is a label
	// for a person, never an identifier anything keys on.
	Board string `json:"board"`
	// UptimeNS is how long the *daemon* has been running, in nanoseconds.
	// It is deliberately not a wall-clock time: the VisionFive 2 has no
	// real-time clock, so a timestamp from the board would be seconds since
	// boot wearing the clothes of a date. The console stamps arrival with
	// its own clock instead.
	UptimeNS int64    `json:"uptime_ns"`
	Metrics  []Metric `json:"metrics"`
	// Processes is the board's process table. It was added within API v1
	// and is additive: a console that predates it ignores the field, and a
	// daemon that predates it sends none, which a console reads as "this
	// daemon does not report processes" rather than as an empty board.
	Processes []Process `json:"processes,omitempty"`
	// ProcessesNote is why there is no table when the daemon tried to read
	// one and could not — the same honesty rule as a metric's Note.
	ProcessesNote string `json:"processes_note,omitempty"`
}

// Process is one row of the board's process table, as the kernel's
// /proc/ps/by-pid/<pid>/ files report it.
type Process struct {
	PID         uint64 `json:"pid"`
	PPID        uint64 `json:"ppid"`
	Name        string `json:"name"`
	State       string `json:"state"`
	MemoryBytes uint64 `json:"memory_bytes"`
	AliveSec    uint64 `json:"alive_sec"`
	FDs         uint64 `json:"fds"`
}

// Metric is one measurement, or one honest absence.
//
// Available is the field that matters. A management console that shows 0 %
// because a file is missing is worse than one that shows "no source", so a
// metric with no value says so and says why in Note, rather than carrying a
// zero that reads like a measurement.
type Metric struct {
	Key   string `json:"key"`
	Label string `json:"label"`
	Unit  string `json:"unit"`
	// Scope says whose number this is: the machine's, or the daemon's own.
	// Go's runtime can report the daemon's heap and nothing about the
	// system's memory, and conflating the two would be a lie by labelling.
	Scope string `json:"scope"`
	// Source names where the number came from — "/proc/thermal", "go
	// runtime" — so a reader can tell a measurement from an inference.
	Source    string  `json:"source"`
	Available bool    `json:"available"`
	Value     float64 `json:"value"`
	// Note is why there is no value, or what is worth knowing about the one
	// there is (which sensor answered, what the baseline is).
	Note string `json:"note,omitempty"`
}

// Health is the answer to "is the daemon up", with nothing in it that an
// unauthenticated caller should not have. It carries no build version: see
// proto.go.
type Health struct {
	API      int   `json:"api"`
	OK       bool  `json:"ok"`
	UptimeNS int64 `json:"uptime_ns"`
}

// Fault is a refusal. The message never echoes what the caller sent: a
// server that quotes a request target back has turned its own log and the
// client's screen into a place an attacker can write.
type Fault struct {
	API   int    `json:"api"`
	Error string `json:"error"`
}

// The units a metric may carry. They are the console's instruction for how
// to draw a number, which is why they are a closed set rather than free
// text.
const (
	UnitPercent = "percent"
	UnitBytes   = "bytes"
	UnitCelsius = "celsius"
	UnitCount   = "count"
)

// The scopes. ScopeDaemon is the honesty valve: anything measured through
// the daemon's own runtime is the daemon's, not the machine's.
const (
	ScopeSystem = "system"
	ScopeDaemon = "daemon"
)

// The metric keys this version defines. They are constants because the
// console groups and draws by key: a typo in one would silently produce a
// row nothing renders.
const (
	KeyCPUCount        = "cpu.count"
	KeyCPUBusyPercent  = "cpu.busy_percent"
	KeyMemTotalBytes   = "mem.total_bytes"
	KeyMemUsedBytes    = "mem.used_bytes"
	KeyMemUsedPercent  = "mem.used_percent"
	KeyTempCelsius     = "temp.celsius"
	KeyTempPeakCelsius = "temp.peak_celsius"
	KeyTempLowCelsius  = "temp.low_celsius"
	KeyDaemonHeapBytes = "daemon.heap_bytes"
	KeyDaemonSysBytes  = "daemon.sys_bytes"
	KeyDaemonRoutines  = "daemon.goroutines"
)

// Find is the metric with a key, and whether the snapshot has one. A
// console asking for a key the daemon does not send must get "no" rather
// than a zero metric.
func (s Snapshot) Find(key string) (Metric, bool) {
	for _, m := range s.Metrics {
		if m.Key == key {
			return m, true
		}
	}
	return Metric{}, false
}
