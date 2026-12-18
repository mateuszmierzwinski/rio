package fileinfo

import "errors"

// Errors the commands report.
var (
	// errAlreadyListed is ls -R meeting a directory it is already inside:
	// a link loop.
	errAlreadyListed = errors.New("not listing already-listed directory")
	// errSummarizeAll is du -s together with -a.
	errSummarizeAll = errors.New("cannot both summarize and show all entries")
	// errTooFewX is a mktemp template with fewer than three trailing X's.
	errTooFewX = errors.New("too few X's in template")
	// errSuffixSlash is a mktemp suffix holding a directory separator.
	errSuffixSlash = errors.New("invalid suffix, contains directory separator")
	// errTemplateSlash is mktemp -t with a template holding a directory.
	errTemplateSlash = errors.New("invalid template, contains directory separator")
	// errTemplateAbsolute is mktemp -p with an absolute template.
	errTemplateAbsolute = errors.New("invalid template, with --tmpdir it may not be absolute")
	// errSuffixNoX is mktemp --suffix with a template that does not end in X.
	errSuffixNoX = errors.New("with --suffix, template must end in X")
	// errInvalidArgument is an option given a value it does not take.
	errInvalidArgument = errors.New("invalid argument")
	// errNoMountTable is df without a readable /proc/mounts.
	errNoMountTable = errors.New("cannot read table of mounted file systems")
	// errNoFileSystem is a df operand on no mounted file system.
	errNoFileSystem = errors.New("no file systems processed")
)

// errBadRandom is a random source that keeps giving bytes the unbiased
// draw must reject: never crypto/rand, but bounded all the same.
var errBadRandom = errors.New("random source gives no usable bytes")
