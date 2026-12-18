package deptree

import (
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// Layout is where scripts, conf.d and the cache are.
type Layout struct {
	InitD string // /etc/init.d
	ConfD string // /etc/conf.d
	Conf  string // /etc/rc.conf
	Cache string // /run/openrc/deptree.json
}

// entry is one cached evaluation: the times it was valid for, and the result.
type entry struct {
	Stamps map[string]int64 `json:"stamps"`
	Deps   openrc.Deps      `json:"deps"`
}

// cache is the cache file.
type cache struct {
	Version int              `json:"version"`
	Entries map[string]entry `json:"entries"`
}

// cacheVersion changes when the cache's meaning does.
const cacheVersion = 1

// Result is the loaded tree: service files for internal/graph, and each
// service's keywords (-shutdown, -stop …), which the graph does not use.
type Result struct {
	Files    map[string]*service.File
	Keywords map[string][]string
}
