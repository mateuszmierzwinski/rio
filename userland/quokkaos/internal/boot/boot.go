package boot

import (
	"fmt"
	"sort"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/graph"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// Boot is init's view of the services.
type Boot struct {
	mu      sync.Mutex // protects files, records, started
	runner  Runner
	states  openrc.StateStore
	log     func(string, ...any)
	changer LevelChanger
	files   map[string]*service.File
	records map[string]record
	started [][]string // the levels started, in order, for the reverse stop
}

// New is a Boot that runs scripts through runner and reads their states.
func New(runner Runner, states openrc.StateStore, changer LevelChanger, log func(string, ...any)) *Boot {
	return &Boot{runner: runner, states: states, changer: changer, log: log,
		files: map[string]*service.File{}, records: map[string]record{}}
}

// StartGraph starts a runlevel's graph: refused services are recorded with
// their reason, every level waits for the one before it, and a service
// whose `need` did not start is skipped with a reason rather than started
// to fail.
func (b *Boot) StartGraph(g *graph.Graph, level string) {
	b.learn(g, level)
	for _, names := range g.Levels() {
		var wg sync.WaitGroup
		for _, name := range names {
			wg.Add(1)
			go func(name string) {
				defer wg.Done()
				b.startOne(name)
			}(name)
		}
		wg.Wait()
		b.remember(names)
	}
}

// learn records the graph's files (for resolving needs), the services
// this level starts, and its refusals.
func (b *Boot) learn(g *graph.Graph, level string) {
	b.mu.Lock()
	defer b.mu.Unlock()
	for name, f := range g.Files() {
		b.files[name] = f
	}
	for _, names := range g.Levels() {
		for _, name := range names {
			if _, known := b.records[name]; !known {
				b.records[name] = record{level: level}
			}
		}
	}
	for name, why := range g.Refused() {
		b.records[name] = record{level: level, detail: why.Error()}
		b.log("init: %s will not start: %v", name, why)
	}
}

// startOne starts one service unless it already runs or a need is down.
func (b *Boot) startOne(name string) {
	if b.states.StateOf(name) == openrc.Started {
		return
	}
	if down := b.downNeed(name); down != "" {
		b.note(name, fmt.Sprintf("needs %s, which did not start", down))
		return
	}
	if code := b.runner.Run(name, "start"); code != 0 {
		b.note(name, fmt.Sprintf("start failed (status %d)", code))
		b.log("init: %s did not start (status %d)", name, code)
	}
}

// downNeed is the first hard dependency of name that is not started.
func (b *Boot) downNeed(name string) string {
	b.mu.Lock()
	f, files := b.files[name], b.files
	b.mu.Unlock()
	if f == nil {
		return ""
	}
	for _, need := range f.Depend.Need {
		provider := providerOf(files, need)
		if provider != "" && b.states.StateOf(provider) != openrc.Started {
			return provider
		}
	}
	return ""
}

// providerOf is the service that satisfies a name: itself, or the first
// (by name) that provides it; "" when none is known (the graph refused
// that case already).
func providerOf(files map[string]*service.File, need string) string {
	if files[need] != nil {
		return need
	}
	names := make([]string, 0, len(files))
	for name := range files {
		names = append(names, name)
	}
	sort.Strings(names)
	for _, name := range names {
		for _, p := range files[name].Depend.Provide {
			if p == need {
				return name
			}
		}
	}
	return ""
}

// note records why a service is not running.
func (b *Boot) note(name, detail string) {
	b.mu.Lock()
	defer b.mu.Unlock()
	r := b.records[name]
	r.detail = detail
	b.records[name] = r
}

// remember adds a level to the stop order.
func (b *Boot) remember(names []string) {
	b.mu.Lock()
	defer b.mu.Unlock()
	b.started = append(b.started, names)
}

// StopAll stops every started service in the reverse of the order they
// started in, a level at a time, so nothing stops before what depends on it.
func (b *Boot) StopAll() { b.StopExcept(nil) }

// StopExcept is StopAll sparing the services in keep (a runlevel change
// keeps what the new level still wants).
func (b *Boot) StopExcept(keep map[string]bool) {
	b.mu.Lock()
	levels := b.started
	b.started = nil
	b.mu.Unlock()
	var kept [][]string
	for i := len(levels) - 1; i >= 0; i-- {
		b.stopLevel(levels[i], keep)
		kept = append([][]string{filterIn(levels[i], keep)}, kept...)
	}
	b.mu.Lock()
	b.started = append(kept, b.started...)
	b.mu.Unlock()
}

// filterIn is the names that are in keep.
func filterIn(names []string, keep map[string]bool) []string {
	var out []string
	for _, n := range names {
		if keep[n] {
			out = append(out, n)
		}
	}
	return out
}

// stopLevel stops one level's services, except those kept, in parallel.
func (b *Boot) stopLevel(names []string, keep map[string]bool) {
	var wg sync.WaitGroup
	for _, name := range names {
		if keep[name] || b.states.StateOf(name) != openrc.Started {
			continue
		}
		wg.Add(1)
		go func(name string) {
			defer wg.Done()
			if code := b.runner.Run(name, "stop"); code != 0 {
				b.log("init: %s did not stop cleanly (status %d)", name, code)
			}
		}(name)
	}
	wg.Wait()
}

// Statuses is every known service, sorted, for rc-status.
func (b *Boot) Statuses() []control.Status {
	b.mu.Lock()
	defer b.mu.Unlock()
	names := make([]string, 0, len(b.records))
	for name := range b.records {
		names = append(names, name)
	}
	sort.Strings(names)
	out := make([]control.Status, 0, len(names))
	for _, name := range names {
		r := b.records[name]
		st := b.states.StateOf(name)
		out = append(out, control.Status{Name: name, Runlevel: r.level, State: string(st),
			Ready: st == openrc.Started, Detail: r.detail})
	}
	return out
}
