package main

import (
	"bytes"
	"errors"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

// fakeService answers as gcupsd would, and keeps what it was asked.
type fakeService struct {
	asked     []ipp.Message
	documents []string
	refuse    bool
}

func (f *fakeService) Ask(request ipp.Message, document io.Reader) (ipp.Message, error) {
	f.asked = append(f.asked, request)
	if document != nil {
		b, _ := io.ReadAll(document)
		f.documents = append(f.documents, string(b))
	}
	if f.refuse {
		return ipp.Message{}, errRefused
	}
	answer := ipp.NewResponse(request, ipp.StatusOK)
	switch request.Code {
	case ipp.OpPrintJob:
		answer.Add(ipp.TagJob, "job-id", ipp.Integer(12))
	case ipp.OpCupsGetDefault, ipp.OpCupsGetPrinters:
		answer.Add(ipp.TagPrinter, "printer-name", ipp.String(ipp.TagName, "desk"))
		answer.Add(ipp.TagPrinter, "printer-make-and-model", ipp.String(ipp.TagText, "everywhere"))
		answer.Add(ipp.TagPrinter, "device-uri", ipp.String(ipp.TagURI, "ipp://p/ipp/print"))
	case ipp.OpGetJobs:
		answer.Add(ipp.TagJob, "job-id", ipp.Integer(12))
		answer.Add(ipp.TagJob, "job-state", ipp.Enum(ipp.JobProcessing))
		answer.Add(ipp.TagJob, "job-name", ipp.String(ipp.TagName, "photo.jpg"))
		answer.Add(ipp.TagJob, "job-originating-user-name", ipp.String(ipp.TagName, "matt"))
	}
	return answer, nil
}

func tools() (*fakeService, map[string]tool) {
	f := &fakeService{}
	c := &client{server: "127.0.0.1:631"}
	return f, map[string]tool{"lp": lpTool{f, c}, "lpstat": lpstatTool{f, c}, "lpadmin": lpadminTool{f, c}, "cancel": cancelTool{f, c}}
}

func TestLpHandsEachFileInAndSaysItsNumber(t *testing.T) {
	f, tool := tools()
	path := filepath.Join(t.TempDir(), "photo.jpg")
	_ = os.WriteFile(path, []byte("JPEG BYTES"), 0o600)
	var out bytes.Buffer
	if err := tool["lp"].Run([]string{"-d", "desk", path}, &out); err != nil {
		t.Fatal(err)
	}
	asked := f.asked[0]
	if asked.Code != ipp.OpPrintJob || asked.Text("printer-uri") != "ipp://127.0.0.1:631/printers/desk" || asked.Text("job-name") != "photo.jpg" {
		t.Fatalf("%+v", asked)
	}
	if f.documents[0] != "JPEG BYTES" || out.String() != "request id is 12 (1 file(s))\n" {
		t.Fatalf("%q %q", f.documents, out.String())
	}
	if err := tool["lp"].Run([]string{filepath.Join(t.TempDir(), "none")}, &out); err == nil {
		t.Fatal("a file that is not there was printed")
	}
	f.refuse = true
	if err := tool["lp"].Run([]string{path}, &out); !errors.Is(err, errRefused) {
		t.Fatalf("a refusal: %v", err)
	}
}

func TestLpstatShowsTheDefaultThePrintersAndTheJobs(t *testing.T) {
	_, tool := tools()
	var out bytes.Buffer
	if err := tool["lpstat"].Run(nil, &out); err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{"system default destination: desk", "printer desk  driver everywhere  device ipp://p/ipp/print", "12  matt  printing  photo.jpg"} {
		if !strings.Contains(out.String(), want) {
			t.Errorf("%q is not in:\n%s", want, out.String())
		}
	}
	out.Reset()
	_ = tool["lpstat"].Run([]string{"-d"}, &out)
	if strings.Contains(out.String(), "printer desk") {
		t.Fatal("-d showed the printers too")
	}
	if stateWord(ipp.JobAborted) != "failed" || stateWord(99) != "unknown" {
		t.Fatal("states in words")
	}
}

func TestLpadminAsksForOneThingAndCancelForEachJob(t *testing.T) {
	f, tool := tools()
	var out bytes.Buffer
	if err := tool["lpadmin"].Run([]string{"-p", "desk", "-v", "ipp://p/ipp/print"}, &out); err != nil {
		t.Fatal(err)
	}
	if a := f.asked[0]; a.Code != ipp.OpCupsAddPrinter || a.Text("device-uri") != "ipp://p/ipp/print" || a.Text("ppd-name") != "everywhere" {
		t.Fatalf("%+v", a)
	}
	_ = tool["lpadmin"].Run([]string{"-x", "desk"}, &out)
	_ = tool["lpadmin"].Run([]string{"-d", "desk"}, &out)
	if f.asked[1].Code != ipp.OpCupsDeletePrinter || f.asked[2].Code != ipp.OpCupsSetDefault {
		t.Fatal("remove and default")
	}
	if err := tool["lpadmin"].Run(nil, &out); !errors.Is(err, errUsage) || !strings.Contains(out.String(), "Usage: lpadmin") {
		t.Fatalf("no arguments: %v", err)
	}
	if err := tool["cancel"].Run([]string{"12", "13"}, &out); err != nil || len(f.asked) != 5 {
		t.Fatalf("%v, asked %d", err, len(f.asked))
	}
	if err := tool["cancel"].Run([]string{"twelve"}, &out); err == nil {
		t.Fatal("a word was taken for a job's number")
	}
	if err := tool["cancel"].Run(nil, &out); !errors.Is(err, errUsage) {
		t.Fatal("cancel with no job")
	}
}

func TestTheFourToolsAreTheProgramsNames(t *testing.T) {
	for _, name := range []string{"lp", "lpstat", "lpadmin", "cancel"} {
		if _, ok := toolsOf(&client{})[name]; !ok {
			t.Errorf("no tool %s", name)
		}
	}
	c := &client{server: "h:1"}
	if c.printerURI("") != "ipp://h:1/" || orElse("", "x") != "x" || orElse("a", "x") != "a" {
		t.Fatal("small helpers")
	}
}
