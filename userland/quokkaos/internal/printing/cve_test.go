package printing

// The print service against being worn out (CLAUDE.md, Rule 25): one
// program must not be able to fill the disk or the queue.

import (
	"bytes"
	"errors"
	"strings"
	"testing"
)

func TestNoMoreJobsWaitThanTheQueueHolds(t *testing.T) {
	e := newEverything() // nobody runs the worker: every job waits
	for i := 0; i < MaxJobs; i++ {
		if _, err := e.service.Submit(Ticket{}, strings.NewReader("x")); err != nil {
			t.Fatalf("job %d: %v", i, err)
		}
	}
	if _, err := e.service.Submit(Ticket{}, strings.NewReader("x")); !errors.Is(err, ErrQueueFull) {
		t.Fatalf("a job too many: %v", err)
	}
	if e.spool.kept() != MaxJobs {
		t.Fatalf("%d documents are kept for %d jobs", e.spool.kept(), MaxJobs)
	}
}

// endless is a document that never ends.
type endless struct{}

func (endless) Read(p []byte) (int, error) { return len(p), nil }

func TestADocumentWithoutEndIsRefusedAndNotKept(t *testing.T) {
	e := newEverything()
	if _, err := e.service.Submit(Ticket{}, endless{}); !errors.Is(err, ErrTooLarge) {
		t.Fatalf("an endless document: %v", err)
	}
	if e.spool.kept() != 0 || len(e.service.Jobs()) != 0 {
		t.Fatal("a refused document left a job or a file")
	}
}

func TestEndedJobsAreForgottenBeyondTheOnesKept(t *testing.T) {
	e := newEverything()
	for i := 0; i < KeptJobs+20; i++ {
		job, _ := e.service.Submit(Ticket{}, bytes.NewReader([]byte("x")))
		_ = e.service.Cancel(job.ID)
	}
	s := e.service.(*service)
	s.next()
	if got := len(e.service.Jobs()); got != KeptJobs {
		t.Fatalf("%d ended jobs are remembered", got)
	}
}
