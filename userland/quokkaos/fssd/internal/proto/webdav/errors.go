package webdav

import (
	"errors"
	"net/http"
)

// The request-level errors. Each maps to one status in statusTable (utils.go);
// none carries a path or an operating-system message, so writing the status
// text is all a caller is ever told.
var (
	errBadDepth       = errors.New("webdav: bad Depth header")
	errBadOverwrite   = errors.New("webdav: bad Overwrite header")
	errBadDestination = errors.New("webdav: bad Destination header")
	errBadIfHeader    = errors.New("webdav: bad If header")
	errIfTooLong      = errors.New("webdav: If header too long")
	errBadPath        = errors.New("webdav: bad request path")
	errBadXML         = errors.New("webdav: malformed XML body")
	errXMLTooLarge    = errors.New("webdav: XML body too large")
	errXMLTooDeep     = errors.New("webdav: XML body nested too deeply")
	errXMLDoctype     = errors.New("webdav: DTDs are not accepted")
	errLockConflict   = errors.New("webdav: resource is locked")
	errTooManyLocks   = errors.New("webdav: too many locks")
	errNoSuchLock     = errors.New("webdav: no such lock on this resource")
	errLockNotOwned   = errors.New("webdav: lock belongs to another user")
	errBodyTooLarge   = errors.New("webdav: request body too large")
)

// statusError is an answer a handler decided on: an HTTP status and, for the
// RFC 4918 §16 preconditions, the condition element the error body names
// (with the hrefs it concerns, as lock-token-submitted carries).
type statusError struct {
	status int
	cond   string
	hrefs  []string
}

// Error is the status text: the only thing a statusError ever says.
func (e *statusError) Error() string {
	return http.StatusText(e.status)
}

// newStatus is a plain status answer with no XML error body.
func newStatus(code int) error {
	return &statusError{status: code}
}

// newCondition is a status answer whose body is a DAV:error naming cond.
func newCondition(code int, cond string, hrefs ...string) error {
	return &statusError{status: code, cond: cond, hrefs: hrefs}
}
