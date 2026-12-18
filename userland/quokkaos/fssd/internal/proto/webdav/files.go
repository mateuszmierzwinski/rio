package webdav

import (
	"errors"
	"io"
	"net/http"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// getHandler answers GET and HEAD: a file through http.ServeContent (Range,
// If-Range, conditional requests), a collection as an HTML listing for a
// browser.
type getHandler struct {
	env *env
}

func (h *getHandler) handle(x *exchange) error {
	if x.res.isRoot() {
		return h.listShares(x)
	}
	info, err := x.res.tree.Stat(x.res.name)
	if err != nil {
		return err
	}
	if info.Dir {
		return h.listDir(x)
	}
	f, err := x.res.tree.Open(x.res.name)
	if err != nil {
		return err
	}
	defer func() { _ = f.Close() }()
	setDownloadHeaders(x.w, info)
	http.ServeContent(x.w, x.r, "", info.ModTime, f)
	return nil
}

// listShares is "/" for a browser: the shares the caller may use.
func (h *getHandler) listShares(x *exchange) error {
	views, err := h.env.dir.Shares(x.r.Context(), x.who, shares.WebDAV)
	if err != nil {
		return err
	}
	items := make([]listingItem, 0, len(views))
	for _, v := range views {
		items = append(items, listingItem{Href: encodeHref(h.env.cfg.Prefix, v.Name, "", true), Name: v.Name, Dir: true})
	}
	writeListing(x.w, x.r, "/", items)
	return nil
}

// listDir is a collection for a browser, capped like a PROPFIND.
func (h *getHandler) listDir(x *exchange) error {
	members, err := h.env.members(x.res, nil)
	if err != nil {
		return err
	}
	items := make([]listingItem, 0, len(members))
	for _, m := range members {
		items = append(items, listingItem{Href: m.Href, Name: m.DisplayName, Dir: m.Info.Dir})
	}
	writeListing(x.w, x.r, "/"+lockKey(x.res.share, x.res.name), items)
	return nil
}

// putHandler answers PUT: an atomic replace through Tree.Create (a reader
// never sees half a file), 201 for a new file and 204 for a replaced one.
// A missing parent is 409; a collection is 405; Content-Range (a partial
// PUT) is 400, as RFC 9110 §9.3.4 asks of a server that does not do them.
type putHandler struct {
	env *env
}

func (h *putHandler) handle(x *exchange) error {
	if err := h.preconditions(x); err != nil {
		return err
	}
	info, err := x.res.tree.Stat(x.res.name)
	exists := err == nil
	if err != nil && !errors.Is(err, fsys.ErrNotFound) {
		return parentError(err)
	}
	if exists && info.Dir {
		return newStatus(http.StatusMethodNotAllowed)
	}
	if err := checkETagHeaders(x.r, etagOf(info), exists); err != nil {
		return err
	}
	if err := h.env.checkWrite(x, writeScope{Key: x.res.key(), Membership: !exists}); err != nil {
		return err
	}
	if err := h.write(x); err != nil {
		return err
	}
	return h.answer(x, exists)
}

// preconditions are the checks needing no disk access.
func (h *putHandler) preconditions(x *exchange) error {
	if err := requireEntry(x.res); err != nil {
		return err
	}
	if err := requireWritable(x.res); err != nil {
		return err
	}
	if x.r.Header.Get("Content-Range") != "" {
		return newStatus(http.StatusBadRequest)
	}
	if max := h.env.cfg.MaxPutBytes; max > 0 && x.r.ContentLength > max {
		return errBodyTooLarge
	}
	return nil
}

// write streams the body into a new version of the file, capped at
// MaxPutBytes; anything going wrong discards it.
func (h *putHandler) write(x *exchange) error {
	w, err := x.res.tree.Create(x.res.name)
	if err != nil {
		return parentError(err)
	}
	body := io.Reader(x.r.Body)
	if max := h.env.cfg.MaxPutBytes; max > 0 {
		body = io.LimitReader(x.r.Body, max+1)
	}
	n, err := io.Copy(w, body)
	if err == nil && h.env.cfg.MaxPutBytes > 0 && n > h.env.cfg.MaxPutBytes {
		err = errBodyTooLarge
	}
	if err != nil {
		_ = w.Abort()
		return uploadError(err)
	}
	return w.Close()
}

// answer reports the new file's entity tag and 201 or 204.
func (h *putHandler) answer(x *exchange, existed bool) error {
	if info, err := x.res.tree.Stat(x.res.name); err == nil {
		x.w.Header().Set("ETag", etagOf(info))
	}
	if existed {
		writeEmpty(x.w, http.StatusNoContent)
	} else {
		writeEmpty(x.w, http.StatusCreated)
	}
	return nil
}

// parentError turns a missing or non-directory parent into 409 Conflict
// (RFC 4918 §9.7.1, §9.3.1).
func parentError(err error) error {
	if errors.Is(err, fsys.ErrNotFound) || errors.Is(err, fsys.ErrNotDir) {
		return newStatus(http.StatusConflict)
	}
	return err
}

// uploadError is an error met while copying a body: the Tree's own errors
// pass through; a failure reading the client's body is 400.
func uploadError(err error) error {
	for _, e := range []error{errBodyTooLarge, fsys.ErrNoSpace, fsys.ErrIO, fsys.ErrReadOnly} {
		if errors.Is(err, e) {
			return err
		}
	}
	return newStatus(http.StatusBadRequest)
}

// deleteHandler answers DELETE: a file, or a collection with everything in
// it (Depth must be infinity or absent), 204 on success. Locks on what was
// deleted are dropped.
type deleteHandler struct {
	env *env
}

func (h *deleteHandler) handle(x *exchange) error {
	if err := requireEntry(x.res); err != nil {
		return err
	}
	if err := requireWritable(x.res); err != nil {
		return err
	}
	if d, err := parseDepth(x.r.Header.Get("Depth"), depthInfinity); err != nil || d != depthInfinity {
		return errBadDepth
	}
	info, err := x.res.tree.Stat(x.res.name)
	if err != nil {
		return err
	}
	if err := checkETagHeaders(x.r, etagOf(info), true); err != nil {
		return err
	}
	if err := h.env.checkWrite(x, writeScope{Key: x.res.key(), Subtree: true, Membership: true}); err != nil {
		return err
	}
	if err := x.res.tree.RemoveAll(x.res.name); err != nil {
		return err
	}
	h.env.locks.removeTree(x.res.key())
	writeEmpty(x.w, http.StatusNoContent)
	return nil
}

// mkcolHandler answers MKCOL (RFC 4918 §9.3): 201; 405 when the name is
// taken; 409 when the parent is missing; 415 for any body (fssd defines
// no MKCOL body).
type mkcolHandler struct {
	env *env
}

func (h *mkcolHandler) handle(x *exchange) error {
	if err := requireShare(x.res); err != nil {
		return err
	}
	if hasBody(x.r) {
		return newStatus(http.StatusUnsupportedMediaType)
	}
	if err := requireWritable(x.res); err != nil {
		return err
	}
	if _, err := x.res.tree.Stat(x.res.name); err == nil {
		return newStatus(http.StatusMethodNotAllowed)
	} else if !errors.Is(err, fsys.ErrNotFound) {
		return parentError(err)
	}
	if err := h.env.checkWrite(x, writeScope{Key: x.res.key(), Membership: true}); err != nil {
		return err
	}
	if err := x.res.tree.Mkdir(x.res.name); err != nil {
		return parentError(err)
	}
	writeEmpty(x.w, http.StatusCreated)
	return nil
}
