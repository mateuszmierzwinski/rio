package lines

import "flag"

// bind defines -n/--lines (10 by default), -c/--bytes, -q/--quiet/--silent
// and -v/--verbose on fs.
func (c *countFlags) bind(fs *flag.FlagSet) {
	stringFlag(fs, &c.lines, "n", "lines", "10", "print this many lines")
	stringFlag(fs, &c.bytes, "c", "bytes", "", "print this many bytes")
	boolFlag(fs, &c.quiet, "q", "quiet", "never print file headers")
	fs.BoolVar(&c.quiet, "silent", false, "never print file headers")
	boolFlag(fs, &c.verbose, "v", "verbose", "always print file headers")
}

// count is the count asked for: -c's when given, otherwise -n's. A value
// that is no count is an invalidValueError naming which it was.
func (c *countFlags) count() (signedCount, error) {
	what, text := "invalid number of lines", c.lines
	if c.byteMode() {
		what, text = "invalid number of bytes", c.bytes
	}
	n, err := parseSignedCount(text)
	if err != nil {
		return signedCount{}, invalidValueError{what: what, value: text, class: ErrInvalidCount}
	}
	return n, nil
}

// byteMode is whether -c was given.
func (c *countFlags) byteMode() bool { return c.bytes != "" }

// headers is whether "==> file <==" headers are printed for files inputs:
// always with -v, never with -q, otherwise for more than one.
func (c *countFlags) headers(files int) bool {
	return c.verbose || !c.quiet && files > 1
}
