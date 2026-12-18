// Package sharestest is a shares.Directory for tests: shares are
// directories (usually t.TempDir()) with a per-user permission, served by
// the real localfs Tree, over every protocol.
package sharestest

import (
	"context"
	"sort"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// share is one test share.
type share struct {
	dir   string
	perms map[string]fsys.Perm
}

// Directory is the fake.
type Directory struct {
	mu     sync.Mutex // protects shares
	shares map[string]share
	boot   string
}

// New is an empty Directory.
func New() *Directory { return &Directory{shares: map[string]share{}} }

// Add makes name a share of dir with perms per user.
func (d *Directory) Add(name, dir string, perms map[string]fsys.Perm) {
	d.mu.Lock()
	defer d.mu.Unlock()
	d.shares[name] = share{dir: dir, perms: perms}
}

// SetBoot chooses the boot share.
func (d *Directory) SetBoot(name string) {
	d.mu.Lock()
	defer d.mu.Unlock()
	d.boot = name
}

// Shares lists the caller's shares.
func (d *Directory) Shares(_ context.Context, who auth.Principal, _ shares.Protocol) ([]shares.View, error) {
	d.mu.Lock()
	defer d.mu.Unlock()
	out := []shares.View{}
	for n, s := range d.shares {
		if p := s.perms[who.User]; p > fsys.PermNone {
			out = append(out, shares.View{Name: n, Perm: p})
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out, nil
}

// Open is one share's Tree for the caller.
func (d *Directory) Open(_ context.Context, who auth.Principal, _ shares.Protocol, name string) (fsys.Tree, error) {
	d.mu.Lock()
	s, ok := d.shares[name]
	d.mu.Unlock()
	if !ok || s.perms[who.User] == fsys.PermNone {
		return nil, shares.ErrNoShare
	}
	return localfs.New(s.dir, s.perms[who.User])
}

// Boot is the boot share, read-only.
func (d *Directory) Boot(context.Context) (fsys.Tree, error) {
	d.mu.Lock()
	s, ok := d.shares[d.boot]
	d.mu.Unlock()
	if !ok {
		return nil, shares.ErrNoShare
	}
	return localfs.New(s.dir, fsys.PermRead)
}
