package s3

import (
	"bytes"
	"crypto/md5" // #nosec G501 -- S3 defines ETag and Content-MD5 as MD5; integrity, not a security boundary
	"errors"
	"io"
	"net/http"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// putObjectHandler is PutObject. The body goes through Tree.Create, so it
// is committed whole or not at all: a payload hash, chunk signature,
// checksum or Content-MD5 that does not match aborts the write. A key
// ending in "/" with an empty body makes the folder.
type putObjectHandler struct{ e *env }

func (h *putObjectHandler) serve(c *call) error {
	tree, err := h.e.buckets.open(c.ctx, c.who, c.bucket, true)
	if err != nil {
		return err
	}
	name, dir := keyName(c.key)
	if dir {
		return putFolder(c, tree, name)
	}
	wantMD5, err := wantContentMD5(c.r.Header)
	if err != nil {
		return err
	}
	body, err := bodyWithin(c, h.e.cfg.MaxObjectSize)
	if err != nil {
		return err
	}
	info, sum, err := writeObject(tree, name, body, wantMD5)
	if err != nil {
		return err
	}
	etag := md5ETag(sum)
	h.e.etags.put(c.bucket, c.key, info, etag)
	writeETagOnly(c, etag)
	return nil
}

// putFolder makes the directory a folder key names; its body must be
// empty (and still verified, so a forged empty body is refused too).
func putFolder(c *call, tree fsys.Tree, name string) error {
	if c.bodySize > 0 {
		return errDirBody
	}
	if _, err := io.Copy(io.Discard, &limitedBody{r: c.body, left: 0}); err != nil {
		if errors.Is(err, errEntityTooLarge) {
			return errDirBody
		}
		return err
	}
	if err := tree.MkdirAll(name); err != nil {
		return err
	}
	writeETagOnly(c, emptyMD5ETag())
	return nil
}

// wantContentMD5 is the Content-MD5 a request sent (nil when it sent none).
func wantContentMD5(h http.Header) ([]byte, error) {
	v := h.Get("Content-Md5")
	if v == "" {
		return nil, nil
	}
	return decodeContentMD5(v)
}

// writeObject writes src as the file name, all or nothing: parent folders
// are made as S3's implicit directories (and removed again if the write
// fails), the bytes go through Create, and any read error — a payload
// verifier's included — or an MD5 other than wantMD5 aborts it. It answers
// the new file's Info and MD5.
func writeObject(tree fsys.Tree, name string, src io.Reader, wantMD5 []byte) (fsys.Info, []byte, error) {
	made, err := makeParents(tree, fsys.Parent(name))
	if err != nil {
		return fsys.Info{}, nil, err
	}
	sum, err := createVerified(tree, name, src, wantMD5)
	if err != nil {
		removeDirs(tree, made)
		return fsys.Info{}, nil, err
	}
	info, err := tree.Stat(name)
	return info, sum, err
}

// createVerified is the Create, copy, verify, commit-or-abort sequence.
func createVerified(tree fsys.Tree, name string, src io.Reader, wantMD5 []byte) ([]byte, error) {
	wf, err := tree.Create(name)
	if err != nil {
		return nil, err
	}
	sum, _, err := copyHashed(wf, src)
	if err == nil && wantMD5 != nil && !bytes.Equal(sum, wantMD5) {
		err = errBadDigest
	}
	if err != nil {
		_ = wf.Abort()
		return nil, err
	}
	return sum, wf.Close()
}

// makeParents makes dir and its missing ancestors, answering the ones it
// made, deepest first, so a failed write can take them away again.
func makeParents(tree fsys.Tree, dir string) ([]string, error) {
	var missing []string
	for d := dir; d != ""; d = fsys.Parent(d) {
		info, err := tree.Stat(d)
		if err == nil {
			if !info.Dir {
				return nil, errParentIsObject
			}
			break
		}
		missing = append(missing, d)
	}
	if len(missing) == 0 {
		return nil, nil
	}
	return missing, tree.MkdirAll(dir)
}

// removeDirs removes directories a failed write made, deepest first;
// one that is no longer empty (another upload) stays.
func removeDirs(tree fsys.Tree, dirs []string) {
	for _, d := range dirs {
		if tree.Remove(d) != nil {
			return
		}
	}
}

// copyHashed copies src to dst, answering the MD5 and length of what passed.
func copyHashed(dst io.Writer, src io.Reader) ([]byte, int64, error) {
	// nosemgrep: go.lang.security.audit.crypto.use_of_weak_crypto.use-of-md5
	h := md5.New() // #nosec G401 -- S3 ETag is MD5 by definition
	n, err := io.Copy(io.MultiWriter(dst, h), src)
	return h.Sum(nil), n, err
}

// copyObjectHandler is CopyObject. The source bucket is opened for the
// caller exactly as the destination is — a copy can never read a bucket
// the caller could not GET from (the MinIO privilege-escalation class).
type copyObjectHandler struct{ e *env }

func (h *copyObjectHandler) serve(c *call) error {
	src, err := parseCopySource(c.r.Header.Get("X-Amz-Copy-Source"))
	if err != nil {
		return err
	}
	name, dir := keyName(c.key)
	if dir {
		return errDirBody
	}
	if src.bucket == c.bucket && src.key == c.key && !strings.EqualFold(c.r.Header.Get("X-Amz-Metadata-Directive"), "REPLACE") {
		return errCopyToItself
	}
	dst, err := h.e.buckets.open(c.ctx, c.who, c.bucket, true)
	if err != nil {
		return err
	}
	f, info, err := openCopySource(c, h.e, src)
	if err != nil {
		return err
	}
	defer closeQuietly(f)
	if info.Size > h.e.cfg.MaxObjectSize {
		return errEntityTooLarge
	}
	return h.write(c, dst, name, f)
}

// write commits the copy and answers CopyObjectResult.
func (h *copyObjectHandler) write(c *call, dst fsys.Tree, name string, src io.Reader) error {
	info, sum, err := writeObject(dst, name, src, nil)
	if err != nil {
		return err
	}
	etag := md5ETag(sum)
	h.e.etags.put(c.bucket, c.key, info, etag)
	return writeXML(c, http.StatusOK, CopyObjectResult{copyResultBase: copyResultBase{
		s3Doc: s3Doc{Xmlns: s3Namespace}, LastModified: isoTime(info.ModTime), ETag: quoteETag(etag),
	}})
}

// openCopySource opens a copy's source for the caller: its bucket with read
// access re-checked, the object a file, the x-amz-copy-source-if-*
// conditions applied (412 for any that fails, as S3).
func openCopySource(c *call, e *env, src copySource) (fsys.ReadFile, fsys.Info, error) {
	tree, err := e.buckets.open(c.ctx, c.who, src.bucket, false)
	if err != nil {
		return nil, fsys.Info{}, err
	}
	info, err := statObject(tree, src.key)
	if err != nil {
		return nil, fsys.Info{}, err
	}
	etag := e.etags.get(src.bucket, src.key, info)
	if evalPreconditions(c.r.Header, "X-Amz-Copy-Source-", etag, info.ModTime) != nil {
		return nil, fsys.Info{}, errPrecondition
	}
	f, err := tree.Open(src.key)
	if err != nil {
		return nil, fsys.Info{}, notFoundAsNoSuchKey(err)
	}
	return f, info, nil
}
