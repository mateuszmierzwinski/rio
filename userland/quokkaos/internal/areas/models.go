package areas

// ConfLine is one line of a configuration file, where it came from.
type ConfLine struct {
	File   string
	Number int
	Text   string
}

// Problem is a line that was not loaded, and why.
type Problem struct {
	File   string
	Number int
	Err    error
}

// Report is what a load did.
type Report struct {
	Loaded   int
	Problems []Problem
}
