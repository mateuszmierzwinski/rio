package grep

import (
	"flag"
	"strings"
)

// setFlag is an option that stores a fixed value when given, so that of
// several options writing one setting (-E/-F/-G, -i/--no-ignore-case,
// -H/-h, -r/-R) the last one given wins, as getopt_long's do.
type setFlag[T any] struct {
	dst *T
	val T
}

// String is the flag's default as the usage shows it: none.
func (f setFlag[T]) String() string { return "" }

// Set stores the fixed value; the "true" the flag package passes is ignored.
func (f setFlag[T]) Set(string) error {
	*f.dst = f.val
	return nil
}

// IsBoolFlag makes the option take no value.
func (f setFlag[T]) IsBoolFlag() bool { return true }

// listFlag is an option that may be given many times (-e, -f, --include),
// each value appended.
type listFlag struct {
	dst *[]string
}

// String is the values so far, for the usage.
func (f listFlag) String() string {
	if f.dst == nil {
		return ""
	}
	return strings.Join(*f.dst, ",")
}

// Set appends one value.
func (f listFlag) Set(v string) error {
	*f.dst = append(*f.dst, v)
	return nil
}

// binaryFilesFlag is --binary-files=TYPE.
type binaryFilesFlag struct {
	dst *binaryMode
}

// String is the flag's default as the usage shows it: none.
func (f binaryFilesFlag) String() string { return "" }

// Set reads TYPE, refusing one GNU does not know.
func (f binaryFilesFlag) Set(v string) error {
	m, ok := binaryModes[v]
	if !ok {
		return errBinaryFiles
	}
	*f.dst = m
	return nil
}

// colorFlag is --color=WHEN: accepted and checked, never acted on (grep
// never colours its output).
type colorFlag struct {
	dst *string
}

// String is the flag's default as the usage shows it: none.
func (f colorFlag) String() string { return "" }

// Set checks WHEN against GNU's words for it.
func (f colorFlag) Set(v string) error {
	if !colorWords[v] {
		return errColor
	}
	*f.dst = v
	return nil
}

// binaryModes are --binary-files' types.
var binaryModes = map[string]binaryMode{"binary": binaryBinary, "text": binaryText, "without-match": binaryWithoutMatch}

// colorWords are --color's values, GNU's synonyms included.
var colorWords = map[string]bool{"never": true, "no": true, "none": true, "always": true, "yes": true,
	"force": true, "auto": true, "tty": true, "if-tty": true}

// boolVar binds one bool to each of names (a short letter and its long form).
func boolVar(fs *flag.FlagSet, dst *bool, usage string, names ...string) {
	for _, n := range names {
		fs.BoolVar(dst, n, false, usage)
	}
}

// varFlag binds one flag.Value to each of names.
func varFlag(fs *flag.FlagSet, v flag.Value, usage string, names ...string) {
	for _, n := range names {
		fs.Var(v, n, usage)
	}
}

// intVar binds one int to each of names, with def as its default.
func intVar(fs *flag.FlagSet, dst *int, def int, usage string, names ...string) {
	for _, n := range names {
		fs.IntVar(dst, n, def, usage)
	}
}
