package control

import (
	"bufio"
	"encoding/json"
	"fmt"
	"io"
	"strings"
)

// Encode writes one request as a line.
func Encode(w io.Writer, r Request) error {
	return writeLine(w, r)
}

// EncodeResponse writes one response as a line.
func EncodeResponse(w io.Writer, r Response) error {
	return writeLine(w, r)
}

// writeLine writes v as one line of JSON: the protocol's framing for both
// directions, behind the two named facades above (Rule 5.1).
func writeLine(w io.Writer, v any) error {
	line, err := json.Marshal(v)
	if err != nil {
		return err
	}
	_, err = fmt.Fprintf(w, "%s\n", line)
	return err
}

// DecodeRequest reads one request line.
//
// **A bounded reader, because this is PID 1.** A client that opens the
// socket and sends a gigabyte without a newline must not be able to make
// init allocate it: bufio.Scanner with a cap refuses the line instead, and
// the connection is dropped. An init that can be made to exhaust memory by
// anything that can reach a socket is an init that can be killed.
func DecodeRequest(r *bufio.Reader) (Request, error) {
	line, err := readLine(r)
	if err != nil {
		return Request{}, err
	}
	var req Request
	if err := json.Unmarshal([]byte(line), &req); err != nil {
		return Request{}, fmt.Errorf("malformed request: %w", err)
	}
	if !known(req.Op) {
		return Request{}, fmt.Errorf("unknown op %q", req.Op)
	}
	if req.Op != OpList && req.Name == "" {
		return Request{}, fmt.Errorf("%s needs a service name", req.Op)
	}
	return req, nil
}

// DecodeResponse reads one response line.
func DecodeResponse(r *bufio.Reader) (Response, error) {
	line, err := readLine(r)
	if err != nil {
		return Response{}, err
	}
	var resp Response
	if err := json.Unmarshal([]byte(line), &resp); err != nil {
		return Response{}, fmt.Errorf("malformed response: %w", err)
	}
	return resp, nil
}

// MaxLine is the longest line either side will read.
//
// Generous for a list of services and far short of anything that matters to
// a board with eight gigabytes: the number exists to be a limit, not to be
// tight.
const MaxLine = 1 << 20

// readLine reads up to MaxLine bytes of one line, refusing a longer one.
func readLine(r *bufio.Reader) (string, error) {
	var b strings.Builder
	for {
		chunk, more, err := r.ReadLine()
		if err != nil {
			return "", err
		}
		if b.Len()+len(chunk) > MaxLine {
			return "", fmt.Errorf("a line longer than %d bytes was refused", MaxLine)
		}
		b.Write(chunk)
		if !more {
			return b.String(), nil
		}
	}
}

func known(op string) bool { return knownOps[op] }

// knownOps are the operations the protocol carries.
var knownOps = map[string]bool{
	OpStart: true, OpStop: true, OpRestart: true, OpStatus: true, OpList: true, OpRunlevel: true,
}
