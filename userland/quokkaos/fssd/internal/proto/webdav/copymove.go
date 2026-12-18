package webdav

import (
	"errors"
	"io"
	"net/http"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// copyMoveHandler answers COPY and MOVE (RFC 4918 §9.8, §9.9).
//
// The Destination must be this server (its Host as the request gave it;
// another host is 502) and a share the caller may write. Within one share a
// MOVE is Tree.Rename; between shares a COPY is read-and-write through both
// Trees, while a MOVE is refused with 502: it could not be atomic, and a
// half-done move across volumes loses data a failed copy does not.
// Onto itself, into its own subtree or onto an ancestor of itself is 403
// (a copy would never end; an overwrite would delete the source). Overwrite
// F onto an existing resource is 412; Overwrite T deletes it first and
// answers 204, else 201.
type copyMoveHandler struct {
	env  *env
	move bool
}

func (h *copyMoveHandler) handle(x *exchange) error {
	recurse, overwrite, err := h.headers(x)
	if err != nil {
		return err
	}
	src, dst, err := h.endpoints(x)
	if err != nil {
		return err
	}
	srcInfo, err := src.tree.Stat(src.name)
	if err != nil {
		return err
	}
	existed, err := h.prepareDestination(x, dst, overwrite)
	if err != nil {
		return err
	}
	if err := h.transfer(src, dst, srcInfo, recurse); err != nil {
		return err
	}
	if existed {
		writeEmpty(x.w, http.StatusNoContent)
	} else {
		writeEmpty(x.w, http.StatusCreated)
	}
	return nil
}

// headers reads Depth (COPY: 0 or infinity; MOVE: infinity only) and
// Overwrite.
func (h *copyMoveHandler) headers(x *exchange) (bool, bool, error) {
	depth, err := parseDepth(x.r.Header.Get("Depth"), depthInfinity)
	if err != nil || depth == depthOne || h.move && depth != depthInfinity {
		return false, false, errBadDepth
	}
	overwrite, err := parseOverwrite(x.r.Header.Get("Overwrite"))
	return depth == depthInfinity, overwrite, err
}

// endpoints validates the source and resolves the destination.
func (h *copyMoveHandler) endpoints(x *exchange) (target, target, error) {
	src := x.res
	if err := h.checkSource(src); err != nil {
		return target{}, target{}, err
	}
	share, name, err := parseDestination(x.r.Header.Get("Destination"), x.r.Host, h.env.cfg.Prefix)
	if err != nil {
		return target{}, target{}, err
	}
	dst, err := h.env.resolve(x, share, name)
	if err != nil {
		return target{}, target{}, err
	}
	if err := h.checkPair(src, dst); err != nil {
		return target{}, target{}, err
	}
	return src, dst, nil
}

// checkSource: "/" is never copied or moved; a share's root may be copied
// (into another share) but not moved; moving needs write access.
func (h *copyMoveHandler) checkSource(src target) error {
	if !h.move {
		return requireShare(src)
	}
	if err := requireEntry(src); err != nil {
		return err
	}
	return requireWritable(src)
}

// checkPair validates where the source is going.
func (h *copyMoveHandler) checkPair(src, dst target) error {
	if err := requireEntry(dst); err != nil {
		return err
	}
	if err := requireWritable(dst); err != nil {
		return err
	}
	if src.share != dst.share {
		if h.move {
			return newStatus(http.StatusBadGateway)
		}
		return nil
	}
	if isInside(dst.name, src.name) || isInside(src.name, dst.name) {
		return newStatus(http.StatusForbidden)
	}
	return nil
}

// prepareDestination checks the locks and Overwrite, clears an existing
// destination when allowed, and reports whether there was one.
func (h *copyMoveHandler) prepareDestination(x *exchange, dst target, overwrite bool) (bool, error) {
	scopes := []writeScope{{Key: dst.key(), Subtree: true, Membership: true}}
	if h.move {
		scopes = append(scopes, writeScope{Key: x.res.key(), Subtree: true, Membership: true})
	}
	if err := h.env.checkWrite(x, scopes...); err != nil {
		return false, err
	}
	if p, err := dst.tree.Stat(fsys.Parent(dst.name)); err != nil || !p.Dir {
		return false, newStatus(http.StatusConflict)
	}
	_, err := dst.tree.Stat(dst.name)
	if errors.Is(err, fsys.ErrNotFound) {
		return false, nil
	}
	if err != nil {
		return false, parentError(err)
	}
	if !overwrite {
		return true, newStatus(http.StatusPreconditionFailed)
	}
	h.env.locks.removeTree(dst.key())
	return true, dst.tree.RemoveAll(dst.name)
}

// transfer moves or copies once the destination is clear.
func (h *copyMoveHandler) transfer(src, dst target, info fsys.Info, recurse bool) error {
	if h.move {
		if err := src.tree.Rename(src.name, dst.name); err != nil {
			return parentError(err)
		}
		h.env.locks.removeTree(src.key())
		return nil
	}
	c := &treeCopier{src: src.tree, dst: dst.tree, budget: h.env.cfg.MaxCopyEntries}
	if n, err := c.count(src.name, info, recurse); err != nil || n > c.budget {
		return insufficientOr(err)
	}
	return c.copyEntry(src.name, dst.name, info, recurse)
}

// insufficientOr is err, or 507 when the copy was merely too big.
func insufficientOr(err error) error {
	if err != nil {
		return err
	}
	return newStatus(http.StatusInsufficientStorage)
}

// treeCopier copies entries between Trees (the same one, or two shares),
// creating at most budget entries.
type treeCopier struct {
	src, dst fsys.Tree
	budget   int
}

// count is how many entries a copy would create, stopping past the budget.
func (c *treeCopier) count(name string, info fsys.Info, recurse bool) (int, error) {
	if !info.Dir || !recurse {
		return 1, nil
	}
	list, err := c.src.List(name)
	if err != nil {
		return 0, err
	}
	n := 1
	for _, e := range list {
		m, err := c.count(fsys.Join(name, e.Name), e, true)
		if err != nil {
			return 0, err
		}
		if n += m; n > c.budget {
			return n, nil
		}
	}
	return n, nil
}

// copyEntry copies one entry and, for a collection when recursing, its
// members. The budget is enforced again as it goes: two shares over the
// same directory would otherwise let the copy feed on itself.
func (c *treeCopier) copyEntry(from, to string, info fsys.Info, recurse bool) error {
	if c.budget--; c.budget < 0 {
		return newStatus(http.StatusInsufficientStorage)
	}
	if !info.Dir {
		return c.copyFile(from, to)
	}
	if err := c.dst.Mkdir(to); err != nil || !recurse {
		return err
	}
	list, err := c.src.List(from)
	if err != nil {
		return err
	}
	for _, e := range list {
		if err := c.copyEntry(fsys.Join(from, e.Name), fsys.Join(to, e.Name), e, true); err != nil {
			return err
		}
	}
	return nil
}

// copyFile copies one file's bytes into an atomic new version.
func (c *treeCopier) copyFile(from, to string) error {
	r, err := c.src.Open(from)
	if err != nil {
		return err
	}
	defer func() { _ = r.Close() }()
	w, err := c.dst.Create(to)
	if err != nil {
		return err
	}
	if _, err := io.Copy(w, r); err != nil {
		_ = w.Abort()
		return err
	}
	return w.Close()
}
