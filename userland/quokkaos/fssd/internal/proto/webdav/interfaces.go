// Package webdav is fssd's own WebDAV server (RFC 4918 class 1 and 2, RFC
// 4331 quota properties): a net/http.Handler on its own listener, built on
// the standard library only. "/" lists the shares the caller may use over
// WebDAV; "/<share>/<path>" is a file or collection of that share, served
// through its fsys.Tree.
package webdav

import (
	"context"
	"net"
	"time"
)

// Server answers WebDAV requests on a listener until its context ends.
type Server interface {
	// Serve returns when ctx ends, having shut the HTTP server down, closed
	// ln and every connection accepted on it; or earlier with the error that
	// stopped it.
	Serve(ctx context.Context, ln net.Listener) error
}

// methodHandler serves one HTTP method. A returned error is answered by
// the dispatcher (statusOf); a handler that wrote its response returns nil.
type methodHandler interface {
	handle(x *exchange) error
}

// lockTable holds the write locks (RFC 4918 §6–7). Keys are lock keys
// (lockKey): "<share>/<cleaned name>", or the share's name for its root.
type lockTable interface {
	// create grants a new lock; errLockConflict or errTooManyLocks otherwise.
	create(req lockRequest) (lockInfo, error)
	// refresh restarts the timeout of the caller's own lock covering key.
	refresh(token, user, key string, timeout time.Duration) (lockInfo, error)
	// unlock removes a lock the caller holds that covers key.
	unlock(token, user, key string) error
	// discover lists the live locks covering key.
	discover(key string) []lockInfo
	// covers reports whether token names a live lock covering key.
	covers(token, key string) bool
	// conflict is the href of the first lock the write would violate without
	// a token for it, and false; or "" and true when the write may proceed.
	conflict(scope writeScope, user string, tokens []string) (string, bool)
	// removeTree drops every lock rooted at key or beneath it.
	removeTree(key string)
}

// ifOracle answers the state checks of an If header (RFC 4918 §10.4) for a
// resource tag ("" is the request's own resource).
type ifOracle interface {
	tokenMatches(tag, token string) bool
	etagMatches(tag, etag string) bool
}

// propertySource produces one live property of an entry; false when the
// entry has no such property (a collection's getcontentlength).
type propertySource interface {
	value(c *propContext) (property, bool)
}
