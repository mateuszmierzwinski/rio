// SPDX-License-Identifier: MIT

package hubhttp

import "time"

// Options bound a conversation with a hub.
type Options struct {
	// Timeout is the whole of one request, body included: a hub that never
	// finishes an answer is given up on.
	Timeout time.Duration
	// MaxIndex is the largest index accepted, in bytes.
	MaxIndex int64
}

// DefaultOptions suit a hub on the local network.
func DefaultOptions() Options {
	return Options{Timeout: 5 * time.Minute, MaxIndex: 4 << 20}
}

// form is a publish form split around its artifact: what is sent before the
// artifact's bytes and what is sent after them.
type form struct {
	before      []byte
	after       []byte
	contentType string
}

// hubError is the body of a refusal as the hub writes it.
type hubError struct {
	Error string `json:"error"`
}
