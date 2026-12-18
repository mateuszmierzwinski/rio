package codec

import "io"

// baseOptions is base64's and base32's command line.
type baseOptions struct {
	decode        bool
	ignoreGarbage bool
	wrap          int64 // columns per line; 0 is one unbroken line
	file          string
}

// hashOptions is md5sum's (and its siblings') command line.
type hashOptions struct {
	binary, text  bool
	check, tag    bool
	status, quiet bool
	strict, warn  bool
	ignoreMissing bool
	files         []string
}

// checkEntry is one well-formed line of a checksum list.
type checkEntry struct {
	digest string
	name   string
}

// checkCounts is what one -c list came to.
type checkCounts struct {
	improper   int // lines that are not checksum lines
	valid      int // lines that are
	unreadable int // listed files that could not be read
	mismatched int // listed files whose digest differs
	verified   int // listed files that were hashed (matching or not)
}

// addressFormat is od -A: the radix of the offsets and their width; a
// width of 0 prints no offsets at all (-A n).
type addressFormat struct {
	base  int
	width int
}

// odSpec is one -t type in the dump: its letter's kind, the bytes per
// value, the field width, the padding the line layout spreads over its
// fields, and whether the z trailer (the printable bytes) follows.
type odSpec struct {
	kind    fieldKind
	size    int
	width   int
	pad     int
	trailer bool
}

// odOptions is od's command line, with the layout worked out.
type odOptions struct {
	addr     addressFormat
	specs    []odSpec
	skip     uint64
	limit    int64 // bytes to dump; -1 is all
	width    int   // bytes per line
	widthSet bool
	verbose  bool
	files    []string
}

// readCloser is a reader closed through another value: a file read through
// a ctxReader and closed itself.
type readCloser struct {
	io.Reader
	io.Closer
}

// namedOption is an option's long name and whether it was given.
type namedOption struct {
	name string
	set  bool
}

// odArgs is od's options as typed, before they are checked: -t's types
// and the shortcuts' in the order given.
type odArgs struct {
	radix   string
	types   []string
	skip    string
	limit   string
	width   string
	verbose bool
}
