package s3

import (
	"encoding/xml"
	"io"
	"mime"
	"net/http"
	"path"
	"strconv"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// defaultContentType is what an object with no known extension is served as.
const defaultContentType = "application/octet-stream"

// Response header names set in more than one place.
const (
	headerContentLength = "Content-Length"
	headerLastModified  = "Last-Modified"
)

// writeXML answers status with an S3 XML document (no body for HEAD).
func writeXML(c *call, status int, v any) error {
	body, err := xml.Marshal(v)
	if err != nil {
		return errInternal
	}
	h := c.w.Header()
	h.Set("Content-Type", "application/xml")
	h.Set(headerContentLength, strconv.Itoa(len(xml.Header)+len(body)))
	c.w.WriteHeader(status)
	if c.r.Method == http.MethodHead {
		return nil
	}
	if _, err := io.WriteString(c.w, xml.Header); err != nil {
		return nil //nolint:nilerr // the client went away; nothing more to answer
	}
	_, _ = c.w.Write(body)
	return nil
}

// writeError answers an S3 error document: code, message, the resource
// (the request's own path) and the request id — never a host path, an OS
// error or anything secret. 304 has no body by definition.
func writeError(c *call, e *s3Error) {
	if e.Status == http.StatusNotModified {
		c.w.WriteHeader(e.Status)
		return
	}
	c.w.Header().Del("ETag")
	c.w.Header().Del(headerLastModified)
	_ = writeXML(c, e.Status, ErrorResponse{
		Code: e.Code, Message: e.Message, Resource: c.r.URL.Path, RequestID: c.id,
	})
}

// writeEmpty answers a status with no body.
func writeEmpty(c *call, status int) {
	c.w.Header().Set(headerContentLength, "0")
	c.w.WriteHeader(status)
}

// writeETagOnly answers 200 with an ETag header and no body (PutObject,
// UploadPart).
func writeETagOnly(c *call, etag string) {
	c.w.Header().Set("ETag", quoteETag(etag))
	writeEmpty(c, http.StatusOK)
}

// setObjectHeaders is the metadata of an object being served.
func setObjectHeaders(w http.ResponseWriter, key string, info fsys.Info, etag string, length int64) {
	h := w.Header()
	h.Set("Content-Type", contentTypeOf(key))
	h.Set(headerContentLength, strconv.FormatInt(length, 10))
	h.Set(headerLastModified, info.ModTime.UTC().Format(http.TimeFormat))
	h.Set("ETag", quoteETag(etag))
	h.Set("Accept-Ranges", "bytes")
}

// setValidators is the ETag and Last-Modified a conditional answer carries.
func setValidators(w http.ResponseWriter, info fsys.Info, etag string) {
	w.Header().Set("ETag", quoteETag(etag))
	w.Header().Set(headerLastModified, info.ModTime.UTC().Format(http.TimeFormat))
}

// setContentRange is a 206's (or a 416's) Content-Range.
func setContentRange(w http.ResponseWriter, rng byteRange, size int64, ok bool) {
	if !ok {
		w.Header().Set("Content-Range", "bytes */"+strconv.FormatInt(size, 10))
		return
	}
	w.Header().Set("Content-Range", "bytes "+strconv.FormatInt(rng.start, 10)+"-"+
		strconv.FormatInt(rng.end, 10)+"/"+strconv.FormatInt(size, 10))
}

// contentTypeOf is an object's media type by its extension (video and
// images play in a browser from a presigned URL).
func contentTypeOf(key string) string {
	if t := mime.TypeByExtension(path.Ext(key)); t != "" {
		return t
	}
	return defaultContentType
}

// objectEntries is a listing's objects as XML entries.
func objectEntries(bucket string, res listResult, etags etagStore, enc bool) []ObjectEntry {
	out := make([]ObjectEntry, 0, len(res.objects))
	for _, o := range res.objects {
		etag := emptyMD5ETag()
		if !o.info.Dir {
			etag = etags.get(bucket, o.key, o.info)
		}
		out = append(out, ObjectEntry{
			Key: encodeListValue(o.key, enc), LastModified: isoTime(o.info.ModTime),
			ETag: quoteETag(etag), Size: o.info.Size, StorageClass: "STANDARD",
		})
	}
	return out
}

// commonPrefixes is a listing's rolled-up prefixes as XML entries.
func commonPrefixes(res listResult, enc bool) []CommonPrefix {
	out := make([]CommonPrefix, 0, len(res.prefixes))
	for _, p := range res.prefixes {
		out = append(out, CommonPrefix{Prefix: encodeListValue(p, enc)})
	}
	return out
}

// listBase is the part of a listing answer V1 and V2 share.
func listBase(c *call, q listQuery, res listResult, etags etagStore, enc bool) listBucketBase {
	b := listBucketBase{
		s3Doc: s3Doc{Xmlns: s3Namespace}, Name: c.bucket, Prefix: encodeListValue(q.prefix, enc),
		Delimiter: encodeListValue(q.delimiter, enc), MaxKeys: q.maxKeys, IsTruncated: res.truncated,
		Contents: objectEntries(c.bucket, res, etags, enc), CommonPrefixes: commonPrefixes(res, enc),
	}
	if enc {
		b.EncodingType = "url"
	}
	return b
}

// ownerOf is the fssd user as S3's Owner.
func ownerOf(user string) Owner {
	return Owner{ID: user, DisplayName: user}
}

// streamChunk is how much of an object one response write carries.
const streamChunk = 64 << 10

// streamBody copies an object to the client, each write given idleWrite to
// make progress so a reader that stops reading frees its slot. Once the
// headers are out an error can only end the connection, so none is
// returned.
func streamBody(c *call, src io.Reader, idleWrite time.Duration) {
	ctl := http.NewResponseController(c.w)
	buf := make([]byte, streamChunk)
	for {
		n, err := src.Read(buf)
		if n > 0 {
			_ = ctl.SetWriteDeadline(time.Now().Add(idleWrite))
			if _, werr := c.w.Write(buf[:n]); werr != nil {
				return
			}
		}
		if err != nil {
			return
		}
	}
}
