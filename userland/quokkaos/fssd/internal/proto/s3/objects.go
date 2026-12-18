package s3

import (
	"errors"
	"io"
	"net/http"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// getObjectHandler is GetObject, and HeadObject with head set: one byte
// range at most, RFC 9110 preconditions, the ETag etags.go describes. A
// key ending in "/" names a folder and answers an empty object.
type getObjectHandler struct {
	e    *env
	head bool
}

func (h *getObjectHandler) serve(c *call) error {
	tree, err := h.e.buckets.open(c.ctx, c.who, c.bucket, false)
	if err != nil {
		return err
	}
	info, err := statObject(tree, c.key)
	if err != nil {
		return err
	}
	etag := objectETag(h.e.etags, c.bucket, c.key, info)
	setValidators(c.w, info, etag)
	if perr := evalPreconditions(c.r.Header, "", etag, info.ModTime); perr != nil {
		return perr
	}
	if info.Dir {
		setObjectHeaders(c.w, c.key, info, etag, 0)
		c.w.WriteHeader(http.StatusOK)
		return nil
	}
	return h.serveFile(c, tree, info, etag)
}

// serveFile answers a file: all of it, one range (206), or 416.
func (h *getObjectHandler) serveFile(c *call, tree fsys.Tree, info fsys.Info, etag string) error {
	name, _ := keyName(c.key)
	f, err := tree.Open(name)
	if err != nil {
		return notFoundAsNoSuchKey(err)
	}
	defer closeQuietly(f)
	if st, err := f.Stat(); err == nil {
		info.Size = st.Size
	}
	rng, outcome := parseRange(c.r.Header.Get("Range"), info.Size)
	if outcome == rangeUnsatisfiable {
		setContentRange(c.w, rng, info.Size, false)
		return errInvalidRange
	}
	status, start, length := http.StatusOK, int64(0), info.Size
	if outcome == rangeOK {
		status, start, length = http.StatusPartialContent, rng.start, rng.end-rng.start+1
		setContentRange(c.w, rng, info.Size, true)
	}
	setObjectHeaders(c.w, c.key, info, etag, length)
	c.w.WriteHeader(status)
	if !h.head {
		streamBody(c, io.NewSectionReader(f, start, length), h.e.cfg.BodyIdleTimeout)
	}
	return nil
}

// statObject is the object a key names: a file for a plain key, a
// directory for a key ending in "/"; anything else is NoSuchKey.
func statObject(tree fsys.Tree, key string) (fsys.Info, error) {
	name, dir := keyName(key)
	info, err := tree.Stat(name)
	if err != nil {
		return fsys.Info{}, notFoundAsNoSuchKey(err)
	}
	if info.Dir != dir {
		return fsys.Info{}, errNoSuchKey
	}
	if info.Dir {
		info.Size = 0
	}
	return info, nil
}

// notFoundAsNoSuchKey is a Tree's "not there" answers (missing, a file in
// the middle of the path, a name it refuses) as NoSuchKey.
func notFoundAsNoSuchKey(err error) error {
	if errors.Is(err, fsys.ErrNotFound) || errors.Is(err, fsys.ErrNotDir) ||
		errors.Is(err, fsys.ErrInvalidName) || errors.Is(err, fsys.ErrIsDir) {
		return errNoSuchKey
	}
	return err
}

// objectETag is the ETag an object is served with.
func objectETag(etags etagStore, bucket, key string, info fsys.Info) string {
	if info.Dir {
		return emptyMD5ETag()
	}
	return etags.get(bucket, key, info)
}

// deleteObjectHandler is DeleteObject: 204 whether or not the key existed,
// as S3.
type deleteObjectHandler struct{ e *env }

func (h *deleteObjectHandler) serve(c *call) error {
	tree, err := h.e.buckets.open(c.ctx, c.who, c.bucket, true)
	if err != nil {
		return err
	}
	if err := deleteKey(tree, c.key); err != nil {
		return err
	}
	h.e.etags.forget(c.bucket, c.key)
	writeEmpty(c, http.StatusNoContent)
	return nil
}

// deleteKey removes the object a key names, if there is one. A folder key
// removes the directory only when empty (a non-empty one is implicit in S3
// and stays). Directories the removal leaves empty are removed too, so a
// deleted object's "folder" disappears from listings as it does on S3 and
// MinIO.
func deleteKey(tree fsys.Tree, key string) error {
	name, dir := keyName(key)
	info, err := tree.Stat(name)
	if err != nil {
		return ignoreMissing(err)
	}
	if info.Dir != dir {
		return nil
	}
	err = tree.Remove(name)
	if dir && errors.Is(err, fsys.ErrNotEmpty) {
		return nil
	}
	if err != nil {
		return ignoreMissing(err)
	}
	pruneEmptyParents(tree, fsys.Parent(name))
	return nil
}

// ignoreMissing is nil for "not there" answers: deleting nothing succeeds.
func ignoreMissing(err error) error {
	if errors.Is(notFoundAsNoSuchKey(err), errNoSuchKey) {
		return nil
	}
	return err
}

// pruneEmptyParents removes dir and its ancestors while they are empty
// (never the share itself).
func pruneEmptyParents(tree fsys.Tree, dir string) {
	for dir != "" {
		if tree.Remove(dir) != nil {
			return
		}
		dir = fsys.Parent(dir)
	}
}
