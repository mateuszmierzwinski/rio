package printing

import (
	"context"
	"io"
	"sort"
	"sync"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

const (
	askEvery   = 2 * time.Second  // how often a printer is asked how its job stands
	askLongest = 10 * time.Minute // after which a job that has not ended is taken as handed over
	idleWait   = 500 * time.Millisecond
)

// Parts is what a service is made of.
type Parts struct {
	Transport Transport
	Store     Store
	Spool     Spool
	Clock     Clock
	Drivers   map[string]Driver
}

// service is the print service: printers, jobs, and one worker that sends
// the jobs in the order they came.
type service struct {
	parts Parts

	mu         sync.Mutex // protects everything below
	printers   []Printer
	defaultOne string
	jobs       []Job
	nextJob    int
	requests   uint32
}

// New makes a service with the printers its store has.
func New(parts Parts) (Service, error) {
	printers, def, err := parts.Store.Load()
	if err != nil {
		return nil, err
	}
	return &service{parts: parts, printers: printers, defaultOne: def, nextJob: 1}, nil
}

// Printers gives the printers by name, and the default one's name.
func (s *service) Printers() ([]Printer, string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	out := append([]Printer(nil), s.printers...)
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out, s.defaultOne
}

// find gives a printer's place; the lock is held by the caller.
func (s *service) find(name string) int {
	for i, p := range s.printers {
		if p.Name == name {
			return i
		}
	}
	return -1
}

// AddPrinter adds a printer, or changes the one of that name. The first printer is the default.
func (s *service) AddPrinter(p Printer) error {
	if p.Driver == "" {
		p.Driver = DriverEverywhere
	}
	if err := checkPrinter(p, s.parts.Drivers); err != nil {
		return err
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if at := s.find(p.Name); at >= 0 {
		s.printers[at] = p
	} else if len(s.printers) >= MaxPrinters {
		return ErrQueueFull
	} else {
		s.printers = append(s.printers, p)
	}
	if s.defaultOne == "" {
		s.defaultOne = p.Name
	}
	return s.parts.Store.Save(s.printers, s.defaultOne)
}

// checkPrinter says what is wrong with a printer as it was given.
func checkPrinter(p Printer, drivers map[string]Driver) error {
	if !ValidName(p.Name) {
		return ErrBadName
	}
	if !ValidURI(p.URI) {
		return ErrBadURI
	}
	if _, ok := drivers[p.Driver]; !ok {
		return ErrNoDriver
	}
	return nil
}

// DeletePrinter forgets a printer; when it was the default, the first one left is.
func (s *service) DeletePrinter(name string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	at := s.find(name)
	if at < 0 {
		return ErrNoPrinter
	}
	s.printers = append(s.printers[:at], s.printers[at+1:]...)
	if s.defaultOne == name {
		s.defaultOne = ""
		if len(s.printers) > 0 {
			s.defaultOne = s.printers[0].Name
		}
	}
	return s.parts.Store.Save(s.printers, s.defaultOne)
}

// SetDefault makes a printer the one jobs go to when none is named.
func (s *service) SetDefault(name string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.find(name) < 0 {
		return ErrNoPrinter
	}
	s.defaultOne = name
	return s.parts.Store.Save(s.printers, s.defaultOne)
}

// printer gives a printer by name, the default one for no name.
func (s *service) printer(name string) (Printer, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if name == "" {
		name = s.defaultOne
	}
	at := s.find(name)
	if at < 0 {
		return Printer{}, ErrNoPrinter
	}
	return s.printers[at], nil
}

// nextRequest numbers the requests sent to printers.
func (s *service) nextRequest() uint32 {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.requests++
	return s.requests
}

// Ask asks a printer what it takes and how it is.
func (s *service) Ask(ctx context.Context, name string) (Capabilities, error) {
	p, err := s.printer(name)
	if err != nil {
		return Capabilities{}, err
	}
	return s.ask(ctx, p)
}

func (s *service) ask(ctx context.Context, p Printer) (Capabilities, error) {
	answer, err := s.parts.Transport.Do(ctx, p.URI, AttributesRequest(p.URI, s.nextRequest()), nil)
	if err != nil {
		return Capabilities{}, err
	}
	if answer.Code >= ipp.StatusBadRequest {
		return Capabilities{}, ErrPrinterSaidNo
	}
	return CapabilitiesOf(answer), nil
}

// waiting counts the jobs that have not ended; the lock is held by the caller.
func (s *service) waiting() int {
	n := 0
	for _, j := range s.jobs {
		if j.State < ipp.JobCanceled {
			n++
		}
	}
	return n
}

// Submit takes a document for a printer: it is kept, and waits its turn.
func (s *service) Submit(t Ticket, document io.Reader) (Job, error) {
	p, err := s.printer(t.Printer)
	if err != nil {
		return Job{}, err
	}
	s.mu.Lock()
	if s.waiting() >= MaxJobs {
		s.mu.Unlock()
		return Job{}, ErrQueueFull
	}
	id := s.nextJob
	s.nextJob++
	s.mu.Unlock()
	size, err := s.parts.Spool.Put(id, document, MaxDocumentBytes)
	if err != nil {
		s.parts.Spool.Remove(id)
		return Job{}, err
	}
	job := Job{ID: id, Printer: p.Name, User: printable(t.User), Title: printable(t.Title), Format: t.Format,
		Bytes: size, State: ipp.JobPending, Created: s.parts.Clock.Now()}
	s.mu.Lock()
	defer s.mu.Unlock()
	s.jobs = append(s.jobs, job)
	return job, nil
}

// Jobs gives the jobs, oldest first: the waiting ones and the last ended ones.
func (s *service) Jobs() []Job {
	s.mu.Lock()
	defer s.mu.Unlock()
	return append([]Job(nil), s.jobs...)
}

// Job gives one job.
func (s *service) Job(id int) (Job, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, j := range s.jobs {
		if j.ID == id {
			return j, nil
		}
	}
	return Job{}, ErrNoJob
}

// set changes a job's state and what is said of it; an ended job keeps its state.
func (s *service) set(id int, state int32, said string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	for i := range s.jobs {
		if s.jobs[i].ID != id || s.jobs[i].State >= ipp.JobCanceled {
			continue
		}
		s.jobs[i].State, s.jobs[i].Said = state, said
		if state >= ipp.JobCanceled {
			s.jobs[i].Ended = s.parts.Clock.Now()
		}
	}
}

// Cancel ends a job that has not ended. One already at the printer is not called back.
func (s *service) Cancel(id int) error {
	j, err := s.Job(id)
	if err != nil {
		return err
	}
	if j.State >= ipp.JobCanceled {
		return ErrJobDone
	}
	s.set(id, ipp.JobCanceled, "canceled")
	s.parts.Spool.Remove(id)
	return nil
}

// next gives the oldest job that waits, and forgets ended jobs beyond the ones kept.
func (s *service) next() (Job, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	for len(s.jobs) > KeptJobs && s.jobs[0].State >= ipp.JobCanceled {
		s.jobs = s.jobs[1:]
	}
	for _, j := range s.jobs {
		if j.State == ipp.JobPending {
			return j, true
		}
	}
	return Job{}, false
}

// Run sends the waiting jobs, one at a time, until the context ends. It is
// the service's one worker: whoever starts the service runs it in a
// goroutine of their own and ends it by ending the context.
func (s *service) Run(ctx context.Context) {
	for ctx.Err() == nil {
		job, ok := s.next()
		if !ok {
			s.parts.Clock.Sleep(ctx, idleWait)
			continue
		}
		s.set(job.ID, ipp.JobProcessing, "sending")
		state, said := s.send(ctx, job)
		s.set(job.ID, state, said)
		s.parts.Spool.Remove(job.ID)
	}
}
