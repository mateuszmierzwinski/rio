// Package ready decides when a service is actually up.
//
// **This is why a dependent waits at all.** A PID existing says only that
// execve succeeded; a service that binds a port does so some time after
// that, and a dependent started on the PID races it. The whole value of the
// dependency graph rests on this package telling the truth.
package ready

import (
	"errors"
	"net"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// Prober is the two ways of asking, as a port so the waiting logic is
// testable without a socket or a disk.
type Prober interface {
	// DialTCP reports whether something is accepting on addr.
	DialTCP(addr string) bool
	// FileExists reports whether a path is there.
	FileExists(path string) bool
}

// Kind is which check a service asked for.
type Kind int

const (
	// None means the service declared no check.
	None Kind = iota
	// TCP means something must accept on an address.
	TCP
	// File means a path must appear.
	File
)

// Check is a parsed readiness declaration.
type Check struct {
	Kind    Kind
	Target  string
	Timeout time.Duration
}

// DefaultTimeout is how long a check waits when the file does not say.
//
// Ten seconds: long enough for a Go program to bind a port on a 1.5 GHz
// RISC-V core, short enough that a boot does not appear to hang.
const DefaultTimeout = 10 * time.Second

// Of reads a service file's readiness declaration.
//
// A service with no check is ready as soon as it has a PID, which is
// honest rather than convenient: it is all this can know about a service
// that declined to say.
func Of(f *service.File) Check {
	c := Check{Timeout: DefaultTimeout}
	if f.Ready.Timeout.D > 0 {
		c.Timeout = f.Ready.Timeout.D
	}
	switch {
	case f.Ready.TCP != "":
		c.Kind, c.Target = TCP, f.Ready.TCP
	case f.Ready.File != "":
		c.Kind, c.Target = File, f.Ready.File
	}
	return c
}

// ErrTimedOut is a check that never passed.
//
// Distinguished from a service that died because the two want opposite
// responses: a dead service is restarted per its policy, where one that is
// running but never became ready is a configuration problem — usually a
// readiness address that does not match what the service binds.
var ErrTimedOut = errors.New("the readiness check did not pass in time")

// Wait blocks until the check passes, the timeout expires, or alive() says
// the process is gone.
//
// **alive is why this is not just a loop with a deadline.** A service that
// exits immediately — a missing binary, a bad argument — would otherwise
// hold its dependents for the whole timeout before anything noticed, and the
// log would blame the readiness check for a failure that happened in the
// first millisecond.
func Wait(p Prober, c Check, alive func() bool, now func() time.Time, sleep func(time.Duration)) error {
	if c.Kind == None {
		return nil
	}
	deadline := now().Add(c.Timeout)
	for {
		if c.passes(p) {
			return nil
		}
		if !alive() {
			return errors.New("the service exited before it became ready")
		}
		if now().After(deadline) {
			return ErrTimedOut
		}
		sleep(50 * time.Millisecond)
	}
}

// passes asks the one question this check is about.
func (c Check) passes(p Prober) bool {
	switch c.Kind {
	case TCP:
		return p.DialTCP(c.Target)
	case File:
		return p.FileExists(c.Target)
	default:
		return true
	}
}

// NetProber is the real prober.
type NetProber struct {
	// Exists is the filesystem check, injected so the adapter stays free of
	// a direct os dependency — init's own filesystem access is one place.
	Exists func(string) bool
}

// DialTCP tries one connection with a short timeout.
//
// Short because this is a poll: a long dial timeout would make each attempt
// slower than the interval between them and the deadline would be overshot
// by however long the dial took.
func (n NetProber) DialTCP(addr string) bool {
	conn, err := net.DialTimeout("tcp", normalise(addr), time.Second)
	if err != nil {
		return false
	}
	_ = conn.Close()
	return true
}

// FileExists defers to the injected check.
func (n NetProber) FileExists(path string) bool {
	if n.Exists == nil {
		return false
	}
	return n.Exists(path)
}

// normalise turns ":80" into something dialable.
//
// A service file says `tcp = ":80"` because that is what it passes to its
// own listener, and dialing a bare port means nothing — so the loopback
// address is supplied. **Loopback rather than the wildcard**: a readiness
// check is asking "can this machine reach the service", and a check that
// dialled an external address would pass or fail on the network's state.
func normalise(addr string) string {
	if len(addr) > 0 && addr[0] == ':' {
		return "127.0.0.1" + addr
	}
	return addr
}
