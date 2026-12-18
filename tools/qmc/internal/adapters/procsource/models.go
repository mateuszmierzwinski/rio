package procsource

import "sync"

// The default paths. They are arguments to the constructors rather than
// constants in the readers so that a test — and a future sysfs variant —
// can point a source somewhere else.
const (
	PathThermal = "/proc/thermal"
	PathMeminfo = "/proc/meminfo"
	PathStat    = "/proc/stat"
	// PathProcesses is minikern's per-process directory tree: one
	// directory per live pid, one value per file inside it.
	PathProcesses = "/proc/ps/by-pid"
)

// processSource reads the board's process table.
type processSource struct {
	tree Tree
	dir  string
}

// The files of one /proc/ps/by-pid/<pid>/ directory this source reads,
// as minikern's procfiles.c names them.
const (
	filePID    = "pid"
	filePPID   = "ppid"
	fileName   = "name"
	fileState  = "state"
	fileMemory = "memory_bytes"
	fileAlive  = "time_alive"
	fileFDs    = "fds_opened"
)

// maxProcesses bounds the table: the board runs a few dozen programs, and
// a snapshot must stay far below proto.MaxBody whatever the kernel lists.
const maxProcesses = 1024

// maxName bounds a process name, which is text from the kernel shown on a
// person's terminal.
const maxName = 64

// thermalSource reads the die temperature. On the board this is the one
// metric that comes from real hardware.
type thermalSource struct {
	files Files
	path  string
}

// memorySource reads the system's memory figures.
type memorySource struct {
	files Files
	path  string
}

// cpuSource reads the processors' busy time.
//
// mu protects prev and have: a busy percentage is the difference between
// two readings, so this source is the one with state, and the daemon's
// shutdown path can ask for a snapshot while a connection is being served.
type cpuSource struct {
	files Files
	path  string

	mu   sync.Mutex
	prev cpuTimes
	have bool
}

// cpuTimes is one /proc/stat reading: how much time went to work, and how
// much in total. Both are in the file's own clock ticks, which cancel when
// the two readings are subtracted — so the tick's length never has to be
// known.
type cpuTimes struct {
	busy  float64
	total float64
}

// The field names these readers look for, as the files spell them.
const (
	fieldMillidegrees = "temp_millidegrees"
	fieldSensor       = "sensor"
	fieldRaw          = "raw"
	// The extremes the kernel tracks between reads. A poller sees neither
	// the spike nor the recovery — the die moves faster than anything
	// sampling it from outside — so the kernel keeps the range and this
	// collects it. Absent on a kernel that does not track them, which is
	// why the peak is reported as unavailable rather than as the current
	// reading.
	fieldHighest      = "highest_millidegrees"
	fieldLowest       = "lowest_millidegrees"
	fieldReadings     = "readings"
	fieldMemTotal     = "MemTotal"
	fieldMemAvailable = "MemAvailable"
	fieldMemFree      = "MemFree"
)

// unreadable is what the board's kernel writes where the millidegrees go
// when the sensor cannot be believed. It is a value, not a number, and
// reading it as one would report a temperature of zero.
const unreadable = "unreadable"
