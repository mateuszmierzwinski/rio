package api

import (
	"io"
	"net/http"
	"time"
)

// transferStall is how long a transfer may make no progress. Large files
// take as long as they take, so a transfer has no total deadline — but each
// read or write must move within this, so a client that stops reading (or
// trickles a byte a minute) is cut off rather than holding a goroutine.
var transferStall = 60 * time.Second // a variable only so a test can make it short

// progressWriter is a ResponseWriter whose write deadline moves forward
// with every write.
type progressWriter struct {
	http.ResponseWriter
	rc *http.ResponseController
}

// newProgressWriter wraps w.
func newProgressWriter(w http.ResponseWriter) *progressWriter {
	return &progressWriter{ResponseWriter: w, rc: http.NewResponseController(w)}
}

func (p *progressWriter) Write(b []byte) (int, error) {
	_ = p.rc.SetWriteDeadline(time.Now().Add(transferStall))
	return p.ResponseWriter.Write(b)
}

// progressReader is a request body whose read deadline — and the
// response's write deadline — move forward with every read. Both, because
// what is read is written to the disk before the next read: on a slow card
// an 8 MiB chunk takes longer to store than one stall, and a write deadline
// set once at the start expired before the answer could be sent (the
// client saw the connection close with no response).
type progressReader struct {
	body io.Reader
	rc   *http.ResponseController
}

// newProgressReader wraps r's body, answering through w.
func newProgressReader(w http.ResponseWriter, r *http.Request) io.Reader {
	rc := http.NewResponseController(w)
	_ = rc.SetWriteDeadline(time.Now().Add(transferStall))
	return &progressReader{body: r.Body, rc: rc}
}

func (p *progressReader) Read(b []byte) (int, error) {
	next := time.Now().Add(transferStall)
	_ = p.rc.SetReadDeadline(next)
	_ = p.rc.SetWriteDeadline(next)
	return p.body.Read(b)
}

// extendAnswer gives the response one more stall to be written, for a
// handler that has finished a long store (the last read was long ago).
func extendAnswer(w http.ResponseWriter) {
	_ = http.NewResponseController(w).SetWriteDeadline(time.Now().Add(transferStall))
}
