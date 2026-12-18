package deptree

import (
	"encoding/json"
	"fmt"
	"maps"
	"path"
	"sort"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// Tree evaluates and caches dependencies.
type Tree struct {
	Layout Layout
	Files  Files
	Eval   Evaluator
}

// Load is every named service as a service file for internal/graph, its
// Depend filled from depend(). A script whose depend fails is reported and
// left out; the rest load. The cache is rewritten when anything changed.
func (t Tree) Load(names []string) (Result, []error) {
	old := t.readCache()
	fresh := cache{Version: cacheVersion, Entries: map[string]entry{}}
	out := Result{Files: map[string]*service.File{}, Keywords: map[string][]string{}}
	var errs []error
	for _, name := range sortedCopy(names) {
		e, err := t.entryFor(name, old)
		if err != nil {
			errs = append(errs, err)
			continue
		}
		fresh.Entries[name], out.Files[name] = e, fileOf(name, e.Deps)
		if kw := e.Deps["keyword"]; len(kw) > 0 {
			out.Keywords[name] = kw
		}
	}
	if !sameEntries(old, fresh) {
		if err := t.writeCache(fresh); err != nil {
			errs = append(errs, err)
		}
	}
	return out, errs
}

// entryFor is a service's cached entry when its files have not changed,
// otherwise a new evaluation.
func (t Tree) entryFor(name string, old cache) (entry, error) {
	if !openrc.ValidName(name) {
		return entry{}, fmt.Errorf("%s: %w", name, openrc.ErrBadName)
	}
	stamps := t.stamps(name)
	if e, ok := old.Entries[name]; ok && maps.Equal(e.Stamps, stamps) {
		return e, nil
	}
	deps, err := t.Eval.Depend(path.Join(t.Layout.InitD, name))
	if err != nil {
		return entry{}, err
	}
	return entry{Stamps: stamps, Deps: deps}, nil
}

// stamps are the modification times a service's depend() may depend on.
func (t Tree) stamps(name string) map[string]int64 {
	svc, _ := openrc.ParseService(name)
	files := []string{path.Join(t.Layout.InitD, name), path.Join(t.Layout.ConfD, svc.Base),
		path.Join(t.Layout.ConfD, name), t.Layout.Conf}
	out := map[string]int64{}
	for _, f := range files {
		out[f] = t.Files.MTime(f)
	}
	return out
}

// readCache reads the cache; a missing, unreadable or old one is empty.
func (t Tree) readCache() cache {
	c := cache{Entries: map[string]entry{}}
	data, err := t.Files.ReadFile(t.Layout.Cache)
	if err != nil || json.Unmarshal(data, &c) != nil || c.Version != cacheVersion || c.Entries == nil {
		return cache{Entries: map[string]entry{}}
	}
	return c
}

// writeCache stores the cache.
func (t Tree) writeCache(c cache) error {
	data, err := json.Marshal(c)
	if err != nil {
		return err
	}
	return t.Files.WriteFile(t.Layout.Cache, data)
}

// fileOf is the service file internal/graph orders.
func fileOf(name string, d openrc.Deps) *service.File {
	svc, _ := openrc.ParseService(name)
	return &service.File{Name: name, Instance: svc.Instance, Command: []string{"/sbin/openrc-run"},
		Depend: service.Depend{Need: d["need"], Use: d["use"], Want: d["want"], After: d["after"],
			Before: d["before"], Provide: d["provide"]}}
}

// sameEntries reports whether two caches hold the same services and stamps.
func sameEntries(a, b cache) bool {
	if len(a.Entries) != len(b.Entries) {
		return false
	}
	for name, e := range b.Entries {
		if o, ok := a.Entries[name]; !ok || !maps.Equal(o.Stamps, e.Stamps) {
			return false
		}
	}
	return true
}

// sortedCopy is names sorted, for a reproducible evaluation order.
func sortedCopy(names []string) []string {
	out := append([]string(nil), names...)
	sort.Strings(out)
	return out
}
