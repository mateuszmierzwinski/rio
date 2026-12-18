package fileops

import (
	"context"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// transfer is one source and the path it is copied, moved or linked to.
type transfer struct {
	src, dst string
}

// targetSpec is how cp, mv, ln and install read their last operand: -t
// names the directory, -T forbids one, and noDeref (ln -n) does not count
// a link to a directory as a directory.
type targetSpec struct {
	targetDir   string
	noTargetDir bool
	noDeref     bool
}

// preserveSet is the attributes cp -p and --preserve keep.
type preserveSet struct {
	mode, owner, times bool
}

// cpOptions is what cp was asked for.
type cpOptions struct {
	recursive, deref, noDeref, force, noClobber, update, verbose bool
	hardLink, symLink                                            bool
	preserve                                                     preserveSet
	target                                                       targetSpec
}

// mvOptions is what mv was asked for.
type mvOptions struct {
	force, noClobber, update, verbose bool
	target                            targetSpec
}

// rmOptions is what rm was asked for.
type rmOptions struct {
	recursive, force, dirs, verbose bool
	interactive, interactiveOnce    bool
	noPreserveRoot, preserveRoot    bool
}

// mkdirOptions is what mkdir was asked for.
type mkdirOptions struct {
	parents, verbose bool
	mode             string
}

// rmdirOptions is what rmdir was asked for.
type rmdirOptions struct {
	parents, verbose, ignoreNonEmpty bool
}

// touchOptions is what touch was asked for.
type touchOptions struct {
	atimeOnly, mtimeOnly, noCreate bool
	date, stamp, ref               string
}

// touchTimes is the times touch sets: atime, mtime, and which of them.
type touchTimes struct {
	atime, mtime time.Time
	setA, setM   bool
}

// modeAction is one operator of a symbolic mode with what follows it:
// bits from rwxst, X (execute when it makes sense), or a copy of the
// u, g or o bits (copyFrom).
type modeAction struct {
	op       byte
	bits     uint32
	condX    bool
	copyFrom byte
}

// modeClause is one comma-separated part of a symbolic mode: whom it
// changes (who, 0 when none was named: all but the umask) and how.
type modeClause struct {
	who     uint32
	actions []modeAction
}

// fileMode is a parsed mode: octal (absolute) or symbolic clauses.
type fileMode struct {
	octal    bool
	value    uint32
	clauses  []modeClause
	original string
}

// chmodOptions is what chmod was asked for.
type chmodOptions struct {
	recursive, verbose, changes, quiet bool
	ref                                string
}

// ownerChange is the owner and group chown or chgrp sets; -1 keeps one.
type ownerChange struct {
	uid, gid int
}

// chownOptions is what chown or chgrp was asked for.
type chownOptions struct {
	recursive, noDeref, verbose, changes, quiet bool
	ref                                         string
}

// lnOptions is what ln was asked for.
type lnOptions struct {
	symbolic, force, verbose, relative bool
	target                             targetSpec
}

// installOptions is what install was asked for.
type installOptions struct {
	dirs, leading, verbose bool
	mode, owner, group     string
	targetDir              string
}

// ddConv is dd's conv= flags.
type ddConv struct {
	notrunc, ucase, lcase, sync, noerror bool
}

// ddOptions is dd's operands. count is -1 for "until the end".
type ddOptions struct {
	inFile, outFile   string
	ibs, obs          int64
	count, skip, seek int64
	bsGiven           bool
	conv              ddConv
	status            string
}

// ddStats is what a dd run counted: whole and partial records each way,
// and the bytes written.
type ddStats struct {
	fullIn, partIn, fullOut, partOut int64
	bytes                            int64
}

// walkRun is one recursive walk: where it reports and what it visits.
type walkRun struct {
	ctx       context.Context
	env       *coreutils.Env
	name      string
	postOrder bool
	visitor   treeVisitor
}

// errWritingPhrase is GNU's "error writing 'FILE'" message lead.
const errWritingPhrase = "error writing"
