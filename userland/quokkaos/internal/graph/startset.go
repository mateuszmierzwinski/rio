package graph

// pullsIn is whether an edge of this kind brings its target into the boot.
//
// `need` and `want` start the other service; `use` and `after` only order
// against it if something else started it. That is the whole difference
// between the hard/pulling kinds and the ordering-only ones.
func pullsIn(k Kind) bool { return k == Need || k == Want }

// startSet is the services a boot starts: the enabled ones, and everything
// they need or want, transitively.
//
// **A service in init.d that no runlevel enables is not started.** init used
// to start every file it found and ignore the runlevel entirely — `rc
// disable` removed the link and the service came back at the next boot
// (seen on the board 2026-12-14). A masked name is never in the set, even
// when something needs it; refuseMasked has already refused that dependent.
func (g *Graph) startSet(wanted []string, provides map[string]string) map[string]bool {
	set := map[string]bool{}
	queue := make([]string, 0, len(wanted))
	for _, name := range wanted {
		queue = append(queue, provides[name])
	}
	for len(queue) > 0 {
		name := queue[0]
		queue = queue[1:]
		if name == "" || set[name] || g.masked[name] || g.files[name] == nil {
			continue
		}
		set[name] = true
		queue = append(queue, g.pulledBy(name)...)
	}
	return set
}

// pulledBy is every service the given one needs or wants.
func (g *Graph) pulledBy(name string) []string {
	var out []string
	for _, e := range g.edges {
		if e.From == name && pullsIn(e.Kind) {
			out = append(out, e.On)
		}
	}
	return out
}
