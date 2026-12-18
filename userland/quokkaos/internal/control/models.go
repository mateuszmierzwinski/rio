// Package control is the protocol between rc and init.
//
// **A line of JSON each way, over AF_UNIX.** The gap report settled the
// transport: the kernel implements Unix sockets, stream and datagram, so
// there is no fallback to design. The framing is one line because that is
// the framing that cannot get out of step — a length prefix miscounted by
// one desynchronises a stream for ever, and this channel carries a shutdown
// command.
//
// The socket lives at /run/quokka/init.sock. rc is the only client, init the
// only server, and the pair ship together, so there is no version
// negotiation: a mismatched pair is a packaging error, not a case to handle.
package control

// Request is what rc asks for.
type Request struct {
	// Op is one of the verbs below.
	Op string `json:"op"`
	// Name is the service it concerns, empty for list.
	Name string `json:"name,omitempty"`
}

// The verbs. enable, disable, mask and unmask are deliberately absent: they
// only edit symlinks and must work with init not running, so rc performs
// them itself rather than asking.
const (
	OpStart   = "start"
	OpStop    = "stop"
	OpRestart = "restart"
	OpStatus  = "status"
	OpList    = "list"
	// OpRunlevel asks init to change runlevel (Name is the level:
	// default, boot, … or shutdown, reboot, poweroff). Script mode only.
	OpRunlevel = "runlevel"
)

// Status is one service as init sees it.
type Status struct {
	Name     string `json:"name"`
	Runlevel string `json:"runlevel,omitempty"`
	State    string `json:"state"`
	PID      int    `json:"pid,omitempty"`
	Ready    bool   `json:"ready"`
	Restarts int    `json:"restarts"`
	LastExit int    `json:"last_exit"`
	// Detail carries why a service is not running — a cycle, a masked
	// dependency, a crash loop. It is the field that turns "failed" into
	// something an operator can act on.
	Detail string `json:"detail,omitempty"`
}

// Response is what init answers.
//
// Error is a string rather than a code because every one of them is meant
// for a person to read, and an error a person cannot act on is not worth
// transmitting.
type Response struct {
	Error    string   `json:"error,omitempty"`
	Services []Status `json:"services,omitempty"`
}

// SocketPath is where init listens.
const SocketPath = "/run/quokka/init.sock"
