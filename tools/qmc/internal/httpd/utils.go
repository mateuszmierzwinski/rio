package httpd

import (
	"bufio"
	"errors"
	"io"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/tools/qmc/internal/api"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// The parsing and the writing, each piece small enough to test on its own
// with no socket in sight.

// readRequest reads a request line and skips the headers, leaving the
// connection positioned at a body this server never reads.
func readRequest(r *bufio.Reader) (request, error) {
	line, err := readLine(r)
	if err != nil {
		return request{}, err
	}
	req, err := parseRequestLine(line)
	if err != nil {
		return request{}, err
	}
	return req, skipHeaders(r)
}

// readLine reads one line, bounded by the reader's own buffer: a line
// longer than MaxLine cannot be accumulated, so the bound is structural
// rather than a counter somebody has to remember to check.
func readLine(r *bufio.Reader) (string, error) {
	line, err := r.ReadSlice('\n')
	if errors.Is(err, bufio.ErrBufferFull) {
		return "", ErrLineTooLong
	}
	if err != nil {
		return "", err
	}
	return strings.TrimRight(string(line), "\r\n"), nil
}

// parseRequestLine reads "GET /v1/metrics HTTP/1.1" and refuses anything
// that is not three fields of a version it speaks.
func parseRequestLine(line string) (request, error) {
	fields := strings.Split(line, " ")
	if len(fields) != 3 {
		return request{}, ErrMalformed
	}
	req := request{method: fields[0], target: fields[1], version: fields[2]}
	if req.version != "HTTP/1.1" && req.version != "HTTP/1.0" {
		return request{}, ErrVersion
	}
	return req, nil
}

// skipHeaders reads up to the blank line that ends them, refusing a client
// that sends more than MaxHeaders of them.
func skipHeaders(r *bufio.Reader) error {
	for range MaxHeaders {
		line, err := readLine(r)
		if err != nil {
			return err
		}
		if line == "" {
			return nil
		}
	}
	return ErrTooManyHeaders
}

// pathOf is the path a target names: the query dropped, and nothing but
// printable ASCII accepted.
//
// It does not normalise. The routes are exact matches, so "/v1/../v1/
// metrics" is simply not one of them and answers 404 — which is the
// behaviour wanted, because a server that normalises a path has started
// deciding that two different requests are the same request.
func pathOf(target string) (string, error) {
	if len(target) > MaxPath || !strings.HasPrefix(target, "/") {
		return "", ErrTarget
	}
	path, _, _ := strings.Cut(target, "?")
	path, _, _ = strings.Cut(path, "#")
	if !printable(path) {
		return "", ErrTarget
	}
	return path, nil
}

// printable reports whether a text is nothing but printable ASCII. A path
// is compared, logged and shown, and a control byte in it is a terminal
// escape or a log forgery depending on where it lands.
func printable(text string) bool {
	for i := 0; i < len(text); i++ {
		if text[i] < 0x20 || text[i] > 0x7e {
			return false
		}
	}
	return true
}

// statusFor is the status a refusal deserves. A request bigger than this
// server reads is the one case that is not the client's syntax but its
// size, and saying so tells an honest client what to change.
func statusFor(err error) int {
	switch {
	case errors.Is(err, ErrLineTooLong), errors.Is(err, ErrTooManyHeaders):
		return api.StatusTooLarge
	case errors.Is(err, ErrMalformed), errors.Is(err, ErrVersion), errors.Is(err, ErrTarget):
		return api.StatusBadRequest
	}
	return api.StatusBadRequest
}

// faultBody is a refusal's document, naming only this server's own errors
// — never anything the caller sent.
func faultBody(err error) []byte {
	return []byte(`{"api":` + strconv.Itoa(proto.Version) +
		`,"error":` + strconv.Quote(err.Error()) + `}`)
}

// writeResponse writes a whole reply: status line, the headers that are
// true of every answer, and the body.
//
// No Server header, because a version tells a caller which defects apply
// (Rule 28.3), and no Date, because this board has no clock that could
// fill one in honestly.
func writeResponse(w io.Writer, resp api.Response) error {
	head := "HTTP/1.1 " + statusLine(resp.Status) + "\r\n" +
		"Content-Type: " + resp.ContentType + "\r\n" +
		"Content-Length: " + strconv.Itoa(len(resp.Body)) + "\r\n" +
		"Connection: close\r\n" +
		"X-Content-Type-Options: nosniff\r\n" +
		"Cache-Control: no-store\r\n\r\n"
	if _, err := io.WriteString(w, head); err != nil {
		return err
	}
	_, err := w.Write(resp.Body)
	return err
}

// statusLine is a status's line, falling back to 500 for a status this
// server has no phrase for: an unknown status is this daemon's own bug.
func statusLine(status int) string {
	if line, ok := statusLines[status]; ok {
		return line
	}
	return statusLines[api.StatusServerError]
}
