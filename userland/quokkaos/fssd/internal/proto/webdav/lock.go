package webdav

import (
	"errors"
	"net/http"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// lockHandler answers LOCK (RFC 4918 §9.10): a new exclusive or shared
// write lock (body present) or a refresh (no body, the token in If).
//
// Locking a name that does not exist creates it as an empty file (the
// RFC 4918 §7.3 "locked empty resource"), answering 201 — Windows and
// macOS lock before their first PUT. Timeouts are capped at
// MaxLockTimeout. Locking needs write access to the share.
type lockHandler struct {
	env *env
}

func (h *lockHandler) handle(x *exchange) error {
	if err := requireShare(x.res); err != nil {
		return err
	}
	if err := requireWritable(x.res); err != nil {
		return err
	}
	root, err := h.env.readXML(x.r)
	if err != nil {
		return err
	}
	timeout := parseTimeout(x.r.Header.Get("Timeout"), h.env.cfg.MaxLockTimeout)
	if root == nil {
		return h.refresh(x, timeout)
	}
	info, infinite, err := lockRequestOf(x, root)
	if err != nil {
		return err
	}
	if _, err := h.env.checkIf(x); err != nil {
		return err
	}
	return h.grant(x, info, infinite, timeout)
}

// lockRequestOf reads a new lock's body and Depth (0 or infinity, the default).
func lockRequestOf(x *exchange, root *xmlNode) (lockinfoRequest, bool, error) {
	info, err := parseLockinfo(root)
	if err != nil {
		return lockinfoRequest{}, false, err
	}
	depth, err := parseDepth(x.r.Header.Get("Depth"), depthInfinity)
	if err != nil || depth == depthOne {
		return lockinfoRequest{}, false, errBadDepth
	}
	return info, depth == depthInfinity, nil
}

// grant takes the lock, then creates the resource if it was missing (and
// gives the lock back if that fails).
func (h *lockHandler) grant(x *exchange, info lockinfoRequest, infinite bool, timeout time.Duration) error {
	stat, err := x.res.tree.Stat(x.res.name)
	missing := errors.Is(err, fsys.ErrNotFound)
	if err != nil && !missing {
		return parentError(err)
	}
	href := h.env.href(x.res, stat.Dir)
	l, err := h.env.locks.create(lockRequest{
		Root: x.res.key(), Href: href, User: x.who.User,
		Exclusive: info.Exclusive, Infinite: infinite, Owner: info.Owner, Timeout: timeout,
	})
	if err != nil {
		return lockError(err, href)
	}
	if !missing {
		return writeLockResponse(x.w, http.StatusOK, l, x.who.User)
	}
	if err := createEmpty(x.res); err != nil {
		_ = h.env.locks.unlock(l.Token, x.who.User, l.Root)
		return parentError(err)
	}
	return writeLockResponse(x.w, http.StatusCreated, l, x.who.User)
}

// refresh restarts the timeout of the caller's lock named in the If header.
func (h *lockHandler) refresh(x *exchange, timeout time.Duration) error {
	tokens, err := h.env.checkIf(x)
	if err != nil {
		return err
	}
	if len(tokens) == 0 {
		return newStatus(http.StatusBadRequest)
	}
	for _, tok := range tokens {
		if l, err := h.env.locks.refresh(tok, x.who.User, x.res.key(), timeout); err == nil {
			return writeLockResponse(x.w, http.StatusOK, l, x.who.User)
		}
	}
	return newCondition(http.StatusPreconditionFailed, "lock-token-matches-request-uri")
}

// lockError is a refused lock's answer: 423 naming the resource for a
// conflict, the table's own error otherwise.
func lockError(err error, href string) error {
	if errors.Is(err, errLockConflict) {
		return newCondition(http.StatusLocked, "no-conflicting-lock", href)
	}
	return err
}

// createEmpty makes a locked empty resource: a zero-byte file.
func createEmpty(t target) error {
	w, err := t.tree.Create(t.name)
	if err != nil {
		return err
	}
	return w.Close()
}

// unlockHandler answers UNLOCK (RFC 4918 §9.11): 204; 409 with
// lock-token-matches-request-uri when the token names no lock on the
// resource; 403 for somebody else's lock.
type unlockHandler struct {
	env *env
}

func (h *unlockHandler) handle(x *exchange) error {
	if err := requireShare(x.res); err != nil {
		return err
	}
	token := trimCodedURL(x.r.Header.Get("Lock-Token"))
	if token == "" || len(token) > h.env.cfg.MaxIfHeaderBytes {
		return newStatus(http.StatusBadRequest)
	}
	err := h.env.locks.unlock(token, x.who.User, x.res.key())
	if errors.Is(err, errNoSuchLock) {
		return newCondition(http.StatusConflict, "lock-token-matches-request-uri")
	}
	if err != nil {
		return err
	}
	writeEmpty(x.w, http.StatusNoContent)
	return nil
}
