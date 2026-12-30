// SPDX-License-Identifier: MIT

// Package hubhttp speaks to a release hub over HTTP. It is where the
// client's distrust of the network lives: one configured host, redirects
// elsewhere refused, every answer bounded in size and in time, no proxy
// taken from the environment.
package hubhttp

import (
	"context"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"time"
)

const (
	headerTimeout = 30 * time.Second
	maxHeaders    = 64 << 10
)

// endpoint is one hub and the HTTP client that talks to it. Both are set
// once; http.Client is safe for concurrent use.
type endpoint struct {
	base     *url.URL
	http     *http.Client
	maxIndex int64
}

// newEndpoint is the hub at base, spoken to within options.
func newEndpoint(base string, options Options) (*endpoint, error) {
	parsed, err := parseBase(base)
	if err != nil {
		return nil, err
	}
	transport := &http.Transport{
		Proxy:                  nil,
		ResponseHeaderTimeout:  headerTimeout,
		MaxResponseHeaderBytes: maxHeaders,
		DisableCompression:     true,
	}
	client := &http.Client{Transport: transport, Timeout: options.Timeout, CheckRedirect: sameHub}
	return &endpoint{base: parsed, http: client, maxIndex: options.MaxIndex}, nil
}

// get asks the hub for path and returns a successful answer, whose body is
// the caller's to close.
func (e *endpoint) get(ctx context.Context, path string) (*http.Response, error) {
	request, err := http.NewRequestWithContext(ctx, http.MethodGet, e.base.JoinPath(path).String(), nil) // #nosec G125 -- path is a constant of the protocol, or DownloadPath of a manifest that passed manifest.Validate: its grammar has no "/", ".." or "%"
	if err != nil {
		return nil, err
	}
	return e.succeed(request, http.StatusOK)
}

// succeed sends a request and turns any status but want into an error that
// carries the hub's reason.
func (e *endpoint) succeed(request *http.Request, want int) (*http.Response, error) {
	response, err := e.http.Do(request) // #nosec G704 -- the host is the operator's configured hub; redirects elsewhere are refused
	if err != nil {
		return nil, err
	}
	if response.StatusCode == want {
		return response, nil
	}
	defer func() { _ = response.Body.Close() }()
	body, _ := io.ReadAll(io.LimitReader(response.Body, maxHeaders))
	return nil, fmt.Errorf("%w: %d %s", ErrStatus, response.StatusCode, hubMessage(body))
}
