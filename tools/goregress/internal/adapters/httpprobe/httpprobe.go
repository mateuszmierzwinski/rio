// Package httpprobe is the regress.Prober port over plain HTTP.
package httpprobe

import (
	"context"
	"io"
	"net/http"
	"time"

	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress"
)

// Bounds of one probe: the whole request, and the body kept.
const (
	requestTimeout = 10 * time.Second
	maxBody        = 64 << 10 // 64 KiB: health endpoints answer in a few hundred bytes
)

// prober is the regress.Prober over an http.Client with a timeout.
type prober struct {
	client *http.Client
}

// New returns the Prober.
func New() regress.Prober {
	return &prober{client: &http.Client{Timeout: requestTimeout}}
}

// Get fetches url and returns its status and at most maxBody bytes of body.
func (p *prober) Get(ctx context.Context, url string) (int, []byte, error) {
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, url, nil)
	if err != nil {
		return 0, nil, err
	}
	resp, err := p.client.Do(req)
	if err != nil {
		return 0, nil, err
	}
	defer func() { _ = resp.Body.Close() }() // the body was read; a close error changes nothing
	body, err := io.ReadAll(io.LimitReader(resp.Body, maxBody))
	return resp.StatusCode, body, err
}
