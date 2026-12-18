// Package sharecfg is the shares as the administrator configures them —
// name, drive, directory, protocols, per-user grants, the TFTP boot share —
// and the shares.Directory every protocol resolves them through.
//
// Access is by explicit grant only: an administrator has no implicit access
// to any share's files. Administering fssd (users, shares, drives) and
// reading a share's contents are different powers; an administrator who
// wants the files grants themselves read or write like anyone else.
package sharecfg

import (
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// Mounts is where drives are mounted now (drives.Service satisfies it).
type Mounts interface {
	MountPoint(driveID string) (dir string, readOnly bool, ok bool)
}

// TreeFactory makes a confined Tree over a directory (adapters/localfs).
type TreeFactory interface {
	New(dir string, perm fsys.Perm) (fsys.Tree, error)
}

// Service manages the shares.
type Service interface {
	List() []config.Share
	Get(name string) (config.Share, error)
	Create(s config.Share) error
	// Update replaces the share called name with s (s.Name may differ: a rename).
	Update(name string, s config.Share) error
	Delete(name string) error
	// BootShare is the share TFTP serves ("" for none).
	BootShare() string
	// SetBootShare chooses it ("" for none); it must be offered over TFTP.
	SetBootShare(name string) error
	// Dirs lists the subdirectories of path on a mounted drive, for the
	// panel's directory picker.
	Dirs(driveID, path string) ([]string, error)
	// Roots is the directory of every share whose drive is mounted (the
	// janitor cleans their reserved areas).
	Roots() []string
}
