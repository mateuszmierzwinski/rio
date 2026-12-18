package ftp

import (
	"errors"
	"io"
	"net"
	"sync"
	"sync/atomic"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// transfer is one running data transfer as the control loop sees it: done
// closes when its goroutine has replied, abort cuts it short.
type transfer struct {
	done    chan struct{}
	aborted atomic.Bool
	mu      sync.Mutex // protects conn
	conn    net.Conn
	opener  dataOpener
}

// newTransfer is a transfer about to open its data connection through opener.
func newTransfer(opener dataOpener) *transfer {
	return &transfer{done: make(chan struct{}), opener: opener}
}

// attach records the open data connection, or closes it at once when the
// transfer was aborted while it was being opened.
func (x *transfer) attach(c net.Conn) bool {
	x.mu.Lock()
	defer x.mu.Unlock()
	if x.aborted.Load() {
		_ = c.Close()
		return false
	}
	x.conn = c
	return true
}

// abort marks the transfer aborted and closes whatever it is blocked on: the
// data connection, or the passive listener it is still accepting on.
func (x *transfer) abort() {
	x.aborted.Store(true)
	x.mu.Lock()
	defer x.mu.Unlock()
	if x.conn != nil {
		_ = x.conn.Close()
	}
	x.opener.close()
}

// startTransfer replies 150 and runs job over the prepared data connection
// in a goroutine owned by the session (tracked by s.wg). It ends when the
// bytes are moved, the data connection fails or stalls past DataTimeout, or
// ABOR/shutdown closes it; it sends the final reply itself.
func (s *session) startTransfer(job dataJob) {
	opener := s.takeData()
	if opener == nil {
		_ = job.finish(false)
		s.reply(425, msgNoData)
		return
	}
	s.reply(150, msgOpening)
	x := newTransfer(opener)
	s.xfer = x
	s.wg.Add(1)
	go func() {
		defer s.wg.Done()
		defer close(x.done)
		s.runTransfer(x, job)
	}()
}

// runTransfer opens the data connection, moves the bytes and replies.
func (s *session) runTransfer(x *transfer, job dataJob) {
	defer x.opener.close()
	conn, err := x.opener.open(s.ctx)
	if err != nil || !x.attach(conn) {
		s.finishTransfer(x, job, errDataOpen)
		return
	}
	err = job.transfer(&deadlineConn{Conn: conn, timeout: s.cfg.DataTimeout})
	_ = conn.Close()
	s.finishTransfer(x, job, err)
}

// finishTransfer commits or discards the job and sends the final reply.
func (s *session) finishTransfer(x *transfer, job dataJob, err error) {
	aborted := x.aborted.Load()
	ferr := job.finish(err == nil && !aborted)
	switch {
	case aborted:
		s.reply(426, msgAborted)
	case errors.Is(err, errLocal) || errors.Is(err, errDataOpen):
		s.replyError(err)
	case err != nil:
		s.reply(426, msgAborted)
	case ferr != nil:
		s.replyError(ferr)
	default:
		s.reply(226, msgComplete)
	}
}

// transferActive reports whether a transfer goroutine is still running.
func (s *session) transferActive() bool {
	if s.xfer == nil {
		return false
	}
	select {
	case <-s.xfer.done:
		return false
	default:
		return true
	}
}

// awaitTransfer waits for a running transfer to finish on its own.
func (s *session) awaitTransfer() {
	if s.xfer != nil {
		<-s.xfer.done
		s.xfer = nil
	}
}

// abortTransfer cuts a running transfer short and waits for its 426,
// reporting whether there was one to abort.
func (s *session) abortTransfer() bool {
	if !s.transferActive() {
		s.awaitTransfer()
		return false
	}
	s.xfer.abort()
	s.awaitTransfer()
	return true
}

// sendJob sends a reader's bytes to the client (RETR, listings).
type sendJob struct {
	r      io.Reader
	closer io.Closer
}

func (j *sendJob) transfer(conn io.ReadWriter) error {
	_, err := io.Copy(conn, &localReader{r: j.r})
	return err
}

func (j *sendJob) finish(bool) error {
	if j.closer != nil {
		return j.closer.Close()
	}
	return nil
}

// recvJob writes what the client sends into a file (STOR, APPE).
type recvJob struct {
	w fsys.WriteFile
}

func (j *recvJob) transfer(conn io.ReadWriter) error {
	_, err := io.Copy(&localWriter{w: j.w}, conn)
	return err
}

// finish commits the file when the client's bytes all arrived; otherwise
// Abort discards a Create and keeps what an Append wrote (so it resumes).
func (j *recvJob) finish(ok bool) error {
	if ok {
		return j.w.Close()
	}
	return j.w.Abort()
}

// localReader tags a file's read errors as the local side's.
type localReader struct{ r io.Reader }

func (l *localReader) Read(p []byte) (int, error) {
	n, err := l.r.Read(p)
	if err != nil && err != io.EOF {
		return n, wrapLocal(err)
	}
	return n, err
}

// localWriter tags a file's write errors as the local side's.
type localWriter struct{ w io.Writer }

func (l *localWriter) Write(p []byte) (int, error) {
	n, err := l.w.Write(p)
	return n, wrapLocal(err)
}

// deadlineConn re-arms a deadline before every read and write, so a data
// connection that stalls is cut off while a slow but moving one is not.
type deadlineConn struct {
	net.Conn
	timeout time.Duration
}

func (d *deadlineConn) Read(p []byte) (int, error) {
	_ = d.SetReadDeadline(time.Now().Add(d.timeout))
	return d.Conn.Read(p)
}

func (d *deadlineConn) Write(p []byte) (int, error) {
	_ = d.SetWriteDeadline(time.Now().Add(d.timeout))
	return d.Conn.Write(p)
}
