package printing

import (
	"context"
	"io"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

// Transport carries one IPP request to a printer and brings its answer back.
type Transport interface {
	// Do sends the request, with the document after it when there is one.
	Do(ctx context.Context, uri string, request ipp.Message, document io.Reader) (ipp.Message, error)
}

// Store keeps the printers and which is the default between runs.
type Store interface {
	Load() (printers []Printer, defaultName string, err error)
	Save(printers []Printer, defaultName string) error
}

// Spool keeps the documents of waiting jobs.
type Spool interface {
	// Put keeps a job's document, refusing one longer than `most` bytes.
	Put(job int, document io.Reader, most int64) (int64, error)
	Open(job int) (io.ReadSeekCloser, error)
	// Work gives a place to write what a driver makes of the document, and to read it back from.
	Work(job int) (io.ReadWriteSeeker, func(), error)
	Remove(job int)
}

// Clock tells the time and waits.
type Clock interface {
	Now() time.Time
	Sleep(ctx context.Context, d time.Duration)
}

// Driver turns a document into what one kind of printer takes.
type Driver interface {
	// Convert writes the document as the printer takes it and says which format that is.
	Convert(document io.ReadSeeker, format string, caps Capabilities, to io.Writer) (string, error)
}

// Service is what the doors (the IPP server, the tools) ask of the print service.
type Service interface {
	Printers() ([]Printer, string)
	AddPrinter(p Printer) error
	DeletePrinter(name string) error
	SetDefault(name string) error
	Ask(ctx context.Context, name string) (Capabilities, error)
	Submit(t Ticket, document io.Reader) (Job, error)
	Jobs() []Job
	Job(id int) (Job, error)
	Cancel(id int) error
	Run(ctx context.Context)
}
