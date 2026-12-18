package fileinfo

// choiceFlag is a no-value option that sets a shared setting to its own
// value, so of several options naming one setting the last given wins, as
// with GNU's (`ls -l -1` lists one name a line, `ls -1 -l` long). also,
// when set, is a second setting the option turns on (-n: long and numeric).
type choiceFlag struct {
	dst  *int
	val  int
	also *bool
}

// String is the flag package's view of the default: none to show.
func (c choiceFlag) String() string { return "" }

// Set records the choice; the text ("true") is not read.
func (c choiceFlag) Set(string) error {
	*c.dst = c.val
	if c.also != nil {
		*c.also = true
	}
	return nil
}

// IsBoolFlag makes the option take no value.
func (c choiceFlag) IsBoolFlag() bool { return true }

// optionalFlag is a GNU option whose value is optional (`--tmpdir`,
// `--tmpdir=DIR`, `--color`): bare, it stores bare.
type optionalFlag struct {
	dst  *string
	set  *bool
	bare string
}

// String is the flag package's view of the default: none to show.
func (o optionalFlag) String() string { return "" }

// Set stores the value given with '=', or bare when there was none.
func (o optionalFlag) Set(v string) error {
	*o.set = true
	*o.dst = v
	if v == "true" {
		*o.dst = o.bare
	}
	return nil
}

// IsBoolFlag lets the option stand without a value.
func (o optionalFlag) IsBoolFlag() bool { return true }

// statFormatFlag is stat's -c/--format (escapes false) and --printf
// (escapes true): whichever comes last sets the format.
type statFormatFlag struct {
	o       *statOptions
	escapes bool
}

// String is the flag package's view of the default: none to show.
func (f statFormatFlag) String() string { return "" }

// Set records the format and which option gave it.
func (f statFormatFlag) Set(v string) error {
	f.o.format, f.o.formatSet, f.o.escapes = v, true, f.escapes
	return nil
}
