package s3

import (
	"bytes"
	"io"
	"net/http"
	"sort"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// bindingOf is the upload binding a request may act on: its bucket, its
// key, its caller.
func bindingOf(c *call) uploadMeta {
	return uploadMeta{Bucket: c.bucket, Key: c.key, Owner: c.who.User}
}

// openUpload is the bucket (with write access) and the checked binding of
// the upload a request names by ?uploadId.
func openUpload(c *call, e *env) (fsys.Tree, string, error) {
	tree, err := e.buckets.open(c.ctx, c.who, c.bucket, true)
	if err != nil {
		return nil, "", err
	}
	id := c.query.Get("uploadId")
	if _, err := e.uploads.meta(tree, id, bindingOf(c)); err != nil {
		return nil, "", err
	}
	return tree, id, nil
}

// createUploadHandler is CreateMultipartUpload (POST ?uploads).
type createUploadHandler struct{ e *env }

func (h *createUploadHandler) serve(c *call) error {
	if _, dir := keyName(c.key); dir {
		return errInvalidKey
	}
	tree, err := h.e.buckets.open(c.ctx, c.who, c.bucket, true)
	if err != nil {
		return err
	}
	meta := bindingOf(c)
	meta.Initiated = h.e.cfg.Now().Unix()
	id, err := h.e.uploads.create(tree, meta)
	if err != nil {
		return err
	}
	return writeXML(c, http.StatusOK, InitiateMultipartUploadResult{
		s3Doc: s3Doc{Xmlns: s3Namespace}, Bucket: c.bucket, Key: c.key, UploadID: id,
	})
}

// uploadPartHandler is UploadPart, and UploadPartCopy with copy set: the
// bytes are staged under a key of their own, then recorded in the manifest.
type uploadPartHandler struct {
	e    *env
	copy bool
}

func (h *uploadPartHandler) serve(c *call) error {
	n, ok := parsePartNumber(c.query.Get("partNumber"))
	if !ok {
		return errInvalidPartNumber
	}
	tree, id, err := openUpload(c, h.e)
	if err != nil {
		return err
	}
	src, closer, wantMD5, err := h.source(c)
	if err != nil {
		return err
	}
	if closer != nil {
		defer closeQuietly(closer)
	}
	rec, err := h.stage(tree, id, n, src, wantMD5)
	if err != nil {
		return err
	}
	if err := h.e.uploads.addPart(tree, id, rec); err != nil {
		discardStage(tree, rec.Stage)
		return err
	}
	return h.answer(c, rec)
}

// source is the part's bytes: the request body (bounded by MaxPartSize,
// with its Content-MD5), or a range of a copy source the caller may read.
func (h *uploadPartHandler) source(c *call) (io.Reader, io.Closer, []byte, error) {
	if !h.copy {
		wantMD5, err := wantContentMD5(c.r.Header)
		if err != nil {
			return nil, nil, nil, err
		}
		body, err := bodyWithin(c, h.e.cfg.MaxPartSize)
		return body, nil, wantMD5, err
	}
	src, err := parseCopySource(c.r.Header.Get("X-Amz-Copy-Source"))
	if err != nil {
		return nil, nil, nil, err
	}
	f, info, err := openCopySource(c, h.e, src)
	if err != nil {
		return nil, nil, nil, err
	}
	sec, err := h.copyRange(c, f, info)
	if err != nil {
		_ = f.Close()
		return nil, nil, nil, err
	}
	return sec, f, nil, nil
}

// copyRange is the part of a copy source x-amz-copy-source-range names
// (all of it when absent), within MaxPartSize.
func (h *uploadPartHandler) copyRange(c *call, f fsys.ReadFile, info fsys.Info) (io.Reader, error) {
	rng := byteRange{start: 0, end: info.Size - 1}
	if v := c.r.Header.Get("X-Amz-Copy-Source-Range"); v != "" {
		var err error
		if rng, err = parseCopyRange(v, info.Size); err != nil {
			return nil, err
		}
	}
	length := rng.end - rng.start + 1
	if length > h.e.cfg.MaxPartSize {
		return nil, errEntityTooLarge
	}
	return io.NewSectionReader(f, rng.start, length), nil
}

// stage writes a part's bytes to a fresh staged file; anything wrong (a
// read error from a verifier, a Content-MD5 mismatch) discards it.
func (h *uploadPartHandler) stage(tree fsys.Tree, id string, n int, src io.Reader, wantMD5 []byte) (partRecord, error) {
	key := partStageKey(id, n, newPartSalt())
	st, err := tree.Stage(key)
	if err != nil {
		return partRecord{}, err
	}
	sum, size, err := copyHashed(io.NewOffsetWriter(st, 0), src)
	if err == nil && wantMD5 != nil && !bytes.Equal(sum, wantMD5) {
		err = errBadDigest
	}
	if err != nil {
		_ = st.Discard()
		return partRecord{}, err
	}
	if err := st.Close(); err != nil {
		discardStage(tree, key)
		return partRecord{}, err
	}
	return partRecord{Number: n, Stage: key, ETag: md5ETag(sum), Size: size, Modified: h.e.cfg.Now().Unix()}, nil
}

// answer is UploadPart's ETag header, or UploadPartCopy's CopyPartResult.
func (h *uploadPartHandler) answer(c *call, rec partRecord) error {
	if !h.copy {
		writeETagOnly(c, rec.ETag)
		return nil
	}
	return writeXML(c, http.StatusOK, CopyPartResult{copyResultBase: copyResultBase{
		s3Doc: s3Doc{Xmlns: s3Namespace}, LastModified: isoTime(h.e.cfg.Now()), ETag: quoteETag(rec.ETag),
	}})
}

// completeUploadHandler is CompleteMultipartUpload: the named parts, in
// ascending order and with matching ETags, concatenated into the object
// through Tree.Create (all or nothing); its ETag is S3's md5-of-md5s-N.
type completeUploadHandler struct{ e *env }

func (h *completeUploadHandler) serve(c *call) error {
	tree, id, err := openUpload(c, h.e)
	if err != nil {
		return err
	}
	var req CompleteMultipartUpload
	if _, err := readXMLBody(c, h.e.cfg.MaxXMLBytes, &req); err != nil {
		return err
	}
	if err := checkPartOrder(req.Parts); err != nil {
		return err
	}
	if err := h.e.uploads.claim(id); err != nil {
		return err
	}
	info, etag, err := h.assemble(tree, id, c.key, req.Parts)
	if err != nil {
		h.e.uploads.release(id)
		return err
	}
	_ = h.e.uploads.finish(tree, id)
	h.e.etags.put(c.bucket, c.key, info, etag)
	return writeXML(c, http.StatusOK, CompleteMultipartUploadResult{
		s3Doc: s3Doc{Xmlns: s3Namespace}, Location: "/" + c.bucket + "/" + c.key,
		Bucket: c.bucket, Key: c.key, ETag: quoteETag(etag),
	})
}

// assemble writes the selected parts, back to back, as the object.
func (h *completeUploadHandler) assemble(tree fsys.Tree, id, key string, req []CompletePart) (fsys.Info, string, error) {
	recs, err := h.e.uploads.parts(tree, id)
	if err != nil {
		return fsys.Info{}, "", err
	}
	sel, err := selectParts(req, recs, h.e.cfg.MinPartSize)
	if err != nil {
		return fsys.Info{}, "", err
	}
	pr := &partsReader{tree: tree, parts: sel}
	defer pr.closeCurrent()
	name, _ := keyName(key)
	info, _, err := writeObject(tree, name, pr, nil)
	return info, multipartETag(sel), err
}

// abortUploadHandler is AbortMultipartUpload: every staged file removed.
type abortUploadHandler struct{ e *env }

func (h *abortUploadHandler) serve(c *call) error {
	tree, id, err := openUpload(c, h.e)
	if err != nil {
		return err
	}
	if err := h.e.uploads.claim(id); err != nil {
		return err
	}
	_ = h.e.uploads.finish(tree, id)
	writeEmpty(c, http.StatusNoContent)
	return nil
}

// listPartsHandler is ListParts: part-number-marker and max-parts (≤ 1000).
type listPartsHandler struct{ e *env }

func (h *listPartsHandler) serve(c *call) error {
	tree, id, err := openUpload(c, h.e)
	if err != nil {
		return err
	}
	maxParts, err := parseMaxKeys(c.query.Get("max-parts"), maxListKeys, maxListKeys)
	if err != nil {
		return err
	}
	marker, err := parseMaxKeys(c.query.Get("part-number-marker"), 0, maxPartNumber)
	if err != nil {
		return err
	}
	recs, err := h.e.uploads.parts(tree, id)
	if err != nil {
		return err
	}
	out := ListPartsResult{
		s3Doc: s3Doc{Xmlns: s3Namespace}, Bucket: c.bucket, Key: c.key, UploadID: id,
		PartNumberMarker: marker, MaxParts: maxParts, Initiator: ownerOf(c.who.User),
		Owner: ownerOf(c.who.User), StorageClass: "STANDARD",
	}
	fillParts(&out, recs, marker, maxParts)
	return writeXML(c, http.StatusOK, out)
}

// fillParts pages the parts after marker into a ListParts answer.
func fillParts(out *ListPartsResult, recs map[int]partRecord, marker, maxParts int) {
	nums := make([]int, 0, len(recs))
	for n := range recs {
		if n > marker {
			nums = append(nums, n)
		}
	}
	sort.Ints(nums)
	for i, n := range nums {
		if i == maxParts {
			out.IsTruncated = true
			break
		}
		r := recs[n]
		out.Parts = append(out.Parts, PartEntry{
			PartNumber: n, LastModified: isoTime(unixTime(r.Modified)), ETag: quoteETag(r.ETag), Size: r.Size,
		})
		out.NextPartNumberMarker = n
	}
}

// listUploadsHandler is ListMultipartUploads (minimal): the caller's own
// uploads in progress in this bucket that this process knows, by prefix,
// at most max-uploads (≤ 1000).
type listUploadsHandler struct{ e *env }

func (h *listUploadsHandler) serve(c *call) error {
	if _, err := h.e.buckets.open(c.ctx, c.who, c.bucket, false); err != nil {
		return err
	}
	maxUploads, err := parseMaxKeys(c.query.Get("max-uploads"), maxListKeys, maxListKeys)
	if err != nil {
		return err
	}
	prefix := c.query.Get("prefix")
	out := ListMultipartUploadsResult{s3Doc: s3Doc{Xmlns: s3Namespace}, Bucket: c.bucket, Prefix: prefix, MaxUploads: maxUploads}
	for _, u := range h.e.uploads.list(c.bucket, c.who.User) {
		if !strings.HasPrefix(u.Meta.Key, prefix) {
			continue
		}
		if len(out.Uploads) == maxUploads {
			out.IsTruncated = true
			break
		}
		out.Uploads = append(out.Uploads, UploadEntry{
			Key: u.Meta.Key, UploadID: u.ID, Initiator: ownerOf(u.Meta.Owner), Owner: ownerOf(u.Meta.Owner),
			StorageClass: "STANDARD", Initiated: isoTime(unixTime(u.Meta.Initiated)),
		})
	}
	return writeXML(c, http.StatusOK, out)
}

// unixTime is a manifest's Unix seconds as a time.
func unixTime(sec int64) time.Time {
	return time.Unix(sec, 0)
}
