package port

import (
	"context"
	"io"
)

// ProcSpec is a program to run and what it is connected to. A Stdin, Stdout
// or Stderr that is an *os.File is passed to the program directly; any other
// reader or writer is copied through a pipe; nil is /dev/null.
type ProcSpec struct {
	Path   string
	Args   []string // Args[0] is the name the program sees
	Env    []string // KEY=VALUE
	Dir    string
	Stdin  io.Reader
	Stdout io.Writer
	Stderr io.Writer
	// Ctx, when cancelled, terminates the program (a `kill` of the job it
	// belongs to). May be nil.
	Ctx context.Context
}
