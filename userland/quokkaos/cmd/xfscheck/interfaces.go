package main

// kernel is the one call a check needs. It is an interface so the report's
// decoding, its printing and the exit status are tested without a kernel
// that answers XFSCHECK — which no Linux does.
type kernel interface {
	// Examine runs minikern's live check (or, with repair, its live repair)
	// of the XFS volume dir is on and returns the kernel's raw report. An
	// error means it did not run.
	Examine(dir string, repair bool) ([reportBytes]byte, error)
}
