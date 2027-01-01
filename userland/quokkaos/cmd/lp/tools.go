package main

import (
	"flag"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

const attrJobID = "job-id"

// flagsFor begins a tool's flags, with a usage line of its own.
func flagsFor(name, usage, about string, out io.Writer) *flag.FlagSet {
	flags := flag.NewFlagSet(name, flag.ContinueOnError)
	flags.SetOutput(out)
	flags.Usage = func() {
		_, _ = fmt.Fprintf(out, "Usage: %s %s\n\n%s\n\nOptions:\n", name, usage, about)
		flags.PrintDefaults()
	}
	return flags
}

// lpTool hands documents to a printer: lp.
type lpTool struct {
	service asker
	client  *client
}

func (t lpTool) Run(args []string, out io.Writer) error {
	flags := flagsFor("lp", "[options] [file ...]", "Prints files (JPEG, PNG, PDF), or what comes on standard input.", out)
	printer := flags.String("d", "", "the printer; the default one when not given")
	title := flags.String("t", "", "what the job is called; the file's name when not given")
	if err := flags.Parse(args); err != nil {
		return errUsage
	}
	if flags.NArg() == 0 {
		return t.print(*printer, orElse(*title, "(standard input)"), os.Stdin, out)
	}
	for _, path := range flags.Args() {
		file, err := os.Open(path) // #nosec G304 -- the file its user names on the command line
		if err != nil {
			return err
		}
		err = t.print(*printer, orElse(*title, filepath.Base(path)), file, out)
		_ = file.Close()
		if err != nil {
			return err
		}
	}
	return nil
}

func orElse(text, otherwise string) string {
	if text != "" {
		return text
	}
	return otherwise
}

// print hands one document over and says the job's number, as lp does.
func (t lpTool) print(printer, title string, document io.Reader, out io.Writer) error {
	request := t.client.request(ipp.OpPrintJob, printer)
	request.Add(ipp.TagOperation, "job-name", ipp.String(ipp.TagName, title))
	request.Add(ipp.TagOperation, "document-format", ipp.String(ipp.TagMimeType, "application/octet-stream"))
	answer, err := t.service.Ask(request, document)
	if err != nil {
		return err
	}
	id, _ := answer.Number(attrJobID)
	_, _ = fmt.Fprintf(out, "request id is %d (1 file(s))\n", id)
	return nil
}

// lpstatTool says how printing stands: lpstat.
type lpstatTool struct {
	service asker
	client  *client
}

func (t lpstatTool) Run(args []string, out io.Writer) error {
	flags := flagsFor("lpstat", "[options]", "Shows the printers and the jobs. With no option: both.", out)
	printers := flags.Bool("p", false, "the printers")
	jobs := flags.Bool("o", false, "the jobs that wait")
	def := flags.Bool("d", false, "the default printer")
	which := flags.String("W", "not-completed", "with -o: \"completed\" shows the jobs that ended")
	if err := flags.Parse(args); err != nil {
		return errUsage
	}
	all := !*printers && !*jobs && !*def
	if *def || all {
		t.showDefault(out)
	}
	if *printers || all {
		if err := t.showPrinters(out); err != nil {
			return err
		}
	}
	if *jobs || all {
		return t.showJobs(*which, out)
	}
	return nil
}

func (t lpstatTool) showDefault(out io.Writer) {
	answer, err := t.service.Ask(t.client.request(ipp.OpCupsGetDefault, ""), nil)
	if err != nil {
		_, _ = fmt.Fprintln(out, "no system default destination")
		return
	}
	_, _ = fmt.Fprintf(out, "system default destination: %s\n", answer.Text("printer-name"))
}

func (t lpstatTool) showPrinters(out io.Writer) error {
	answer, err := t.service.Ask(t.client.request(ipp.OpCupsGetPrinters, ""), nil)
	if err != nil {
		return err
	}
	for _, g := range answer.Groups {
		if g.Tag != ipp.TagPrinter {
			continue
		}
		one := ipp.Message{Groups: []ipp.Group{g}}
		_, _ = fmt.Fprintf(out, "printer %s  driver %s  device %s\n", one.Text("printer-name"), one.Text("printer-make-and-model"), one.Text("device-uri"))
	}
	return nil
}

func (t lpstatTool) showJobs(which string, out io.Writer) error {
	request := t.client.request(ipp.OpGetJobs, "")
	request.Add(ipp.TagOperation, "which-jobs", ipp.String(ipp.TagKeyword, which))
	answer, err := t.service.Ask(request, nil)
	if err != nil {
		return err
	}
	for _, g := range answer.Groups {
		if g.Tag != ipp.TagJob {
			continue
		}
		one := ipp.Message{Groups: []ipp.Group{g}}
		id, _ := one.Number(attrJobID)
		state, _ := one.Number("job-state")
		_, _ = fmt.Fprintf(out, "%d  %s  %s  %s  %s\n", id, one.Text("job-originating-user-name"), stateWord(state), one.Text("job-name"), one.Text("job-state-message"))
	}
	return nil
}

// stateWord is a job's state in a word.
func stateWord(state int32) string {
	words := map[int32]string{ipp.JobPending: "waiting", ipp.JobHeld: "held", ipp.JobProcessing: "printing", ipp.JobStopped: "stopped",
		ipp.JobCanceled: "canceled", ipp.JobAborted: "failed", ipp.JobCompleted: "done"}
	if word, ok := words[state]; ok {
		return word
	}
	return "unknown"
}

// lpadminTool adds, removes and chooses printers: lpadmin. Root's.
type lpadminTool struct {
	service asker
	client  *client
}

func (t lpadminTool) Run(args []string, out io.Writer) error {
	flags := flagsFor("lpadmin", "-p name -v address [-m driver] | -x name | -d name",
		"Adds a printer (address: ipp://host/ipp/print), removes one, or chooses the default. For root.", out)
	add := flags.String("p", "", "the printer to add or change")
	address := flags.String("v", "", "with -p: the printer's address")
	driver := flags.String("m", "everywhere", "with -p: the driver, \"everywhere\" (the printer says what it takes) or \"raw\"")
	remove := flags.String("x", "", "the printer to remove")
	def := flags.String("d", "", "the printer to make the default")
	if err := flags.Parse(args); err != nil {
		return errUsage
	}
	switch {
	case *add != "" && *address != "":
		request := t.client.request(ipp.OpCupsAddPrinter, *add)
		request.Add(ipp.TagPrinter, "device-uri", ipp.String(ipp.TagURI, *address))
		request.Add(ipp.TagPrinter, "ppd-name", ipp.String(ipp.TagName, *driver))
		return t.ask(request)
	case *remove != "":
		return t.ask(t.client.request(ipp.OpCupsDeletePrinter, *remove))
	case *def != "":
		return t.ask(t.client.request(ipp.OpCupsSetDefault, *def))
	}
	flags.Usage()
	return errUsage
}

func (t lpadminTool) ask(request ipp.Message) error {
	_, err := t.service.Ask(request, nil)
	return err
}

// cancelTool ends waiting jobs: cancel.
type cancelTool struct {
	service asker
	client  *client
}

func (t cancelTool) Run(args []string, out io.Writer) error {
	flags := flagsFor("cancel", "job ...", "Ends jobs that wait, by their numbers.", out)
	if err := flags.Parse(args); err != nil || flags.NArg() == 0 {
		flags.Usage()
		return errUsage
	}
	for _, arg := range flags.Args() {
		id, err := strconv.ParseInt(arg, 10, 32)
		if err != nil {
			return fmt.Errorf("%q is no job's number", arg)
		}
		request := t.client.request(ipp.OpCancelJob, "")
		request.Add(ipp.TagOperation, attrJobID, ipp.Integer(int32(id))) // #nosec G115 -- parsed as 32 bits above
		if _, err := t.service.Ask(request, nil); err != nil {
			return err
		}
	}
	return nil
}
