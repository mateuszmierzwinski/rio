package compose

import (
	"context"
	"path/filepath"

	"mattmierzwinski.com/rio/lib/go/sealed"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/keyfile"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/passwords"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/reserved"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/store"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/api"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/authn"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/files"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/janitor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/protocols"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sharecfg"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads"
)

// keyFileName is the sealing key's file in the state directory.
const keyFileName = "seal.key"

// Build assembles the stack. base bounds the protocol servers' lives.
func Build(base context.Context, o Options) (*Stack, error) {
	repo, box, err := openState(o.StateDir)
	if err != nil {
		return nil, err
	}
	hasher := passwords.New()
	acct := accounts.New(repo, hasher, box)
	a, err := authn.New(acct, hasher, authn.SystemClock(), authn.DefaultPolicy())
	if err != nil {
		return nil, buildError(err)
	}
	drv := drives.New(o.Volumes, repo, o.VolumesRoot)
	dir := sharecfg.NewDirectory(repo, drv, newTrees())
	sup := supervisor.New(base, o.Plugins.Launchers(dir, a, o.Log), o.Log)
	st := &Stack{Directory: dir, Auth: a, Accounts: acct, Drives: drv, Supervisor: sup,
		Protocols: protocols.New(repo, sup, []int{o.PanelPort})}
	if err := buildPanel(st, o, repo); err != nil {
		return nil, err
	}
	return st, nil
}

// openState opens the configuration and the sealing key in dir.
func openState(dir string) (config.Repository, sealed.Box, error) {
	repo, err := store.Open(dir)
	if err != nil {
		return nil, nil, buildError(err)
	}
	key, err := keyfile.LoadOrCreate(filepath.Join(dir, keyFileName))
	if err != nil {
		return nil, nil, buildError(err)
	}
	box, err := sealed.New(key)
	clear(key)
	if err != nil {
		return nil, nil, buildError(err)
	}
	return repo, box, nil
}

// buildPanel adds the uploads and the panel's handler to st.
func buildPanel(st *Stack, o Options, repo config.Repository) error {
	journal, err := store.OpenJournal(o.StateDir)
	if err != nil {
		return buildError(err)
	}
	policy := uploads.DefaultPolicy()
	up, err := uploads.New(st.Directory, journal, authn.SystemClock(), policy)
	if err != nil {
		return buildError(err)
	}
	st.Uploads = up
	shareCfg := sharecfg.New(repo, st.Drives, newTrees())
	st.Janitor = janitor.New(shareCfg, reserved.New(), authn.SystemClock(), janitor.MaxAge)
	h, err := api.NewRouter(api.Deps{
		Accounts: st.Accounts, Auth: st.Auth, Sessions: sessions.New(authn.SystemClock(), sessions.DefaultPolicy()),
		Shares: shareCfg, Protocols: st.Protocols, Status: st.Supervisor,
		Drives: st.Drives, Files: files.New(st.Directory, o.MaxPut), Uploads: up, Web: o.Web, Log: o.Log,
		ChunkSize: policy.ChunkSize,
	})
	if err != nil {
		return buildError(err)
	}
	st.Handler = h
	return nil
}
