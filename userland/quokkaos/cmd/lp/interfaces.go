package main

import (
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

// asker sends one IPP request to the print service and gives its answer;
// an answer that is a refusal comes back as an error saying why.
type asker interface {
	Ask(request ipp.Message, document io.Reader) (ipp.Message, error)
}

// tool is one of the commands this program is, by the name it is run under.
type tool interface {
	// Run does the command with its arguments, writing what it has to say to out.
	Run(args []string, out io.Writer) error
}
