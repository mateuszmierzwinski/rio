package graph

// Cycle detection and the spread of a refusal.
//
// **Why a cycle refuses a subgraph rather than the boot.** Two services that
// need each other cannot start, and that says nothing about the other
// forty. An init system that gives up on the whole runlevel because of one
// bad pair leaves a machine with no network and no console to fix it from,
// which is how a configuration mistake becomes a site visit.

// refuseCycles finds every cycle and refuses its members, naming the cycle.
func (g *Graph) refuseCycles() {
	colour := map[string]int{} // 0 unvisited, 1 on the stack, 2 finished
	var stack []string
	for _, name := range sortedNames(g.files) {
		g.walk(name, colour, &stack)
	}
}

// walk is a depth-first search that reports a back edge as a cycle.
//
// The stack is the path from the root, so when an edge reaches a node that is
// still on it, the cycle is the stack from that node onwards — which is what
// lets the error name the services in the order the admin wrote them.
func (g *Graph) walk(name string, colour map[string]int, stack *[]string) {
	if colour[name] == 2 {
		return
	}
	if colour[name] == 1 {
		g.refuseCycleAt(name, *stack)
		return
	}
	colour[name] = 1
	*stack = append(*stack, name)
	for _, on := range g.prerequisitesOf(name) {
		g.walk(on, colour, stack)
	}
	*stack = (*stack)[:len(*stack)-1]
	colour[name] = 2
}

// refuseCycleAt records the cycle closing on `at` against every member.
//
// Every member, not just the one the search happened to re-enter: all of
// them are equally unable to start, and refusing one would leave the others
// waiting for it with a less useful message.
func (g *Graph) refuseCycleAt(at string, stack []string) {
	from := 0
	for i, name := range stack {
		if name == at {
			from = i
			break
		}
	}
	names := append(append([]string{}, stack[from:]...), at)
	for _, name := range stack[from:] {
		g.note(name, &CycleError{Names: names})
	}
}

// prerequisitesOf is the services one service waits for, sorted so the
// search — and therefore the reported cycle — is the same on every boot.
func (g *Graph) prerequisitesOf(name string) []string {
	var out []string
	seen := map[string]bool{}
	for _, e := range g.edges {
		if e.From == name && e.On != name && !seen[e.On] {
			seen[e.On] = true
			out = append(out, e.On)
		}
	}
	sortStrings(out)
	return out
}

// propagateRefusals spreads a refusal to everything that hard-needs it.
//
// **Only along `need`.** A service that merely `use`s a refused one can
// still start — that is the difference between the two kinds, and collapsing
// it here would quietly make every soft dependency hard.
//
// Iterated to a fixed point because a chain is as long as the configuration
// makes it: C needs B needs A, and A being masked must reach C.
func (g *Graph) propagateRefusals() {
	for changed := true; changed; {
		changed = false
		for _, name := range sortedNames(g.files) {
			if _, already := g.refused[name]; !already && g.refuseIfANeedIsRefused(name) {
				changed = true
			}
		}
	}
}

// refuseIfANeedIsRefused refuses `name` when something it hard-needs is
// refused, naming that dependency; true when it did.
func (g *Graph) refuseIfANeedIsRefused(name string) bool {
	for _, e := range g.edges {
		if e.From != name || e.Kind != Need {
			continue
		}
		if because, bad := g.refused[e.On]; bad {
			g.note(name, &BlockedError{Service: name, On: e.On, Because: because})
			return true
		}
	}
	return false
}
