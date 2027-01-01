// Package printing is RIO's print service without its doors: the printers
// it knows, the jobs waiting, and the work of sending a job to a printer in
// a format the printer takes (plan E5.7; Matt, 2026-12-31: "Port CUPS to
// Golang and make it system service with proper drivers for IPP printers
// ... without dragging C-oriented unix server. Make it 'gcupsd'").
//
// It knows nothing of HTTP, files or the clock: those come in through the
// interfaces of interfaces.go.
package printing

import "time"

// The document formats the service knows by name.
const (
	FormatAuto = "application/octet-stream" // told by the document's first bytes
	FormatPDF  = "application/pdf"
	FormatJPEG = "image/jpeg"
	FormatPNG  = "image/png"
)

// Limits: what one program may leave waiting.
const (
	MaxDocumentBytes = 256 << 20
	MaxJobs          = 200
	MaxPrinters      = 32
	KeptJobs         = 50 // ended jobs remembered, for lpstat
)

// The drivers' names, as lpadmin -m takes them.
const (
	DriverEverywhere = "everywhere" // what the printer says of itself decides (IPP Everywhere, AirPrint)
	DriverRaw        = "raw"        // the document is sent as it is
)

// Printer is a printer the service knows: the name people give it, where it
// is, and which driver speaks to it.
type Printer struct {
	Name   string
	URI    string
	Driver string
}

// Capabilities is what a printer says it takes.
type Capabilities struct {
	Formats     []string // document formats
	Resolutions []int    // dots an inch it takes raster pages at, PWG's
	Colour      bool     // raster pages in colour
	URFColour   bool     // the same for URF
	URFDots     int      // dots an inch for URF, 0 when it does not say
	Model       string   // what it calls itself
	State       int32
	Reasons     []string // why it is not printing: "media-empty", "none"
}

// Job is a document handed in for a printer.
type Job struct {
	ID      int
	Printer string
	User    string
	Title   string
	Format  string
	Bytes   int64
	State   int32 // ipp.JobPending and the others
	Said    string
	Created time.Time
	Ended   time.Time
}

// Ticket is what comes with a document: whose it is and what to call it.
type Ticket struct {
	Printer string
	User    string
	Title   string
	Format  string
}
