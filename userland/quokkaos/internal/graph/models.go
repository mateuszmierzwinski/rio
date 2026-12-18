// Package graph turns a set of service files into a start order.
//
// It is pure: no filesystem, no processes. A caller hands it files and the
// set of masked names and gets back levels to start in parallel, or a
// refusal naming a cycle. That is what makes the ordering rules — which are
// the easiest thing in an init system to get subtly wrong — testable without
// a board.
package graph

import "mattmierzwinski.com/rio/userland/quokkaos/internal/service"

// Kind is why one service must precede another.
//
// The kinds differ in exactly one respect that matters to starting: whether
// the dependent fails when the prerequisite does. Keeping them distinct to
// the end means a failure can say which relationship it broke.
type Kind int

const (
	// Need is hard: started first, and its failure blocks the dependent.
	Need Kind = iota
	// Use is soft: ordering only, and only if the other is present at all.
	Use
	// Want pulls another service in without depending on it.
	Want
	// After is ordering alone, with no implication of presence.
	After
)

// String names the kind as the service file spells it, so a message can
// quote the admin's own vocabulary back at them.
func (k Kind) String() string {
	switch k {
	case Need:
		return "need"
	case Use:
		return "use"
	case Want:
		return "want"
	default:
		return "after"
	}
}

// Edge is one ordering constraint: On must be ready before From starts.
type Edge struct {
	From string
	On   string
	Kind Kind
}

// Graph is a resolved set of services and the order they start in.
type Graph struct {
	files   map[string]*service.File
	masked  map[string]bool
	edges   []Edge
	refused map[string]error
	start   map[string]bool // enabled, plus what they need or want
}

// Files is every service the graph knows, by name.
func (g *Graph) Files() map[string]*service.File { return g.files }

// Refused is the services that will not be started and why — a member of a
// cycle, something that depends on one, or something whose hard dependency
// is masked or absent.
//
// **Refusing is per service, not per boot.** A cycle between two services is
// a reason not to start those two, and no reason at all to leave the rest of
// the machine down; that distinction is the difference between a diagnosable
// boot and an unusable one.
func (g *Graph) Refused() map[string]error { return g.refused }
