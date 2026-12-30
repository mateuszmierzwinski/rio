// SPDX-License-Identifier: MIT

package api

import (
	"net/http"
	"time"
)

// maxHeader bounds a request's headers.
const maxHeader = 16 << 10

// DefaultLimits are the time limits of a hub on a local network. The read
// limit is the whole of an upload: 64 MiB in five minutes is 220 kB/s, and a
// caller slower than that, or one that stops sending, is cut off.
func DefaultLimits() Limits {
	return Limits{ReadHeader: 10 * time.Second, Read: 5 * time.Minute, Write: 5 * time.Minute, Idle: time.Minute}
}

// Server is the HTTP server the handler is served by: every phase of a
// request has a time limit, so no caller can hold a connection for ever.
func Server(handler http.Handler, limits Limits) *http.Server {
	return &http.Server{
		Handler:           handler,
		ReadHeaderTimeout: limits.ReadHeader,
		ReadTimeout:       limits.Read,
		WriteTimeout:      limits.Write,
		IdleTimeout:       limits.Idle,
		MaxHeaderBytes:    maxHeader,
	}
}
