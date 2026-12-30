// SPDX-License-Identifier: MIT

// Package api is the release hub's HTTP controller: it turns requests into
// calls on the hub's core and its answers into pages, JSON and downloads.
// It decides nothing about releases itself.
package api

// Gate decides whether a caller may publish.
type Gate interface {
	// Enabled reports whether publishing is possible at all on this hub.
	Enabled() bool
	// Allows reports whether presented is the publish token.
	Allows(presented string) bool
}

// Logger is where the controller writes what happened. It is never given a
// token, a signature or a key.
type Logger interface {
	Printf(format string, arguments ...any)
}
