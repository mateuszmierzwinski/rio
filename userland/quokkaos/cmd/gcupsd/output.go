package main

import (
	"errors"
	"fmt"
	"math"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/printing"
)

// statusOf gives the IPP status an error of the service is answered with.
func statusOf(err error) uint16 {
	statuses := []struct {
		err    error
		status uint16
	}{
		{printing.ErrNoPrinter, ipp.StatusNotFound}, {printing.ErrNoJob, ipp.StatusNotFound},
		{printing.ErrBadName, ipp.StatusAttributes}, {printing.ErrBadURI, ipp.StatusAttributes},
		{printing.ErrNoDriver, ipp.StatusAttributes}, {printing.ErrFormat, ipp.StatusDocumentFormat},
		{printing.ErrTooLarge, ipp.StatusNotPossible}, {printing.ErrQueueFull, ipp.StatusServiceUnavailable},
		{printing.ErrJobDone, ipp.StatusNotPossible}, {printing.ErrPrinterSaidNo, ipp.StatusServiceUnavailable},
	}
	for _, s := range statuses {
		if errors.Is(err, s.err) {
			return s.status
		}
	}
	return ipp.StatusInternalError
}

// refusal answers a request with a status and a line saying why.
func refusal(to ipp.Message, status uint16, why string) ipp.Message {
	m := ipp.NewResponse(to, status)
	m.Add(ipp.TagOperation, "status-message", ipp.String(ipp.TagText, why))
	return m
}

// failure answers a request with an error of the service.
func failure(to ipp.Message, err error) ipp.Message {
	return refusal(to, statusOf(err), err.Error())
}

func printerAddress(host, name string) string { return "ipp://" + host + "/printers/" + name }

func jobAddress(host string, id int) string { return fmt.Sprintf("ipp://%s/jobs/%d", host, id) }

// whole32 gives n as IPP's 32-bit integer; one that does not fit stops at
// the largest or the smallest there is.
func whole32(n int64) int32 {
	if n > math.MaxInt32 {
		return math.MaxInt32
	}
	if n < math.MinInt32 {
		return math.MinInt32
	}
	return int32(n) // #nosec G115 -- inside 32 bits by the two checks above
}

// addJob puts a job's attributes in a new job group.
func addJob(m *ipp.Message, host string, j printing.Job) {
	m.NewGroup(ipp.TagJob)
	m.Add(ipp.TagJob, "job-id", ipp.Integer(whole32(int64(j.ID))))
	m.Add(ipp.TagJob, "job-uri", ipp.String(ipp.TagURI, jobAddress(host, j.ID)))
	m.Add(ipp.TagJob, "job-printer-uri", ipp.String(ipp.TagURI, printerAddress(host, j.Printer)))
	m.Add(ipp.TagJob, "job-state", ipp.Enum(j.State))
	m.Add(ipp.TagJob, "job-state-reasons", ipp.String(ipp.TagKeyword, "none"))
	m.Add(ipp.TagJob, "job-state-message", ipp.String(ipp.TagText, j.Said))
	m.Add(ipp.TagJob, "job-name", ipp.String(ipp.TagName, j.Title))
	m.Add(ipp.TagJob, "job-originating-user-name", ipp.String(ipp.TagName, j.User))
	m.Add(ipp.TagJob, "job-k-octets", ipp.Integer(whole32((j.Bytes+1023)/1024)))
	m.Add(ipp.TagJob, "time-at-creation", ipp.Integer(whole32(j.Created.Unix())))
}

// addPrinter puts a printer's attributes in a new printer group: what the
// service knows of it without asking the printer.
func addPrinter(m *ipp.Message, host string, p printing.Printer, isDefault bool) {
	m.NewGroup(ipp.TagPrinter)
	m.Add(ipp.TagPrinter, "printer-name", ipp.String(ipp.TagName, p.Name))
	m.Add(ipp.TagPrinter, "printer-uri-supported", ipp.String(ipp.TagURI, printerAddress(host, p.Name)))
	m.Add(ipp.TagPrinter, "device-uri", ipp.String(ipp.TagURI, p.URI))
	m.Add(ipp.TagPrinter, "printer-make-and-model", ipp.String(ipp.TagText, p.Driver))
	m.Add(ipp.TagPrinter, "printer-state", ipp.Enum(ipp.PrinterIdle))
	m.Add(ipp.TagPrinter, "printer-is-accepting-jobs", ipp.Boolean(true))
	m.Add(ipp.TagPrinter, "printer-is-default", ipp.Boolean(isDefault))
	m.Add(ipp.TagPrinter, "document-format-supported", ipp.Strings(ipp.TagMimeType,
		printing.FormatAuto, printing.FormatJPEG, printing.FormatPNG, printing.FormatPDF, "image/pwg-raster", "image/urf")...)
}

// addCapabilities puts what the printer itself said in the printer group.
func addCapabilities(m *ipp.Message, c printing.Capabilities) {
	m.Add(ipp.TagPrinter, "printer-info", ipp.String(ipp.TagText, c.Model))
	m.Add(ipp.TagPrinter, "printer-state-reasons", ipp.Strings(ipp.TagKeyword, orNone(c.Reasons)...)...)
	m.Add(ipp.TagPrinter, "printer-device-state", ipp.Enum(c.State))
	m.Add(ipp.TagPrinter, "printer-device-formats", ipp.Strings(ipp.TagMimeType, orNone(c.Formats)...)...)
	m.Add(ipp.TagPrinter, "color-supported", ipp.Boolean(c.Colour || c.URFColour))
}

// orNone is a list, or the one word "none" for an empty one: an attribute has a value.
func orNone(list []string) []string {
	if len(list) == 0 {
		return []string{"none"}
	}
	return list
}
