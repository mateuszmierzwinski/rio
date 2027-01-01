package main

import (
	"bytes"
	"context"
	"image"
	"image/png"
	"io"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/printing"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/raster"
)

// standIn is a printer on the network: an HTTP server that answers IPP as
// a printer without a driver does, and keeps what it was sent.
type standIn struct {
	mu    sync.Mutex
	got   []byte
	gotAs string
}

func (p *standIn) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	request, err := ipp.Decode(r.Body)
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	answer := ipp.NewResponse(request, ipp.StatusOK)
	switch request.Code {
	case ipp.OpGetPrinterAttributes:
		answer.Add(ipp.TagPrinter, "document-format-supported", ipp.Strings(ipp.TagMimeType, raster.MimePWG, "image/jpeg")...)
		answer.Add(ipp.TagPrinter, "pwg-raster-document-resolution-supported", ipp.Resolution(300, 300))
		answer.Add(ipp.TagPrinter, "printer-make-and-model", ipp.String(ipp.TagText, "Stand-in 3000"))
	case ipp.OpPrintJob:
		p.mu.Lock()
		p.got, _ = io.ReadAll(r.Body)
		p.gotAs = request.Text("document-format")
		p.mu.Unlock()
		answer.Add(ipp.TagJob, "job-id", ipp.Integer(5))
	case ipp.OpGetJobAttributes:
		answer.Add(ipp.TagJob, "job-state", ipp.Enum(ipp.JobCompleted))
		answer.Add(ipp.TagJob, "job-state-reasons", ipp.String(ipp.TagKeyword, "job-completed-successfully"))
	}
	w.Header().Set("Content-Type", "application/ipp")
	_, _ = w.Write(answer.Encode())
}

type fixedToken string

func (f fixedToken) Token() string { return string(f) }

// house is the whole service on a stand-in printer: its door as a test
// server, its files in a directory of the test's.
type house struct {
	door    *httptest.Server
	printer *standIn
	dir     string
}

func newHouse(t *testing.T) *house {
	t.Helper()
	gin.SetMode(gin.TestMode)
	h := &house{printer: &standIn{}, dir: t.TempDir()}
	network := httptest.NewServer(h.printer)
	t.Cleanup(network.Close)
	service, err := printing.New(printing.Parts{
		Transport: newTransport(), Store: fileStore{path: filepath.Join(h.dir, "printers.conf")},
		Spool: dirSpool{dir: filepath.Join(h.dir, "spool")}, Clock: wallClock{}, Drivers: printing.Drivers(),
	})
	if err != nil {
		t.Fatal(err)
	}
	if err := service.AddPrinter(printing.Printer{Name: "desk", URI: network.URL + "/ipp/print"}); err != nil {
		t.Fatal(err)
	}
	ctx, stop := context.WithCancel(context.Background())
	t.Cleanup(stop)
	go service.Run(ctx)
	router := gin.New()
	newController(operationsOf(service), fixedToken("the-word")).plug(router)
	h.door = httptest.NewServer(router)
	t.Cleanup(h.door.Close)
	return h
}

// ask posts an IPP request at the door, with the administrator's word when one is given.
func (h *house) ask(t *testing.T, request ipp.Message, document []byte, word string) ipp.Message {
	t.Helper()
	post, _ := http.NewRequest(http.MethodPost, h.door.URL+"/", bytes.NewReader(append(request.Encode(), document...)))
	post.Header.Set("Content-Type", "application/ipp")
	if word != "" {
		post.Header.Set("Authorization", "Local "+word)
	}
	answer, err := http.DefaultClient.Do(post)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = answer.Body.Close() }()
	m, err := ipp.Decode(answer.Body)
	if err != nil {
		t.Fatalf("the answer is not IPP: %v", err)
	}
	return m
}

func about(op uint16, printer string) ipp.Message {
	m := ipp.NewRequest(op, 1)
	m.Add(ipp.TagOperation, "printer-uri", ipp.String(ipp.TagURI, "ipp://localhost/printers/"+printer))
	return m
}

func aPNG() []byte {
	var b bytes.Buffer
	_ = png.Encode(&b, image.NewGray(image.Rect(0, 0, 16, 16)))
	return b.Bytes()
}

func TestAPictureHandedInAtTheDoorReachesThePrinterAsRaster(t *testing.T) {
	h := newHouse(t)
	request := about(ipp.OpPrintJob, "desk")
	request.Add(ipp.TagOperation, "job-name", ipp.String(ipp.TagName, "a test"))
	answer := h.ask(t, request, aPNG(), "")
	id, err := answer.Number("job-id")
	if answer.Code != ipp.StatusOK || err != nil || id != 1 || !strings.HasSuffix(answer.Text("job-uri"), "/jobs/1") {
		t.Fatalf("handed in: %+v", answer)
	}
	for began := time.Now(); time.Since(began) < 5*time.Second; time.Sleep(5 * time.Millisecond) {
		job := ipp.NewRequest(ipp.OpGetJobAttributes, 2)
		job.Add(ipp.TagOperation, "job-uri", ipp.String(ipp.TagURI, answer.Text("job-uri")))
		if state, _ := h.ask(t, job, nil, "").Number("job-state"); state == ipp.JobCompleted {
			break
		}
	}
	h.printer.mu.Lock()
	defer h.printer.mu.Unlock()
	if h.printer.gotAs != raster.MimePWG || !bytes.HasPrefix(h.printer.got, []byte("RaS2PwgRaster")) {
		t.Fatalf("the printer got %q, %d bytes", h.printer.gotAs, len(h.printer.got))
	}
	done := ipp.NewRequest(ipp.OpGetJobs, 3)
	done.Add(ipp.TagOperation, "which-jobs", ipp.String(ipp.TagKeyword, "completed"))
	if list := h.ask(t, done, nil, ""); list.Text("job-name") != "a test" {
		t.Fatalf("ended jobs: %+v", list)
	}
}

func TestThePrintersAreDescribedWithWhatThePrinterSays(t *testing.T) {
	h := newHouse(t)
	one := h.ask(t, about(ipp.OpGetPrinterAttributes, "desk"), nil, "")
	if one.Code != ipp.StatusOK || one.Text("printer-name") != "desk" || one.Text("printer-info") != "Stand-in 3000" {
		t.Fatalf("%+v", one)
	}
	if all := h.ask(t, ipp.NewRequest(ipp.OpCupsGetPrinters, 1), nil, ""); all.Text("printer-name") != "desk" {
		t.Fatalf("%+v", all)
	}
	if def := h.ask(t, ipp.NewRequest(ipp.OpCupsGetDefault, 1), nil, ""); def.Text("printer-name") != "desk" {
		t.Fatalf("%+v", def)
	}
	if none := h.ask(t, about(ipp.OpGetPrinterAttributes, "attic"), nil, ""); none.Code != ipp.StatusNotFound {
		t.Fatalf("a printer that is none: %#x", none.Code)
	}
	if ok := h.ask(t, about(ipp.OpValidateJob, "desk"), nil, ""); ok.Code != ipp.StatusOK {
		t.Fatalf("validate: %#x", ok.Code)
	}
	if no := h.ask(t, about(ipp.OpValidateJob, "attic"), nil, ""); no.Code != ipp.StatusNotFound {
		t.Fatalf("validate for no printer: %#x", no.Code)
	}
}

func TestPrintersAreTheAdministratorsToChange(t *testing.T) {
	h := newHouse(t)
	add := about(ipp.OpCupsAddPrinter, "attic")
	add.Add(ipp.TagPrinter, "device-uri", ipp.String(ipp.TagURI, "ipp://attic.example/ipp/print"))
	add.Add(ipp.TagPrinter, "ppd-name", ipp.String(ipp.TagName, "everywhere"))
	for _, word := range []string{"", "a-guess", "the-wor"} {
		if answer := h.ask(t, add, nil, word); answer.Code != ipp.StatusForbidden {
			t.Fatalf("added with the word %q: %#x", word, answer.Code)
		}
	}
	if answer := h.ask(t, add, nil, "the-word"); answer.Code != ipp.StatusOK {
		t.Fatalf("the administrator was refused: %#x %s", answer.Code, answer.Text("status-message"))
	}
	if answer := h.ask(t, about(ipp.OpCupsSetDefault, "attic"), nil, ""); answer.Code != ipp.StatusForbidden {
		t.Fatalf("default chosen by anybody: %#x", answer.Code)
	}
	if answer := h.ask(t, about(ipp.OpCupsSetDefault, "attic"), nil, "the-word"); answer.Code != ipp.StatusOK {
		t.Fatalf("default: %#x", answer.Code)
	}
	if answer := h.ask(t, about(ipp.OpCupsDeletePrinter, "attic"), nil, ""); answer.Code != ipp.StatusForbidden {
		t.Fatalf("removed by anybody: %#x", answer.Code)
	}
	if answer := h.ask(t, about(ipp.OpCupsDeletePrinter, "attic"), nil, "the-word"); answer.Code != ipp.StatusOK {
		t.Fatalf("removed: %#x", answer.Code)
	}
	bad := about(ipp.OpCupsAddPrinter, "x")
	bad.Add(ipp.TagPrinter, "device-uri", ipp.String(ipp.TagURI, "file:///etc/passwd"))
	if answer := h.ask(t, bad, nil, "the-word"); answer.Code != ipp.StatusAttributes {
		t.Fatalf("a file for a printer: %#x", answer.Code)
	}
}

func TestWhatIsNotIPPOrNotKnownIsAnsweredWithoutHarm(t *testing.T) {
	h := newHouse(t)
	plain, _ := http.Post(h.door.URL+"/", "text/plain", strings.NewReader("hello"))
	if plain.StatusCode != http.StatusBadRequest {
		t.Fatalf("plain text: HTTP %d", plain.StatusCode)
	}
	broken, _ := http.Post(h.door.URL+"/printers/desk", "application/ipp", strings.NewReader("\x02\x00\x00"))
	if broken.StatusCode != http.StatusBadRequest {
		t.Fatalf("half a request: HTTP %d", broken.StatusCode)
	}
	got, _ := http.Get(h.door.URL + "/admin/conf/printers.conf")
	if got.StatusCode != http.StatusNotFound {
		t.Fatalf("a file asked of the door: HTTP %d", got.StatusCode)
	}
	if answer := h.ask(t, ipp.NewRequest(0x4027, 1), nil, "the-word"); answer.Code != ipp.StatusOperationNotKnown {
		t.Fatalf("an operation that is none: %#x", answer.Code)
	}
	cancel := ipp.NewRequest(ipp.OpCancelJob, 1)
	cancel.Add(ipp.TagOperation, "job-uri", ipp.String(ipp.TagURI, "ipp://localhost/jobs/../../etc"))
	if answer := h.ask(t, cancel, nil, ""); answer.Code != ipp.StatusNotFound {
		t.Fatalf("a job that is a path: %#x", answer.Code)
	}
}
