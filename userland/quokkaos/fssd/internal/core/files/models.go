package files

import "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"

// Listing is one directory of a share.
type Listing struct {
	Share   string
	Path    string // cleaned, "" for the share's top
	Perm    fsys.Perm
	Entries []fsys.Info
}
