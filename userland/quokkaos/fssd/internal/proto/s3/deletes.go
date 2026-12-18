package s3

import (
	"bytes"
	"crypto/md5" // #nosec G501 -- S3 defines ETag and Content-MD5 as MD5; integrity, not a security boundary
	"net/http"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// maxDeleteKeys is S3's limit on one DeleteObjects request.
const maxDeleteKeys = 1000

// deleteObjectsHandler is DeleteObjects (POST /bucket?delete): at most
// 1000 keys, the body's integrity proved by Content-MD5 or an
// x-amz-checksum-* (S3 requires one), every key checked as a single
// DeleteObject would be.
type deleteObjectsHandler struct{ e *env }

func (h *deleteObjectsHandler) serve(c *call) error {
	if !hasIntegrityHeader(c.r.Header) {
		return errMissingMD5
	}
	tree, err := h.e.buckets.open(c.ctx, c.who, c.bucket, true)
	if err != nil {
		return err
	}
	var req DeleteRequest
	raw, err := readXMLBody(c, h.e.cfg.MaxXMLBytes, &req)
	if err != nil {
		return err
	}
	if err := checkRawContentMD5(c.r.Header, raw); err != nil {
		return err
	}
	if err := checkDeleteCount(len(req.Objects)); err != nil {
		return err
	}
	res := DeleteResult{s3Doc: s3Doc{Xmlns: s3Namespace}}
	for _, o := range req.Objects {
		h.deleteOne(c, tree, o, req.Quiet, &res)
	}
	return writeXML(c, http.StatusOK, res)
}

// checkDeleteCount is S3's bound on one request: 1 to 1000 keys.
func checkDeleteCount(n int) error {
	if n == 0 {
		return errMalformedXML
	}
	if n > maxDeleteKeys {
		return errTooManyDeleteKeys
	}
	return nil
}

// deleteOne deletes one key into the answer: Deleted (unless quiet) or Error.
func (h *deleteObjectsHandler) deleteOne(c *call, tree fsys.Tree, o DeleteObjectID, quiet bool, res *DeleteResult) {
	err := error(nil)
	switch {
	case !validKey(o.Key):
		err = errInvalidKey
	case o.VersionID != "" && o.VersionID != "null":
		err = errNotImplemented
	default:
		err = deleteKey(tree, o.Key)
	}
	if err != nil {
		se := asS3Error(err)
		res.Errors = append(res.Errors, DeleteErrorEntry{Key: o.Key, Code: se.Code, Message: se.Message})
		return
	}
	h.e.etags.forget(c.bucket, o.Key)
	if !quiet {
		res.Deleted = append(res.Deleted, DeletedEntry{Key: o.Key})
	}
}

// hasIntegrityHeader reports whether a request proves its body: a
// Content-MD5, an x-amz-checksum-* header, or a checksum trailer.
func hasIntegrityHeader(h http.Header) bool {
	if h.Get("Content-Md5") != "" || h.Get("X-Amz-Trailer") != "" {
		return true
	}
	cs, err := headerChecksum(h)
	return err == nil && cs != nil
}

// checkRawContentMD5 checks a body already read against its Content-MD5.
func checkRawContentMD5(h http.Header, raw []byte) error {
	want, err := wantContentMD5(h)
	if err != nil || want == nil {
		return err
	}
	// nosemgrep: go.lang.security.audit.crypto.use_of_weak_crypto.use-of-md5
	sum := md5.Sum(raw) // #nosec G401 -- Content-MD5 is MD5 by definition
	if !bytes.Equal(sum[:], want) {
		return errBadDigest
	}
	return nil
}
