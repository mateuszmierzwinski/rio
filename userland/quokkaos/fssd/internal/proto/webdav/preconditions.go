package webdav

import (
	"net/http"
	"strings"
)

// ifState answers an If header's checks for one request: a tag resolves
// like a Destination (same server, a share the caller may use).
type ifState struct {
	env *env
	x   *exchange
}

// resource is the target a resource tag names ("" is the request's own).
func (s *ifState) resource(tag string) (target, bool) {
	if tag == "" {
		return s.x.res, true
	}
	share, name, err := parseDestination(tag, s.x.r.Host, s.env.cfg.Prefix)
	if err != nil {
		return target{}, false
	}
	t, err := s.env.resolve(s.x, share, name)
	return t, err == nil
}

func (s *ifState) tokenMatches(tag, token string) bool {
	t, ok := s.resource(tag)
	return ok && !t.isRoot() && s.env.locks.covers(token, t.key())
}

func (s *ifState) etagMatches(tag, etag string) bool {
	t, ok := s.resource(tag)
	if !ok || t.isRoot() {
		return false
	}
	info, err := t.tree.Stat(t.name)
	return err == nil && etagOf(info) == etag
}

// checkWrite is the precondition of every change: the If header holds (or
// 412), and every lock the change touches had its token submitted by its
// owner (or 423 naming the lock's root).
func (e *env) checkWrite(x *exchange, scopes ...writeScope) error {
	tokens, err := e.checkIf(x)
	if err != nil {
		return err
	}
	for _, s := range scopes {
		if href, ok := e.locks.conflict(s, x.who.User, tokens); !ok {
			return newCondition(http.StatusLocked, "lock-token-submitted", href)
		}
	}
	return nil
}

// checkIf evaluates the If header, returning the tokens it submits. Its
// length is capped before any parsing (IIS CVE-2017-7269 overflowed on a
// long one).
func (e *env) checkIf(x *exchange) ([]string, error) {
	vals := x.r.Header.Values("If")
	if len(vals) == 0 {
		return nil, nil
	}
	h := strings.Join(vals, " ")
	if len(h) > e.cfg.MaxIfHeaderBytes {
		return nil, errIfTooLong
	}
	lists, err := parseIf(h)
	if err != nil {
		return nil, err
	}
	if !evalIf(lists, &ifState{env: e, x: x}) {
		return nil, newStatus(http.StatusPreconditionFailed)
	}
	return submittedTokens(lists), nil
}

// checkETagHeaders applies If-Match and If-None-Match to a PUT or DELETE
// (http.ServeContent does it for GET).
func checkETagHeaders(r *http.Request, etag string, exists bool) error {
	if h := r.Header.Get("If-Match"); h != "" && !etagListMatches(h, etag, exists) {
		return newStatus(http.StatusPreconditionFailed)
	}
	if h := r.Header.Get("If-None-Match"); h != "" && etagListMatches(h, etag, exists) {
		return newStatus(http.StatusPreconditionFailed)
	}
	return nil
}
