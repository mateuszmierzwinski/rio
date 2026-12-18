package graph

import (
	"sort"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// Build resolves provide names, applies the mask and finds what cannot start.
//
// `wanted` is the set enabled in the runlevel being started. A hard `need`
// pulls a service in whether or not it is enabled, which is why this takes
// both: enablement decides what is asked for, dependencies decide what that
// requires.
func Build(files map[string]*service.File, masked map[string]bool, wanted []string) *Graph {
	g := &Graph{files: files, masked: masked, refused: map[string]error{}}
	provides := resolveProvides(files)
	for _, name := range sortedNames(files) {
		g.addEdges(files[name], provides)
	}
	g.refuseMasked(provides)
	g.refuseCycles()
	g.propagateRefusals()
	g.start = g.startSet(wanted, provides)
	return g
}

// resolveProvides maps every virtual name to the service providing it.
//
// A service always provides its own name, so `need = ["httpd"]` and
// `need = ["net"]` are looked up the same way and nothing has to know which
// kind of name it is holding. Where two services provide one name the
// lexicographically first wins — arbitrary, but *stable*, which is what
// stops a boot order from depending on map iteration.
func resolveProvides(files map[string]*service.File) map[string]string {
	provides := make(map[string]string, len(files))
	for _, name := range sortedNames(files) {
		provides[name] = name
	}
	for _, name := range sortedNames(files) {
		for _, virtual := range files[name].Depend.Provide {
			if existing, taken := provides[virtual]; !taken || name < existing {
				if _, isReal := files[virtual]; !isReal {
					provides[virtual] = name
				}
			}
		}
	}
	return provides
}

// addEdges records one service's constraints, resolving each through provide.
func (g *Graph) addEdges(f *service.File, provides map[string]string) {
	for _, on := range f.Depend.Need {
		g.edges = append(g.edges, Edge{From: f.Name, On: provides[on], Kind: Need})
	}
	for _, kind := range []struct {
		names []string
		k     Kind
	}{{f.Depend.Use, Use}, {f.Depend.Want, Want}, {f.Depend.After, After}} {
		for _, on := range kind.names {
			// **Soft kinds order only against something present.** A `use`
			// of an absent service is not a problem to report; it is the
			// case the kind exists for.
			if target, ok := provides[on]; ok {
				g.edges = append(g.edges, Edge{From: f.Name, On: target, Kind: kind.k})
			}
		}
	}
	g.addBefore(f, provides)
}

// addBefore turns `before` into the same edges read the other way round.
//
// Stored inverted rather than kept as its own kind: "A before B" and "B
// after A" are one constraint, and keeping two representations of it would
// mean every traversal had to remember both.
func (g *Graph) addBefore(f *service.File, provides map[string]string) {
	for _, on := range f.Depend.Before {
		if target, ok := provides[on]; ok {
			g.edges = append(g.edges, Edge{From: target, On: f.Name, Kind: After})
		}
	}
}

// refuseMasked refuses every service with a hard need on a masked or absent
// name. Soft kinds are left alone: a `use` of a masked service is simply a
// constraint against something that will not be there.
func (g *Graph) refuseMasked(provides map[string]string) {
	for _, name := range sortedNames(g.files) {
		for _, on := range g.files[name].Depend.Need {
			target, known := provides[on]
			switch {
			case g.masked[on] || (known && g.masked[target]):
				g.note(name, &MaskedError{Service: name, On: on})
			case !known:
				g.note(name, &UnknownError{Service: name, On: on})
			}
		}
	}
}

// note records the first reason a service was refused.
//
// First rather than last so the message is stable: a service with two bad
// dependencies would otherwise report whichever was examined last.
func (g *Graph) note(name string, err error) {
	if _, already := g.refused[name]; !already {
		g.refused[name] = err
	}
}

// Levels is the start order: each level may start in parallel, and a level
// starts only once every service in the ones before it is ready.
//
// Only the start set is levelled (enabled, plus what that needs or wants).
// Refused services are not in any level, and neither is anything that
// depends on one — those are in Refused with a reason.
func (g *Graph) Levels() [][]string {
	remaining := map[string]bool{}
	for name := range g.files {
		if _, bad := g.refused[name]; !bad && g.start[name] {
			remaining[name] = true
		}
	}
	var levels [][]string
	for len(remaining) > 0 {
		ready := g.readyIn(remaining)
		if len(ready) == 0 {
			break // only cycles left, and those are already refused
		}
		levels = append(levels, ready)
		for _, name := range ready {
			delete(remaining, name)
		}
	}
	return levels
}

// readyIn is every remaining service with no remaining prerequisite, sorted
// so that a level's membership is reproducible.
func (g *Graph) readyIn(remaining map[string]bool) []string {
	var ready []string
	for name := range remaining {
		if !g.hasPrerequisiteIn(name, remaining) {
			ready = append(ready, name)
		}
	}
	sort.Strings(ready)
	return ready
}

func (g *Graph) hasPrerequisiteIn(name string, remaining map[string]bool) bool {
	for _, e := range g.edges {
		if e.From == name && e.On != name && remaining[e.On] {
			return true
		}
	}
	return false
}

func sortStrings(s []string) { sort.Strings(s) }

func sortedNames(files map[string]*service.File) []string {
	names := make([]string, 0, len(files))
	for name := range files {
		names = append(names, name)
	}
	sort.Strings(names)
	return names
}
