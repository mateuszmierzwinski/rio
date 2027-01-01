package printing

import (
	"bytes"
	"context"
	"errors"
	"io"
	"sync"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/raster"
)

// fakePrinter is a printer at the other end of the transport: it says what
// it takes, keeps what it was sent, and ends a job after it was asked twice.
type fakePrinter struct {
	mu       sync.Mutex
	formats  []string
	down     bool
	refuse   bool
	got      []byte
	gotAs    string
	asked    int
	requests []uint16
}

func (p *fakePrinter) Do(_ context.Context, _ string, request ipp.Message, document io.Reader) (ipp.Message, error) {
	p.mu.Lock()
	defer p.mu.Unlock()
	p.requests = append(p.requests, request.Code)
	if p.down {
		return ipp.Message{}, errors.New("no route to the printer")
	}
	answer := ipp.NewResponse(request, ipp.StatusOK)
	switch request.Code {
	case ipp.OpGetPrinterAttributes:
		answer.Add(ipp.TagPrinter, "document-format-supported", ipp.Strings(ipp.TagMimeType, p.formats...)...)
		answer.Add(ipp.TagPrinter, "pwg-raster-document-resolution-supported", ipp.Resolution(600, 600), ipp.Resolution(300, 300))
		answer.Add(ipp.TagPrinter, "pwg-raster-document-type-supported", ipp.Strings(ipp.TagKeyword, "sgray_8", "srgb_8")...)
		answer.Add(ipp.TagPrinter, "printer-make-and-model", ipp.String(ipp.TagText, "Stand-in\x07 Printer"))
		answer.Add(ipp.TagPrinter, "printer-state", ipp.Enum(ipp.PrinterIdle))
	case ipp.OpPrintJob:
		if p.refuse {
			return ipp.NewResponse(request, ipp.StatusDocumentFormat), nil
		}
		p.got, _ = io.ReadAll(document)
		p.gotAs = request.Text("document-format")
		answer.Add(ipp.TagJob, "job-id", ipp.Integer(77))
	case ipp.OpGetJobAttributes:
		p.asked++
		state := ipp.JobProcessing
		if p.asked >= 2 {
			state = ipp.JobCompleted
		}
		answer.Add(ipp.TagJob, "job-state", ipp.Enum(state))
		answer.Add(ipp.TagJob, "job-state-reasons", ipp.String(ipp.TagKeyword, "job-completed-successfully"))
	}
	return answer, nil
}

func (p *fakePrinter) sent() ([]byte, string) {
	p.mu.Lock()
	defer p.mu.Unlock()
	return p.got, p.gotAs
}

// memoryStore keeps the printers in memory.
type memoryStore struct {
	printers []Printer
	def      string
	saves    int
	broken   bool
}

func (m *memoryStore) Load() ([]Printer, string, error) {
	if m.broken {
		return nil, "", errors.New("the file cannot be read")
	}
	return m.printers, m.def, nil
}

func (m *memoryStore) Save(printers []Printer, def string) error {
	m.printers, m.def = append([]Printer(nil), printers...), def
	m.saves++
	return nil
}

// work is a buffer that can be written, then read from its beginning.
type work struct {
	bytes.Buffer
	reader *bytes.Reader
}

func (w *work) Seek(offset int64, whence int) (int64, error) {
	w.reader = bytes.NewReader(w.Bytes())
	return w.reader.Seek(offset, whence)
}

func (w *work) Read(p []byte) (int, error) {
	if w.reader == nil {
		w.reader = bytes.NewReader(w.Bytes())
	}
	return w.reader.Read(p)
}

type closer struct{ *bytes.Reader }

func (closer) Close() error { return nil }

// memorySpool keeps documents in memory.
type memorySpool struct {
	mu        sync.Mutex
	documents map[int][]byte
}

func (s *memorySpool) Put(job int, document io.Reader, most int64) (int64, error) {
	b, _ := io.ReadAll(io.LimitReader(document, most+1))
	if int64(len(b)) > most {
		return 0, ErrTooLarge
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.documents == nil {
		s.documents = map[int][]byte{}
	}
	s.documents[job] = b
	return int64(len(b)), nil
}

func (s *memorySpool) Open(job int) (io.ReadSeekCloser, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	b, ok := s.documents[job]
	if !ok {
		return nil, ErrNoJob
	}
	return closer{bytes.NewReader(b)}, nil
}

func (s *memorySpool) Work(int) (io.ReadWriteSeeker, func(), error) { return &work{}, func() {}, nil }

func (s *memorySpool) Remove(job int) {
	s.mu.Lock()
	defer s.mu.Unlock()
	delete(s.documents, job)
}

func (s *memorySpool) kept() int {
	s.mu.Lock()
	defer s.mu.Unlock()
	return len(s.documents)
}

// quickClock is a clock whose waits take no time but let other goroutines run.
type quickClock struct {
	mu  sync.Mutex
	now time.Time
}

func (c *quickClock) Now() time.Time {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.now
}

func (c *quickClock) Sleep(ctx context.Context, d time.Duration) {
	c.mu.Lock()
	c.now = c.now.Add(d)
	c.mu.Unlock()
	select {
	case <-ctx.Done():
	case <-time.After(time.Millisecond):
	}
}

// everything is a service on fakes, with a printer named "desk" that takes PWG raster and JPEG.
type everything struct {
	service Service
	printer *fakePrinter
	store   *memoryStore
	spool   *memorySpool
}

func newEverything() *everything {
	e := &everything{
		printer: &fakePrinter{formats: []string{raster.MimePWG, FormatJPEG, "not a media type", "APPLICATION/EVIL"}},
		store:   &memoryStore{}, spool: &memorySpool{},
	}
	e.service, _ = New(Parts{Transport: e.printer, Store: e.store, Spool: e.spool, Clock: &quickClock{}, Drivers: Drivers()})
	_ = e.service.AddPrinter(Printer{Name: "desk", URI: "ipp://printer.example/ipp/print"})
	return e
}
