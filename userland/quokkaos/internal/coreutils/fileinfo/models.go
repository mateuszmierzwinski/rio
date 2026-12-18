package fileinfo

import (
	"context"
	"io/fs"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// ls's listing formats (-l, -1, -C, -x, -m).
const (
	fmtOne = iota
	fmtColumns
	fmtAcross
	fmtCommas
	fmtLong
)

// ls's sort keys (the default by name, -t, -S, -X, -v, -U).
const (
	sortName = iota
	sortTime
	sortSize
	sortExt
	sortVersion
	sortNone
)

// Which names ls shows: not the dot files, all but . and .. (-A), all (-a).
const (
	showVisible = iota
	showAlmostAll
	showAll
)

// What ls appends to a name: nothing, a slash on directories (-p), or the
// full set of -F.
const (
	indicatorNone = iota
	indicatorSlash
	indicatorClassify
)

// How a name with control characters is printed: as is (-N), with each one
// a '?' (-q), or as a C escape (-b).
const (
	quoteLiteral = iota
	quoteHide
	quoteEscape
)

// How far a path must exist to be canonicalised: all of it (-e), all but the
// last component (-f, realpath's default), or none of it (-m).
const (
	canonExisting = iota
	canonParents
	canonMissing
)

// du's output units (-k, -m, -b, -h).
const (
	unitKilo = iota
	unitMega
	unitByte
	unitHuman
)

// lsOptions is what ls was asked for.
type lsOptions struct {
	format, sortBy, show, indicator, quoting int
	reverse, recursive, dirsAsFiles          bool
	inode, blocks, human, numeric            bool
	noOwner, noGroup, groupDirsFirst         bool
	derefAll, derefCmdline, fullTime         bool
	width                                    int
	style                                    timeStyle
}

// timeStyle is ls -l's two date formats (strftime's directives): for a file
// changed in the last six months, and for an older one or one in the future.
type timeStyle struct {
	recent, old string
}

// lsEntry is one name ls lists: what it is called on the screen, the path
// it is reached by, and what it is (the link's target too, for a link).
type lsEntry struct {
	name       string
	path       string
	info       fs.FileInfo
	meta       coreutils.FileMeta
	target     string      // a link's contents
	targetInfo fs.FileInfo // what a link points to; nil when it dangles
}

// fileID is a file's identity: its device and inode numbers.
type fileID struct {
	dev, ino uint64
}

// lsRun is one ls invocation's state: the options, the clock, the owner
// names already looked up, the directories being listed (to refuse a loop)
// and the exit status so far.
type lsRun struct {
	ctx     context.Context
	env     *coreutils.Env
	o       lsOptions
	now     time.Time
	names   *idNames
	active  map[fileID]bool
	status  int
	printed bool // something was written: the next section starts with a blank line
}

// idNames caches user and group names, so ls -l reads /etc/passwd once per
// owner rather than once per file.
type idNames struct {
	env    *coreutils.Env
	users  map[int]string
	groups map[int]string
}

// longRow is one ls -l line, field by field, before the columns are aligned.
type longRow struct {
	inode, blocks, mode, nlink, owner, group, size, date, name string
}

// longWidths is the width of each aligned ls -l column.
type longWidths struct {
	inode, blocks, nlink, owner, group, size int
}

// gridLayout is how ls -C or -x lays names out: the number of columns and
// each column's width, separator included.
type gridLayout struct {
	cols   int
	widths []int
}

// statOptions is what stat was asked for.
type statOptions struct {
	deref, filesystem, terse bool
	format                   string
	formatSet, escapes       bool // -c/--printf given; --printf (escapes, no newline)
}

// statValue is one stat directive's value: its text, and whether it is a
// number (zero padding applies to numbers only).
type statValue struct {
	text    string
	numeric bool
}

// fieldSpec is a printf directive's flags, width and precision.
type fieldSpec struct {
	left, zero bool
	width      int
	prec       int // -1 when none
}

// duOptions is what du was asked for.
type duOptions struct {
	all, summarize, total, apparent, oneFS, deref bool
	unit, maxDepth                                int // maxDepth -1: no limit
}

// duRun is one du invocation's state.
type duRun struct {
	ctx     context.Context
	env     *coreutils.Env
	o       duOptions
	seen    map[fileID]bool
	rootDev uint64
	status  int
}

// dfOptions is what df was asked for.
type dfOptions struct {
	human, si, inodes, typeCol, posix, all bool
}

// mountEntry is one line of /proc/mounts.
type mountEntry struct {
	source, target, fstype string
}

// dfColumn is one df column: its heading, the least width it takes and
// whether it is right-aligned.
type dfColumn struct {
	heading  string
	minWidth int
	right    bool
}

// canonWalk is a path being canonicalised: what is resolved so far, the
// components still to go, and how many links have been followed.
type canonWalk struct {
	resolved string
	rest     []string
	hops     int
}

// resolver canonicalises paths through a file system: mode says how much
// must exist, follow whether links are expanded (realpath -s turns it off).
type resolver struct {
	fs     coreutils.FS
	mode   int
	follow bool
}

// readlinkOptions is what readlink was asked for.
type readlinkOptions struct {
	mode                      int
	canon, noNewline, verbose bool
	zero                      bool
}

// realpathOptions is what realpath was asked for.
type realpathOptions struct {
	mode       int
	noSymlinks bool
	zero       bool
	relativeTo string
}

// mktempOptions is what mktemp was asked for.
type mktempOptions struct {
	dir, dryRun, quiet, legacyT bool
	base                        string // -p/--tmpdir's directory
	baseSet                     bool
	suffix                      string
	suffixSet                   bool
}

// mktempTemplate is a template split at its run of X's.
type mktempTemplate struct {
	prefix string
	xs     int
	suffix string
}

// basenameOptions is what basename was asked for.
type basenameOptions struct {
	multiple, zero bool
	suffix         string
}

// fileType is one non-regular kind of file: its mode bit, ls's letter for
// it, its type bits in a Unix st_mode, and stat's name for it.
type fileType struct {
	bit    fs.FileMode
	letter byte
	unix   uint32
	name   string
}

// statRunner is one stat invocation: its options and owner-name cache.
type statRunner struct {
	env   *coreutils.Env
	o     statOptions
	names *idNames
}
