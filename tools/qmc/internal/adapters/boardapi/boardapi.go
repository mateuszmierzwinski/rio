// Package boardapi reaches a board's qmcd over the network.
//
// This half runs on a workstation, where the standard library's HTTP
// client is exactly the right tool — all the caution about net/http in
// internal/httpd is about the *daemon*, which runs on a from-scratch
// kernel. Here the only unusual requirements are that every attempt is
// whole and independent (no connection is kept, so a board that was
// power-cycled is reached by the next attempt rather than through a dead
// pooled socket) and that nothing is unbounded, because the thing on the
// other end is a development board that can answer with anything.
package boardapi

import (
	"context"
	"io"
	"net"
	"net/http"
	"strings"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/console"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// client is the console's Board port over HTTP.
type client struct {
	base string
	http *http.Client
}

// New is a client for a board address, as the console's Board port.
//
// The address may be given as `host`, `host:port` or with a scheme in
// front; what reaches the socket is always plain HTTP, because that is all
// the daemon speaks (ROADMAP.md §1 — there is no TLS yet, and pretending
// otherwise in a URL would be the worst possible way to find out).
func New(addr string, timeout time.Duration) console.Board {
	return &client{
		base: baseURL(addr),
		http: &http.Client{
			Timeout: timeout,
			// Connections are never reused: an idle pooled socket to a
			// board that has since rebooted fails the *next* request,
			// which would turn one power cycle into two failures and a
			// confusing one at that.
			Transport: &http.Transport{DisableKeepAlives: true},
		},
	}
}

// Snapshot asks the board for one reading of every metric.
func (c *client) Snapshot(ctx context.Context) (proto.Snapshot, error) {
	body, err := c.get(ctx, proto.PathMetrics)
	if err != nil {
		return proto.Snapshot{}, err
	}
	return proto.DecodeSnapshot(body)
}

// get fetches one path and returns its body, bounded.
func (c *client) get(ctx context.Context, path string) ([]byte, error) {
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, c.base+path, nil)
	if err != nil {
		return nil, err
	}
	req.Header.Set("Accept", proto.ContentType)
	resp, err := c.http.Do(req)
	if err != nil {
		return nil, err
	}
	defer func() { _ = resp.Body.Close() }()
	body, err := read(resp.Body)
	if err != nil {
		return nil, err
	}
	if resp.StatusCode != statusOK {
		return nil, refusal(resp.StatusCode, body)
	}
	return body, nil
}

// statusOK is the only status this client treats as an answer.
const statusOK = 200

// read is a response body, read no further than the contract allows. The
// limit is one byte past the maximum so that a document exactly at the
// limit is accepted and one over it is refused rather than truncated —
// a truncated JSON document would be reported as a parse error, which
// names the wrong fault.
func read(body io.Reader) ([]byte, error) {
	data, err := io.ReadAll(io.LimitReader(body, proto.MaxBody+1))
	if err != nil {
		return nil, err
	}
	if len(data) > proto.MaxBody {
		return nil, proto.ErrTooLarge
	}
	return data, nil
}

// refusal is the error for a status that is not 200, carrying the
// daemon's own words when it sent any.
func refusal(status int, body []byte) error {
	fault, err := proto.DecodeFault(body)
	if err != nil || fault.Error == "" {
		return &ErrStatus{Status: status}
	}
	return &ErrStatus{Status: status, Message: fault.Error}
}

// baseURL is an address as a URL this client can ask.
func baseURL(addr string) string {
	addr = strings.TrimSpace(addr)
	addr = strings.TrimPrefix(strings.TrimPrefix(addr, "http://"), "https://")
	addr = strings.TrimSuffix(addr, "/")
	if _, _, err := net.SplitHostPort(addr); err != nil {
		addr = net.JoinHostPort(addr, proto.DefaultPort)
	}
	return "http://" + addr
}
