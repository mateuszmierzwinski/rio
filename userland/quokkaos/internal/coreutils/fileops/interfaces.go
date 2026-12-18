// Package fileops is QuokkaOS's commands that change files: cp, mv, rm,
// mkdir, rmdir, touch, chmod, chown, chgrp, ln, link, unlink, install, dd
// and sync, after GNU coreutils. All of them work through coreutils.Env's
// FS and System ports and never touch the disk themselves.
package fileops

import "io/fs"

// treeVisitor is what a recursive walk does with each path it reaches:
// fi is the path's own Lstat, so a symbolic link is never followed. It
// returns the status of that one path (0 or 1).
type treeVisitor interface {
	visit(p string, fi fs.FileInfo) int
}
