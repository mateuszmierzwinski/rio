package printing

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"image"
	"image/color"
	"image/png"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/raster"
)

// aPicture is a small PNG picture with colour in it.
func aPicture() []byte {
	picture := image.NewRGBA(image.Rect(0, 0, 40, 20))
	for x := 0; x < 40; x++ {
		picture.Set(x, 10, color.RGBA{R: 255, A: 255})
	}
	var b bytes.Buffer
	_ = png.Encode(&b, picture)
	return b.Bytes()
}

// ended waits for a job to end and gives it.
func ended(t *testing.T, s Service, id int) Job {
	t.Helper()
	for began := time.Now(); time.Since(began) < 5*time.Second; time.Sleep(time.Millisecond) {
		if j, _ := s.Job(id); j.State >= ipp.JobCanceled {
			return j
		}
	}
	t.Fatal("the job never ended")
	return Job{}
}

func run(t *testing.T, s Service) {
	t.Helper()
	ctx, stop := context.WithCancel(context.Background())
	t.Cleanup(stop)
	go s.Run(ctx)
}

func TestAPictureIsSentAsRasterAndFollowedUntilThePrinterEndsIt(t *testing.T) {
	e := newEverything()
	run(t, e.service)
	job, err := e.service.Submit(Ticket{User: "matt", Title: "a picture"}, bytes.NewReader(aPicture()))
	if err != nil || job.ID != 1 || job.Printer != "desk" || job.State != ipp.JobPending {
		t.Fatalf("submitted %+v %v", job, err)
	}
	done := ended(t, e.service, job.ID)
	if done.State != ipp.JobCompleted || done.Said != "job-completed-successfully" || done.Ended.IsZero() {
		t.Fatalf("ended as %+v", done)
	}
	sent, as := e.printer.sent()
	if as != raster.MimePWG || !bytes.HasPrefix(sent, []byte("RaS2PwgRaster")) {
		t.Fatalf("sent as %q, beginning %q", as, sent[:16])
	}
	if e.spool.kept() != 0 {
		t.Fatal("the document was kept after the job ended")
	}
}

func TestADocumentThePrinterTakesIsSentAsItIs(t *testing.T) {
	e := newEverything()
	e.printer.formats = []string{FormatJPEG}
	run(t, e.service)
	jpeg := append([]byte{0xff, 0xd8, 0xff, 0xe0}, []byte("not a real picture")...)
	job, _ := e.service.Submit(Ticket{}, bytes.NewReader(jpeg))
	ended(t, e.service, job.ID)
	if sent, as := e.printer.sent(); as != FormatJPEG || !bytes.Equal(sent, jpeg) {
		t.Fatalf("sent as %q, %d bytes", as, len(sent))
	}
}

func TestAJobFailsWithAWordWhenThePrinterCannotTakeIt(t *testing.T) {
	cases := map[string]func(e *everything){
		"the printer did not answer":                               func(e *everything) { e.printer.down = true },
		"the printer refused the document":                         func(e *everything) { e.printer.refuse = true },
		"the printer takes no format this document can be sent as": func(e *everything) { e.printer.formats = []string{"application/postscript"} },
	}
	for want, arrange := range cases {
		e := newEverything()
		arrange(e)
		run(t, e.service)
		job, _ := e.service.Submit(Ticket{}, bytes.NewReader(aPicture()))
		if done := ended(t, e.service, job.ID); done.State != ipp.JobAborted || done.Said != want {
			t.Errorf("wanted %q, ended as %+v", want, done)
		}
	}
}

func TestJobsWaitInOrderAndAWaitingOneCanBeCanceled(t *testing.T) {
	e := newEverything()
	first, _ := e.service.Submit(Ticket{Title: "one"}, bytes.NewReader(aPicture()))
	second, _ := e.service.Submit(Ticket{Title: "two\x1b[31m"}, bytes.NewReader(aPicture()))
	if err := e.service.Cancel(second.ID); err != nil {
		t.Fatal(err)
	}
	if err := e.service.Cancel(second.ID); !errors.Is(err, ErrJobDone) {
		t.Fatalf("a second cancel: %v", err)
	}
	if err := e.service.Cancel(99); !errors.Is(err, ErrNoJob) {
		t.Fatalf("a job that is none: %v", err)
	}
	run(t, e.service)
	ended(t, e.service, first.ID)
	jobs := e.service.Jobs()
	if len(jobs) != 2 || jobs[0].State != ipp.JobCompleted || jobs[1].State != ipp.JobCanceled || jobs[1].Title != "two[31m" {
		t.Fatalf("jobs: %+v", jobs)
	}
	if len(e.printer.requests) == 0 {
		t.Fatal("the printer was never spoken to")
	}
}

func TestPrintersAreAddedChangedChosenAndRemoved(t *testing.T) {
	e := newEverything()
	if err := e.service.AddPrinter(Printer{Name: "attic", URI: "http://other.example:631/ipp/print", Driver: DriverRaw}); err != nil {
		t.Fatal(err)
	}
	printers, def := e.service.Printers()
	if len(printers) != 2 || printers[0].Name != "attic" || def != "desk" || printers[1].Driver != DriverEverywhere {
		t.Fatalf("printers %+v, default %q", printers, def)
	}
	if err := e.service.SetDefault("attic"); err != nil || e.store.def != "attic" {
		t.Fatalf("default: %v %q", err, e.store.def)
	}
	if err := e.service.SetDefault("nowhere"); !errors.Is(err, ErrNoPrinter) {
		t.Fatalf("a default that is none: %v", err)
	}
	if err := e.service.DeletePrinter("attic"); err != nil || e.store.def != "desk" || len(e.store.printers) != 1 {
		t.Fatalf("removed: %v %+v", err, e.store)
	}
	if err := e.service.DeletePrinter("attic"); !errors.Is(err, ErrNoPrinter) {
		t.Fatalf("removed twice: %v", err)
	}
	if _, err := e.service.Submit(Ticket{Printer: "attic"}, strings.NewReader("x")); !errors.Is(err, ErrNoPrinter) {
		t.Fatalf("a job for a printer that is gone: %v", err)
	}
}

func TestPrintersThatCannotBeAreRefused(t *testing.T) {
	e := newEverything()
	cases := map[string]struct {
		printer Printer
		want    error
	}{
		"a name with a path":    {Printer{Name: "../etc", URI: "ipp://p/ipp"}, ErrBadName},
		"no name":               {Printer{URI: "ipp://p/ipp"}, ErrBadName},
		"a file for an address": {Printer{Name: "p", URI: "file:///etc/shadow"}, ErrBadURI},
		"a password in it":      {Printer{Name: "p", URI: "ipp://me:secret@p/ipp"}, ErrBadURI},
		"no host":               {Printer{Name: "p", URI: "ipp:///ipp"}, ErrBadURI},
		"a driver that is none": {Printer{Name: "p", URI: "ipp://p/ipp", Driver: "foomatic-rip"}, ErrNoDriver},
	}
	for name, c := range cases {
		if err := e.service.AddPrinter(c.printer); !errors.Is(err, c.want) {
			t.Errorf("%s: %v, wanted %v", name, err, c.want)
		}
	}
	for i := 0; i < MaxPrinters; i++ {
		_ = e.service.AddPrinter(Printer{Name: fmt.Sprintf("p%d", i), URI: "ipp://p/ipp"})
	}
	if err := e.service.AddPrinter(Printer{Name: "onemore", URI: "ipp://p/ipp"}); !errors.Is(err, ErrQueueFull) {
		t.Fatalf("a printer too many: %v", err)
	}
}

func TestAPrinterIsAskedAndOnlyWhatIsUnderstoodIsKept(t *testing.T) {
	e := newEverything()
	caps, err := e.service.Ask(context.Background(), "")
	if err != nil {
		t.Fatal(err)
	}
	if len(caps.Formats) != 2 || !caps.Takes(raster.MimePWG) || caps.Takes("APPLICATION/EVIL") {
		t.Fatalf("formats kept: %v", caps.Formats)
	}
	if caps.Model != "Stand-in Printer" || caps.BestResolution() != 300 || !caps.Colour || caps.State != ipp.PrinterIdle {
		t.Fatalf("read: %+v", caps)
	}
	e.printer.down = true
	if _, err := e.service.Ask(context.Background(), "desk"); err == nil {
		t.Fatal("a printer that is down answered")
	}
	if _, err := e.service.Ask(context.Background(), "nowhere"); !errors.Is(err, ErrNoPrinter) {
		t.Fatalf("a printer that is none: %v", err)
	}
}

func TestAServiceWhoseStoreCannotBeReadIsNotMade(t *testing.T) {
	if _, err := New(Parts{Store: &memoryStore{broken: true}}); err == nil {
		t.Fatal("a service was made of a store that cannot be read")
	}
}
