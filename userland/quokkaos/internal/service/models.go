// Package service is the on-disk shape of a QuokkaOS service and the rules
// for reading one.
//
// It is the hexagon's innermost data: no filesystem, no process, no socket.
// A caller hands it bytes and a name and gets a validated File back, which
// is what makes every rejection case testable on a host with no board.
package service

import "time"

// RestartPolicy is what to do when a service's process exits.
type RestartPolicy string

// The three policies. A file naming anything else is rejected rather than
// defaulted, because silently never restarting a service the admin meant to
// be restarted is the kind of difference nobody notices until an outage.
const (
	RestartNo        RestartPolicy = "no"
	RestartOnFailure RestartPolicy = "on-failure"
	RestartAlways    RestartPolicy = "always"
)

// Depend is a service's place in the graph.
//
// The four kinds are not interchangeable and the distinction is the whole
// point: Need is the only one whose failure stops this service, Use only
// orders when the other is present, Want starts another service without
// depending on it, and After is ordering alone.
type Depend struct {
	Need    []string
	Use     []string
	Want    []string
	After   []string
	Before  []string
	Provide []string
}

// Ready is how init decides a service is actually up.
//
// **This is the reason a dependent waits.** A PID existing says only that
// execve succeeded; a dependent that starts on a PID races the thing it
// depends on. Exactly one of TCP and File may be set — a file declaring both
// is ambiguous about what "ready" means, and guessing is worse than
// refusing.
type Ready struct {
	TCP     string
	File    string
	Timeout Duration
}

// Restart is the supervision policy.
type Restart struct {
	Policy      RestartPolicy
	Backoff     string
	MaxInWindow string
}

// Stop is how long a service may take to go away before it is killed.
type Stop struct {
	Timeout Duration
}

// File is one parsed /etc/init.d/<name>.toml.
//
// Name and Instance are not in the file: they come from the path, because a
// file that names itself can disagree with where it lives, and then two
// sources of truth have to be reconciled at every use.
type File struct {
	Name     string
	Instance string

	Description string
	Command     []string
	User        string
	Dirs        []string
	Pre         []string
	EnvFile     string
	Env         map[string]string
	Depend      Depend
	Ready       Ready
	Restart     Restart
	Stop        Stop
}

// Duration is a TOML string holding a Go duration, such as "10s".
//
// A named type rather than time.Duration because TOML has no duration and
// the library would otherwise want an integer of unstated units. Spelling it
// as a string keeps "10s" in the file, where an admin can read it.
type Duration struct {
	D time.Duration
}

// UnmarshalText parses the duration, naming what it rejected.
func (d *Duration) UnmarshalText(text []byte) error {
	parsed, err := time.ParseDuration(string(text))
	if err != nil {
		return &BadValueError{Key: "duration", Value: string(text), Why: "not a duration like \"10s\""}
	}
	if parsed < 0 {
		return &BadValueError{Key: "duration", Value: string(text), Why: "negative"}
	}
	d.D = parsed
	return nil
}

// Dir is one entry of the dirs list: a path, and optionally a mode and an
// owner to give it.
type Dir struct {
	Path  string
	Mode  uint32
	Owner string
	// HasMode and HasOwner distinguish "not asked for" from "asked for
	// zero", which matters because mode 0 is a legal mode and umask is not
	// available to fall back on.
	HasMode  bool
	HasOwner bool
}
