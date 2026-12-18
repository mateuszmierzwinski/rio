package sharecfg

import (
	"context"
	"sort"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// directory is shares.Directory over the configuration and the mounts. It
// reads the configuration on every call, so a change in the panel applies
// to the next request of every protocol.
type directory struct {
	repo   config.Repository
	mounts Mounts
	trees  TreeFactory
}

// NewDirectory is the shares.Directory the protocols use.
func NewDirectory(repo config.Repository, mounts Mounts, trees TreeFactory) shares.Directory {
	return &directory{repo: repo, mounts: mounts, trees: trees}
}

func (d *directory) Shares(ctx context.Context, who auth.Principal, proto shares.Protocol) ([]shares.View, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	doc := d.repo.Snapshot()
	out := []shares.View{}
	if !ProtocolOn(&doc, proto) {
		return out, nil
	}
	for _, sh := range doc.Shares {
		if _, perm, ok := d.resolve(sh, who, proto); ok {
			out = append(out, shares.View{Name: sh.Name, Perm: perm})
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out, nil
}

// resolve is a share's directory and the caller's effective permission
// there, when the share is offered over proto, granted to the caller, and
// on a mounted drive.
func (d *directory) resolve(sh config.Share, who auth.Principal, proto shares.Protocol) (string, fsys.Perm, bool) {
	if !config.HasProtocol(sh, proto) || who.User == "" {
		return "", fsys.PermNone, false
	}
	perm := config.PermOf(sh.Grants[who.User])
	if perm == fsys.PermNone {
		return "", fsys.PermNone, false
	}
	mount, ro, ok := d.mounts.MountPoint(sh.Drive)
	if !ok {
		return "", fsys.PermNone, false
	}
	return JoinDir(mount, sh.Path), CapPerm(perm, ro), true
}

func (d *directory) Open(ctx context.Context, who auth.Principal, proto shares.Protocol, name string) (fsys.Tree, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	doc := d.repo.Snapshot()
	i := config.FindShare(&doc, name)
	if i < 0 || !ProtocolOn(&doc, proto) {
		return nil, shares.ErrNoShare
	}
	dir, perm, ok := d.resolve(doc.Shares[i], who, proto)
	if !ok {
		return nil, shares.ErrNoShare
	}
	return d.tree(dir, perm)
}

// tree is the confined Tree over dir; a directory that has gone missing is
// ErrNoShare like everything else a caller may not use.
func (d *directory) tree(dir string, perm fsys.Perm) (fsys.Tree, error) {
	t, err := d.trees.New(dir, perm)
	if err != nil {
		return nil, shares.ErrNoShare
	}
	return t, nil
}

func (d *directory) Boot(ctx context.Context) (fsys.Tree, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	doc := d.repo.Snapshot()
	i := config.FindShare(&doc, doc.BootShare)
	if doc.BootShare == "" || i < 0 || !ProtocolOn(&doc, shares.TFTP) || !config.HasProtocol(doc.Shares[i], shares.TFTP) {
		return nil, shares.ErrNoShare
	}
	sh := doc.Shares[i]
	mount, _, ok := d.mounts.MountPoint(sh.Drive)
	if !ok {
		return nil, shares.ErrNoShare
	}
	return d.tree(JoinDir(mount, sh.Path), fsys.PermRead)
}
