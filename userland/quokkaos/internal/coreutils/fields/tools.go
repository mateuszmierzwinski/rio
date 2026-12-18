// Package fields is QuokkaOS's sorting and field commands, GNU coreutils
// style: sort, uniq, cut, paste, tr, comm, join, shuf and split. Each is a
// stateless coreutils.Tool doing all its I/O through the Env it is handed.
package fields

import "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"

// Tools is every command of the package, by the name it is run as.
func Tools() map[string]coreutils.Tool {
	return map[string]coreutils.Tool{
		"sort":  sortTool{},
		"uniq":  uniqTool{},
		"cut":   cutTool{},
		"paste": pasteTool{},
		"tr":    trTool{},
		"comm":  commTool{},
		"join":  joinTool{},
		"shuf":  shufTool{},
		"split": splitTool{},
	}
}
