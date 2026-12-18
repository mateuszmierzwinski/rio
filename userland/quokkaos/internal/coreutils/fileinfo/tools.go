// Package fileinfo is QuokkaOS's commands that look at files and paths
// without changing them: ls, stat, du, df, readlink, realpath, basename,
// dirname, mktemp (which only creates a new name) and pwd, as GNU
// coreutils has them.
package fileinfo

import (
	"crypto/rand"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Tools is every command of the package, by the name it is run as.
func Tools() map[string]coreutils.Tool {
	return map[string]coreutils.Tool{
		"ls":       lsTool{},
		"stat":     statTool{},
		"du":       duTool{},
		"df":       dfTool{},
		"readlink": readlinkTool{},
		"realpath": realpathTool{},
		"basename": basenameTool{},
		"dirname":  dirnameTool{},
		"mktemp":   mktempTool{random: rand.Reader},
		"pwd":      pwdTool{},
	}
}
