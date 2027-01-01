package printing

import "errors"

// What the print service refuses with. Each is said to the program that asked, as an IPP status.
var (
	ErrNoPrinter     = errors.New("printing: no such printer")
	ErrNoJob         = errors.New("printing: no such job")
	ErrBadName       = errors.New("printing: a printer's name is 1 to 63 letters, digits, - or _")
	ErrBadURI        = errors.New("printing: a printer's address begins with ipp:// or http:// and names a host")
	ErrNoDriver      = errors.New("printing: no such driver")
	ErrFormat        = errors.New("printing: the printer takes no format this document can be sent as")
	ErrTooLarge      = errors.New("printing: the document is larger than is taken")
	ErrQueueFull     = errors.New("printing: too many jobs are waiting")
	ErrJobDone       = errors.New("printing: the job has ended already")
	ErrPrinterSaidNo = errors.New("printing: the printer refused")
)
