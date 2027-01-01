package printing

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

// send takes one job to its printer and stays with it until the printer
// says it ended: the state the job ends in, and a word on why.
func (s *service) send(ctx context.Context, job Job) (int32, string) {
	p, err := s.printer(job.Printer)
	if err != nil {
		return ipp.JobAborted, "the printer is not known any more"
	}
	caps, err := s.ask(ctx, p)
	if err != nil {
		return ipp.JobAborted, "the printer did not answer"
	}
	work, done, err := s.parts.Spool.Work(job.ID)
	if err != nil {
		return ipp.JobAborted, "no room to prepare the document"
	}
	defer done()
	format, err := s.convert(job, p, caps, work)
	if err != nil {
		return ipp.JobAborted, "the printer takes no format this document can be sent as"
	}
	answer, err := s.parts.Transport.Do(ctx, p.URI, PrintRequest(p.URI, s.nextRequest(), job, format), work)
	if err != nil {
		return ipp.JobAborted, "the printer did not take the document"
	}
	if answer.Code >= ipp.StatusBadRequest {
		return ipp.JobAborted, "the printer refused the document"
	}
	printerJob, err := answer.Number("job-id")
	if err != nil {
		return ipp.JobCompleted, "handed to the printer"
	}
	return s.follow(ctx, p, printerJob)
}

// convert runs the printer's driver over the job's document into the work
// file, and leaves the work file at its beginning.
func (s *service) convert(job Job, p Printer, caps Capabilities, work io.ReadWriteSeeker) (string, error) {
	document, err := s.parts.Spool.Open(job.ID)
	if err != nil {
		return "", err
	}
	defer func() { _ = document.Close() }()
	format, err := s.parts.Drivers[p.Driver].Convert(document, job.Format, caps, work)
	if err != nil {
		return "", err
	}
	_, err = work.Seek(0, io.SeekStart)
	return format, err
}

// follow asks the printer about its job until it ends, the job here is
// canceled, or it has taken longer than any page does.
func (s *service) follow(ctx context.Context, p Printer, printerJob int32) (int32, string) {
	began := s.parts.Clock.Now()
	for ctx.Err() == nil && s.parts.Clock.Now().Sub(began) < askLongest {
		answer, err := s.parts.Transport.Do(ctx, p.URI, JobRequest(p.URI, s.nextRequest(), printerJob), nil)
		if err == nil {
			if state, _ := answer.Number("job-state"); state >= ipp.JobCanceled {
				return state, ending(answer)
			}
		}
		s.parts.Clock.Sleep(ctx, askEvery)
	}
	return ipp.JobCompleted, "handed to the printer"
}

// ending is what a printer says of a job that ended: its own line when it
// gives one, else its reasons.
func ending(answer ipp.Message) string {
	if said := printable(answer.Text("job-state-message")); said != "" {
		return said
	}
	return printable(answer.Text("job-state-reasons"))
}
