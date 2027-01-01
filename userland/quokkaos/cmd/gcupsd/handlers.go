package main

import (
	"context"
	"path"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/printing"
)

const printersPath = "/printers/"

// printerNamed reads which printer a request is for from its printer-uri
// (".../printers/<name>"): "" for the default one. What follows is given
// whole, so that a name that is a path is refused as a name and not
// shortened to its last part.
func printerNamed(request ipp.Message) string {
	uri := request.Text("printer-uri")
	at := strings.Index(uri, printersPath)
	if at < 0 {
		return ""
	}
	return uri[at+len(printersPath):]
}

// jobNamed reads which job a request is for: its job-id, or the number its job-uri ends with.
func jobNamed(request ipp.Message) int {
	if id, err := request.Number("job-id"); err == nil {
		return int(id)
	}
	id := 0
	for _, r := range path.Base(request.Text("job-uri")) {
		if r < '0' || r > '9' || id > 1<<24 {
			return 0
		}
		id = id*10 + int(r-'0')
	}
	return id
}

// printJob takes a document for a printer.
type printJob struct{ service printing.Service }

func (h printJob) Serve(_ context.Context, request ipp.Message, c call) ipp.Message {
	ticket := printing.Ticket{
		Printer: printerNamed(request), User: request.Text("requesting-user-name"),
		Title: request.Text("job-name"), Format: request.Text("document-format"),
	}
	job, err := h.service.Submit(ticket, c.document)
	if err != nil {
		return failure(request, err)
	}
	m := ipp.NewResponse(request, ipp.StatusOK)
	addJob(&m, c.host, job)
	return m
}

// validateJob says whether a document for this printer would be taken.
type validateJob struct{ service printing.Service }

func (h validateJob) Serve(_ context.Context, request ipp.Message, _ call) ipp.Message {
	printers, def := h.service.Printers()
	name := printerNamed(request)
	if name == "" {
		name = def
	}
	for _, p := range printers {
		if p.Name == name {
			return ipp.NewResponse(request, ipp.StatusOK)
		}
	}
	return failure(request, printing.ErrNoPrinter)
}

// getPrinterAttributes describes one printer, with what the printer says of itself when it answers.
type getPrinterAttributes struct{ service printing.Service }

func (h getPrinterAttributes) Serve(ctx context.Context, request ipp.Message, c call) ipp.Message {
	printers, def := h.service.Printers()
	name := printerNamed(request)
	if name == "" {
		name = def
	}
	for _, p := range printers {
		if p.Name != name {
			continue
		}
		m := ipp.NewResponse(request, ipp.StatusOK)
		addPrinter(&m, c.host, p, p.Name == def)
		if caps, err := h.service.Ask(ctx, p.Name); err == nil {
			addCapabilities(&m, caps)
		}
		return m
	}
	return failure(request, printing.ErrNoPrinter)
}

// getPrinters lists every printer (CUPS-Get-Printers).
type getPrinters struct{ service printing.Service }

func (h getPrinters) Serve(_ context.Context, request ipp.Message, c call) ipp.Message {
	printers, def := h.service.Printers()
	m := ipp.NewResponse(request, ipp.StatusOK)
	for _, p := range printers {
		addPrinter(&m, c.host, p, p.Name == def)
	}
	return m
}

// getDefault describes the default printer (CUPS-Get-Default).
type getDefault struct{ service printing.Service }

func (h getDefault) Serve(_ context.Context, request ipp.Message, c call) ipp.Message {
	printers, def := h.service.Printers()
	for _, p := range printers {
		if p.Name == def {
			m := ipp.NewResponse(request, ipp.StatusOK)
			addPrinter(&m, c.host, p, true)
			return m
		}
	}
	return failure(request, printing.ErrNoPrinter)
}

// getJobs lists the jobs: the waiting ones, or with which-jobs "completed" the ended ones.
type getJobs struct{ service printing.Service }

func (h getJobs) Serve(_ context.Context, request ipp.Message, c call) ipp.Message {
	ended := request.Text("which-jobs") == "completed"
	printer := printerNamed(request)
	m := ipp.NewResponse(request, ipp.StatusOK)
	for _, j := range h.service.Jobs() {
		if (j.State >= ipp.JobCanceled) == ended && (printer == "" || printer == j.Printer) {
			addJob(&m, c.host, j)
		}
	}
	return m
}

// getJobAttributes describes one job.
type getJobAttributes struct{ service printing.Service }

func (h getJobAttributes) Serve(_ context.Context, request ipp.Message, c call) ipp.Message {
	job, err := h.service.Job(jobNamed(request))
	if err != nil {
		return failure(request, err)
	}
	m := ipp.NewResponse(request, ipp.StatusOK)
	addJob(&m, c.host, job)
	return m
}

// cancelJob ends a job that waits.
type cancelJob struct{ service printing.Service }

func (h cancelJob) Serve(_ context.Context, request ipp.Message, _ call) ipp.Message {
	if err := h.service.Cancel(jobNamed(request)); err != nil {
		return failure(request, err)
	}
	return ipp.NewResponse(request, ipp.StatusOK)
}

// addPrinterOp adds or changes a printer (CUPS-Add-Modify-Printer): the administrator's.
type addPrinterOp struct{ service printing.Service }

func (h addPrinterOp) Serve(_ context.Context, request ipp.Message, c call) ipp.Message {
	if !c.admin {
		return refusal(request, ipp.StatusForbidden, "adding a printer is the administrator's")
	}
	p := printing.Printer{Name: printerNamed(request), URI: request.Text("device-uri"), Driver: request.Text("ppd-name")}
	if err := h.service.AddPrinter(p); err != nil {
		return failure(request, err)
	}
	return ipp.NewResponse(request, ipp.StatusOK)
}

// deletePrinterOp forgets a printer (CUPS-Delete-Printer): the administrator's.
type deletePrinterOp struct{ service printing.Service }

func (h deletePrinterOp) Serve(_ context.Context, request ipp.Message, c call) ipp.Message {
	if !c.admin {
		return refusal(request, ipp.StatusForbidden, "removing a printer is the administrator's")
	}
	if err := h.service.DeletePrinter(printerNamed(request)); err != nil {
		return failure(request, err)
	}
	return ipp.NewResponse(request, ipp.StatusOK)
}

// setDefaultOp makes a printer the default (CUPS-Set-Default): the administrator's.
type setDefaultOp struct{ service printing.Service }

func (h setDefaultOp) Serve(_ context.Context, request ipp.Message, c call) ipp.Message {
	if !c.admin {
		return refusal(request, ipp.StatusForbidden, "choosing the default printer is the administrator's")
	}
	if err := h.service.SetDefault(printerNamed(request)); err != nil {
		return failure(request, err)
	}
	return ipp.NewResponse(request, ipp.StatusOK)
}

// operationsOf gives the operations the service answers, by their IPP numbers.
func operationsOf(s printing.Service) map[uint16]operation {
	return map[uint16]operation{
		ipp.OpPrintJob: printJob{s}, ipp.OpValidateJob: validateJob{s},
		ipp.OpGetPrinterAttributes: getPrinterAttributes{s}, ipp.OpGetJobs: getJobs{s},
		ipp.OpGetJobAttributes: getJobAttributes{s}, ipp.OpCancelJob: cancelJob{s},
		ipp.OpCupsGetPrinters: getPrinters{s}, ipp.OpCupsGetDefault: getDefault{s},
		ipp.OpCupsAddPrinter: addPrinterOp{s}, ipp.OpCupsDeletePrinter: deletePrinterOp{s},
		ipp.OpCupsSetDefault: setDefaultOp{s},
	}
}
