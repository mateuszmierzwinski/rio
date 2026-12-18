package fileops

import "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"

// Tools is every command of this package, by the name it is run as.
func Tools() map[string]coreutils.Tool {
	return map[string]coreutils.Tool{
		"cp":      cpTool{},
		"mv":      mvTool{},
		"rm":      rmTool{},
		"mkdir":   mkdirTool{},
		"rmdir":   rmdirTool{},
		"touch":   touchTool{},
		"chmod":   chmodTool{},
		"chown":   chownTool{},
		"chgrp":   chgrpTool{},
		"ln":      lnTool{},
		"link":    linkTool{},
		"unlink":  unlinkTool{},
		"install": installTool{},
		"dd":      ddTool{},
		"sync":    syncTool{},
	}
}
