// SPDX-License-Identifier: MIT

package hubhttp

import "errors"

var (
	// ErrHubURL means the configured hub is not a plain http(s)://host[:port][/path] URL.
	ErrHubURL = errors.New("hubhttp: the hub must be an http:// or https:// URL without user, query or fragment")
	// ErrRedirect means the hub sent the client to another host, or round in circles.
	ErrRedirect = errors.New("hubhttp: the hub redirected to another host; only the configured hub is spoken to")
	// ErrStatus means the hub did not answer with success.
	ErrStatus = errors.New("hubhttp: the hub refused")
	// ErrIndexTooLarge means the index is larger than any real one.
	ErrIndexTooLarge = errors.New("hubhttp: the hub's index is too large")
	// ErrIndexFormat means the index is not the document it should be.
	ErrIndexFormat = errors.New("hubhttp: the hub's index is not valid")
)
