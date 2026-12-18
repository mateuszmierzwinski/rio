package compose

import (
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sharecfg"
)

// localTrees is sharecfg.TreeFactory over the local filesystem.
type localTrees struct{}

// newTrees is the factory every share's Tree is made by.
func newTrees() sharecfg.TreeFactory { return localTrees{} }

func (localTrees) New(dir string, perm fsys.Perm) (fsys.Tree, error) { return localfs.New(dir, perm) }
