package stats

// Snapshot is everything the page shows, taken at one moment.
type Snapshot struct {
	Host      string  `json:"host"`
	Kernel    string  `json:"kernel"`
	UptimeSec float64 `json:"uptime_sec"`
	Load      string  `json:"load"`
	CPUs      []CPU   `json:"cpus"`
	Memory    Memory  `json:"memory"`
	// TempC is the die temperature in degrees Celsius to one decimal, from
	// /proc/thermal's millidegrees line; null when the file is absent or
	// carries no number.
	TempC     *float64  `json:"temp_c"`
	Mounts    []Mount   `json:"mounts"`
	Processes []Process `json:"processes"`
	Switches  uint64    `json:"switches"`
}

// CPU is one hart's share of busy time since the previous snapshot.
type CPU struct {
	Name    string  `json:"name"`
	BusyPct float64 `json:"busy_pct"`
}

// Memory is from /proc/meminfo, in kibibytes.
type Memory struct {
	TotalKB uint64 `json:"total_kb"`
	FreeKB  uint64 `json:"free_kb"`
	// AvailableKB is FreeKB and what of the cache nobody uses.
	AvailableKB uint64 `json:"available_kb"`
	// CachedKB is what the filesystem's cache holds of files' contents.
	CachedKB uint64 `json:"cached_kb"`
	// DirtyKB is what is changed in memory and not yet written to a disk.
	DirtyKB uint64 `json:"dirty_kb"`
}

// Mount is one line of /proc/mounts.
type Mount struct {
	Source string `json:"source"`
	At     string `json:"at"`
	Type   string `json:"type"`
}

// Process is one /proc/ps/by-pid/<pid> directory, a value per file.
type Process struct {
	PID         string `json:"pid"`
	PPID        string `json:"ppid"`
	UID         string `json:"uid"`
	Name        string `json:"name"`
	State       string `json:"state"`
	MemoryBytes string `json:"memory_bytes"`
	AliveSec    string `json:"alive_sec"`
	Niceness    string `json:"niceness"`
	FDs         string `json:"fds"`
	// CPUNs is the process's user-mode time in nanoseconds (minikern does
	// not charge kernel time per process); empty on a kernel without it.
	CPUNs string `json:"cpu_ns"`
}

// Load is /proc/loadavg: the 1, 5 and 15 minute averages and the runnable
// and total thread counts.
type Load struct {
	One, Five, Fifteen float64
	Running, Total     int
}
