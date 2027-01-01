package main

const (
	picturesFolder = "DCIM"
	maxDepth       = 8       // folders below DCIM
	maxFiles       = 100_000 // files copied in one run
	unknownSize    = 0xFFFFFFFF
)

// tally counts what a copy of many files did.
type tally struct {
	copied, skipped int
	bytes           int64
}
