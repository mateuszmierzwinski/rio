package webdav

import (
	"errors"
	"net/http"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// dispatcher signs every request in, resolves its path and hands it to the
// method's handler.
type dispatcher struct {
	env     *env
	methods map[string]methodHandler
}

// newDispatcher is the handler for env with every method registered.
func newDispatcher(e *env) http.Handler {
	get := &getHandler{env: e}
	return &dispatcher{env: e, methods: map[string]methodHandler{
		http.MethodOptions: &optionsHandler{},
		"PROPFIND":         &propfindHandler{env: e},
		"PROPPATCH":        &proppatchHandler{env: e},
		http.MethodGet:     get,
		http.MethodHead:    get,
		http.MethodPut:     &putHandler{env: e},
		http.MethodDelete:  &deleteHandler{env: e},
		"MKCOL":            &mkcolHandler{env: e},
		"COPY":             &copyMoveHandler{env: e},
		"MOVE":             &copyMoveHandler{env: e, move: true},
		"LOCK":             &lockHandler{env: e},
		"UNLOCK":           &unlockHandler{env: e},
	}}
}

// ServeHTTP answers one request. Every method needs credentials except an
// OPTIONS of "/": Windows' WebDAV redirector probes the server root that way
// before it offers a password, and the answer is the same static header
// set for everybody, naming no share.
func (d *dispatcher) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	setCommonHeaders(w)
	_, ok := d.methods[r.Method]
	if !ok {
		w.Header().Set("Allow", allowShare)
		writeText(w, http.StatusMethodNotAllowed)
		return
	}
	share, name, err := splitDAVPath(r.URL.EscapedPath(), d.env.cfg.Prefix)
	if err != nil {
		writeFailure(w, err)
		return
	}
	if r.Method == http.MethodOptions && share == "" {
		writeOptions(w, true)
		return
	}
	who, ok := d.signIn(w, r)
	if !ok {
		return
	}
	d.serve(&exchange{w: w, r: r, who: who}, share, name)
}

// signIn checks the request's Basic credentials; on refusal it has
// answered and returns false.
func (d *dispatcher) signIn(w http.ResponseWriter, r *http.Request) (auth.Principal, bool) {
	user, pass, ok := r.BasicAuth()
	if !ok || user == "" {
		writeUnauthorized(w)
		return auth.Principal{}, false
	}
	who, err := d.env.auth.Password(r.Context(), user, pass, remoteHost(r.RemoteAddr))
	switch {
	case err == nil:
		return who, true
	case errors.Is(err, auth.ErrLocked):
		writeLockedOut(w)
	case errors.Is(err, auth.ErrDenied):
		writeUnauthorized(w)
	default:
		d.env.log.Warn("webdav sign-in failed", "err", err)
		writeText(w, http.StatusServiceUnavailable)
	}
	return auth.Principal{}, false
}

// serve resolves the target and runs the handler, answering any error.
func (d *dispatcher) serve(x *exchange, share, name string) {
	res, err := d.env.boundedResolve(x, share, name)
	if err == nil {
		x.res = res
		err = d.methods[x.r.Method].handle(x)
	}
	if err == nil {
		return
	}
	if code := statusOf(err); code >= http.StatusInternalServerError {
		d.env.log.Warn("webdav request failed", "method", x.r.Method, "status", code, "err", err)
	}
	writeFailure(x.w, err)
}

// resolve is the resource a share and name designate for the caller.
func (e *env) resolve(x *exchange, share, name string) (target, error) {
	if share == "" {
		return target{}, nil
	}
	tree, err := e.dir.Open(x.r.Context(), x.who, shares.WebDAV, share)
	if err != nil {
		return target{}, err
	}
	clean, err := fsys.Clean(name)
	if err != nil {
		return target{}, err
	}
	return target{share: share, name: clean, tree: tree}, nil
}

// href is a target's href.
func (e *env) href(t target, dir bool) string {
	return encodeHref(e.cfg.Prefix, t.share, t.name, dir)
}

// key is a target's lock key.
func (t target) key() string {
	return lockKey(t.share, t.name)
}

// isRoot reports whether the target is "/".
func (t target) isRoot() bool {
	return t.share == ""
}

// requireShare refuses a change to "/" (the list of shares is the panel's).
func requireShare(t target) error {
	if t.isRoot() {
		return newStatus(http.StatusForbidden)
	}
	return nil
}

// requireEntry refuses a change to "/" or to a share's root itself.
func requireEntry(t target) error {
	if t.isRoot() || t.name == "" {
		return newStatus(http.StatusForbidden)
	}
	return nil
}

// requireWritable refuses any change to a read-only share.
func requireWritable(t target) error {
	if !fsys.CanWrite(t.tree.Perm()) {
		return newStatus(http.StatusForbidden)
	}
	return nil
}

// boundedResolve is resolve after the request-wide header caps: an
// over-long If header is refused on every method, evaluated or not.
func (e *env) boundedResolve(x *exchange, share, name string) (target, error) {
	if len(strings.Join(x.r.Header.Values("If"), " ")) > e.cfg.MaxIfHeaderBytes {
		return target{}, errIfTooLong
	}
	return e.resolve(x, share, name)
}
