package s3

import (
	"bytes"
	"crypto/md5" // #nosec G501 -- S3 defines ETag and Content-MD5 as MD5; integrity, not a security boundary
	"crypto/sha256"
	"encoding/base64"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"net"
	"net/http"
	"net/url"
	"sort"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// Limits of the request syntax fssd accepts.
const (
	maxKeyBytes       = 1024 // S3's own limit on a key
	maxQueryParams    = 100
	maxSignedHeaders  = 64
	maxPartNumber     = 10000
	maxListKeys       = 1000
	uploadIDHexLength = 32
	amzDateLayout     = "20060102T150405Z"
	isoLayout         = "2006-01-02T15:04:05.000Z"
	authAlgorithm     = "AWS4-HMAC-SHA256"
	scopeTerminator   = "aws4_request"
)

// uriEncode is AWS's UriEncode: every byte but the unreserved characters
// (A-Z a-z 0-9 - _ . ~) as %XX in upper case, and "/" kept as it is unless
// encodeSlash (a query component encodes it, a path does not).
func uriEncode(s string, encodeSlash bool) string {
	const hexDigits = "0123456789ABCDEF"
	var b strings.Builder
	b.Grow(len(s) + len(s)/2)
	for i := 0; i < len(s); i++ {
		c := s[i]
		if isUnreserved(c) || (c == '/' && !encodeSlash) {
			b.WriteByte(c)
			continue
		}
		b.WriteByte('%')
		b.WriteByte(hexDigits[c>>4])
		b.WriteByte(hexDigits[c&15])
	}
	return b.String()
}

// isUnreserved reports whether SigV4 leaves a byte unencoded.
func isUnreserved(c byte) bool {
	return c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' || c >= '0' && c <= '9' ||
		c == '-' || c == '_' || c == '.' || c == '~'
}

// parseRawQuery decodes a raw query string exactly once, the way it was
// signed: "+" stays "+" (clients encode a space as %20), a parameter with
// no "=" has an empty value, and a bad escape or too many parameters is
// an error. The handlers read this same map, so what is executed is what
// was signed.
func parseRawQuery(raw string) (url.Values, error) {
	q := url.Values{}
	if raw == "" {
		return q, nil
	}
	parts := strings.Split(raw, "&")
	if len(parts) > maxQueryParams {
		return nil, errInvalidQuery
	}
	for _, p := range parts {
		if p == "" {
			continue
		}
		k, v, _ := strings.Cut(p, "=")
		dk, err1 := url.PathUnescape(k)
		dv, err2 := url.PathUnescape(v)
		if err1 != nil || err2 != nil || dk == "" {
			return nil, errInvalidQuery
		}
		q[dk] = append(q[dk], dv)
	}
	return q, nil
}

// canonicalQuery is SigV4's CanonicalQueryString: every parameter but skip,
// name and value UriEncoded, sorted by name and then value.
func canonicalQuery(q url.Values, skip string) string {
	pairs := make([]string, 0, len(q))
	for k, vs := range q {
		if k == skip {
			continue
		}
		ek := uriEncode(k, true)
		for _, v := range vs {
			pairs = append(pairs, ek+"="+uriEncode(v, true))
		}
	}
	sort.Strings(pairs)
	return strings.Join(pairs, "&")
}

// trimHeaderValue is SigV4's Trimall: outer space removed and every run of
// inner whitespace one space.
func trimHeaderValue(v string) string {
	return strings.Join(strings.Fields(v), " ")
}

// parseAuthorization reads "AWS4-HMAC-SHA256 Credential=..., SignedHeaders=...,
// Signature=..." strictly: each part exactly once, the signature 64 hex.
func parseAuthorization(v string) (authHeader, error) {
	rest, ok := strings.CutPrefix(v, authAlgorithm+" ")
	if !ok {
		return authHeader{}, errAuthMalformed
	}
	fields := map[string]string{}
	for _, part := range strings.Split(rest, ",") {
		k, val, found := strings.Cut(strings.TrimSpace(part), "=")
		if _, dup := fields[k]; !found || dup {
			return authHeader{}, errAuthMalformed
		}
		fields[k] = val
	}
	return authFromFields(fields["Credential"], fields["SignedHeaders"], fields["Signature"], errAuthMalformed)
}

// authFromFields builds an authHeader from its three textual parts (the
// header form and the presigned form share it), answering bad on any flaw.
func authFromFields(credential, signed, signature string, bad *s3Error) (authHeader, error) {
	scope, err := parseCredential(credential)
	if err != nil {
		return authHeader{}, bad
	}
	headers, err := parseSignedHeaders(signed)
	if err != nil || !isLowerHex(signature, sha256.Size*2) {
		return authHeader{}, bad
	}
	return authHeader{Scope: scope, SignedHeaders: headers, Signature: signature}, nil
}

// parseCredential reads "<key>/<yyyymmdd>/<region>/<service>/aws4_request".
func parseCredential(s string) (authScope, error) {
	p := strings.Split(s, "/")
	if len(p) != 5 || p[0] == "" || p[2] == "" || p[3] == "" || p[4] != scopeTerminator {
		return authScope{}, errAuthMalformed
	}
	if len(p[1]) != 8 || !allDigits(p[1]) {
		return authScope{}, errAuthMalformed
	}
	return authScope{AccessKey: p[0], Date: p[1], Region: p[2], Service: p[3]}, nil
}

// parseSignedHeaders reads "host;x-amz-date": lower case, strictly sorted,
// no empty or repeated name, at most maxSignedHeaders.
func parseSignedHeaders(s string) ([]string, error) {
	names := strings.Split(s, ";")
	if s == "" || len(names) > maxSignedHeaders {
		return nil, errAuthMalformed
	}
	for i, n := range names {
		if n == "" || n != strings.ToLower(n) || (i > 0 && names[i-1] >= n) {
			return nil, errAuthMalformed
		}
	}
	return names, nil
}

// isLowerHex reports whether s is exactly n lower-case hex digits.
func isLowerHex(s string, n int) bool {
	if len(s) != n {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c < '0' || c > '9') && (c < 'a' || c > 'f') {
			return false
		}
	}
	return true
}

// allDigits reports whether s is a non-empty run of ASCII digits (no sign).
func allDigits(s string) bool {
	if s == "" {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

// parseAmzDate reads an ISO 8601 basic time ("20130524T000000Z").
func parseAmzDate(s string) (time.Time, error) {
	t, err := time.Parse(amzDateLayout, s)
	if err != nil {
		return time.Time{}, errAuthMalformed
	}
	return t, nil
}

// validKey reports whether an S3 key may name a file (or, ending in "/", a
// folder) in a share. Keys are opaque to S3 but not to a filesystem, so
// anything that would alias another name is refused rather than repaired:
// "..", ".", empty segments (but a trailing "/"), a leading "/", NUL,
// backslash, control characters, the reserved area, and over-long keys.
func validKey(key string) bool {
	if key == "" || len(key) > maxKeyBytes || !utf8.ValidString(key) {
		return false
	}
	base := strings.TrimSuffix(key, "/")
	if base == "" {
		return false
	}
	for _, seg := range strings.Split(base, "/") {
		if seg == "" || seg == "." || seg == ".." {
			return false
		}
	}
	clean, err := fsys.Clean(base)
	return err == nil && clean == base
}

// keyName is a valid key as a Tree name, and whether it names a folder.
func keyName(key string) (string, bool) {
	return strings.TrimSuffix(key, "/"), strings.HasSuffix(key, "/")
}

// validBucket reports whether a bucket (share) name is well-formed: one
// clean path component.
func validBucket(b string) bool {
	if b == "" || len(b) > 255 || strings.ContainsRune(b, '/') || b == "." || b == ".." {
		return false
	}
	clean, err := fsys.Clean(b)
	return err == nil && clean == b
}

// validUploadID reports whether id has the shape New makes: 32 lower hex.
// Nothing else is ever turned into a staging key.
func validUploadID(id string) bool {
	return isLowerHex(id, uploadIDHexLength)
}

// splitBucketKey is a path-style request path's bucket and key.
func splitBucketKey(path string) (string, string) {
	p := strings.TrimPrefix(path, "/")
	bucket, key, _ := strings.Cut(p, "/")
	return bucket, key
}

// vhostBucket is the bucket a virtual-host-style Host names under domain.
func vhostBucket(host, domain string) (string, bool) {
	if domain == "" {
		return "", false
	}
	if h, _, err := net.SplitHostPort(host); err == nil {
		host = h
	}
	host = strings.ToLower(host)
	bucket, ok := strings.CutSuffix(host, "."+strings.ToLower(domain))
	return bucket, ok && bucket != ""
}

// parseRange is one "bytes=" range of a size-byte object. A header that is
// malformed, or asks for several ranges, is ignored (RFC 9110 allows it,
// and S3 serves one range at most); a range starting past the end is 416.
func parseRange(h string, size int64) (byteRange, rangeOutcome) {
	spec, ok := strings.CutPrefix(strings.TrimSpace(h), "bytes=")
	if !ok || strings.Contains(spec, ",") {
		return byteRange{}, rangeNone
	}
	first, last, ok := strings.Cut(strings.TrimSpace(spec), "-")
	if !ok {
		return byteRange{}, rangeNone
	}
	if first == "" {
		return suffixRange(last, size)
	}
	return boundedRange(first, last, size)
}

// suffixRange is "bytes=-n": the last n bytes.
func suffixRange(n string, size int64) (byteRange, rangeOutcome) {
	count, err := strconv.ParseInt(n, 10, 64)
	if !allDigits(n) || err != nil {
		return byteRange{}, rangeNone
	}
	if count == 0 || size == 0 {
		return byteRange{}, rangeUnsatisfiable
	}
	return byteRange{start: max(0, size-count), end: size - 1}, rangeOK
}

// boundedRange is "bytes=a-" or "bytes=a-b".
func boundedRange(first, last string, size int64) (byteRange, rangeOutcome) {
	start, err := strconv.ParseInt(first, 10, 64)
	if !allDigits(first) || err != nil {
		return byteRange{}, rangeNone
	}
	end := size - 1
	if last != "" {
		e, err := strconv.ParseInt(last, 10, 64)
		if !allDigits(last) || err != nil || e < start {
			return byteRange{}, rangeNone
		}
		end = min(e, size-1)
	}
	if start >= size {
		return byteRange{}, rangeUnsatisfiable
	}
	return byteRange{start: start, end: end}, rangeOK
}

// parseCopyRange is x-amz-copy-source-range: "bytes=a-b", both given and
// inside the size-byte source, or InvalidRange.
func parseCopyRange(v string, size int64) (byteRange, error) {
	spec, ok := strings.CutPrefix(v, "bytes=")
	first, last, ok2 := strings.Cut(spec, "-")
	if !ok || !ok2 || !allDigits(first) || !allDigits(last) {
		return byteRange{}, errInvalidRange
	}
	start, err1 := strconv.ParseInt(first, 10, 64)
	end, err2 := strconv.ParseInt(last, 10, 64)
	if err1 != nil || err2 != nil || start > end || end >= size {
		return byteRange{}, errInvalidRange
	}
	return byteRange{start: start, end: end}, nil
}

// encodeToken is an opaque continuation token for the key a page ended at.
func encodeToken(key string) string {
	return base64.RawURLEncoding.EncodeToString([]byte(key))
}

// decodeToken reverses encodeToken, refusing anything it could not have made.
func decodeToken(tok string) (string, error) {
	b, err := base64.RawURLEncoding.DecodeString(tok)
	if err != nil || len(b) > maxKeyBytes || !utf8.Valid(b) {
		return "", errInvalidToken
	}
	return string(b), nil
}

// rollup is the common prefix a key folds into under prefix and delimiter:
// the key up to and including the first delimiter after prefix, or "" when
// the key does not fold.
func rollup(key, prefix, delim string) string {
	if delim == "" || !strings.HasPrefix(key, prefix) {
		return ""
	}
	i := strings.Index(key[len(prefix):], delim)
	if i < 0 {
		return ""
	}
	return key[:len(prefix)+i+len(delim)]
}

// entrySortName is the name an entry sorts by among its siblings in key
// order: a directory's keys all start with "name/".
func entrySortName(info fsys.Info) string {
	if info.Dir {
		return info.Name + "/"
	}
	return info.Name
}

// stableETag is the ETag of a file fssd did not write (or whose MD5 it no
// longer knows): a hash of size and modification time, cheap on a slow
// board. It ends "-1" so clients that verify an MD5-shaped ETag against
// the content (as they may for a non-multipart ETag) do not try to.
func stableETag(info fsys.Info) string {
	var b [16]byte
	binary.BigEndian.PutUint64(b[:8], uint64(info.Size))               // #nosec G115 -- only the bit pattern is hashed
	binary.BigEndian.PutUint64(b[8:], uint64(info.ModTime.UnixNano())) // #nosec G115 -- only the bit pattern is hashed
	sum := sha256.Sum256(b[:])
	return hex.EncodeToString(sum[:16]) + "-1"
}

// md5ETag is a simple object's ETag: its MD5 in hex.
func md5ETag(sum []byte) string {
	return hex.EncodeToString(sum)
}

// emptyMD5ETag is the ETag of no bytes (a folder marker).
func emptyMD5ETag() string {
	// nosemgrep: go.lang.security.audit.crypto.use_of_weak_crypto.use-of-md5
	sum := md5.Sum(nil) // #nosec G401 -- S3 ETag is MD5 by definition
	return md5ETag(sum[:])
}

// multipartETag is S3's multipart ETag: the MD5 of the parts' binary MD5s
// concatenated, then "-" and the number of parts.
func multipartETag(parts []selectedPart) string {
	// nosemgrep: go.lang.security.audit.crypto.use_of_weak_crypto.use-of-md5
	h := md5.New() // #nosec G401 -- S3 ETag is MD5 by definition
	for _, p := range parts {
		h.Write(p.md5)
	}
	return hex.EncodeToString(h.Sum(nil)) + "-" + strconv.Itoa(len(parts))
}

// quoteETag is an ETag as headers and XML carry it.
func quoteETag(etag string) string {
	return `"` + etag + `"`
}

// unquoteETag is an ETag a client sent, without quotes, W/ or case.
func unquoteETag(s string) string {
	s = strings.TrimPrefix(strings.TrimSpace(s), "W/")
	return strings.ToLower(strings.Trim(s, `"`))
}

// etagListMatches reports whether an If-Match / If-None-Match list names
// etag (or is "*").
func etagListMatches(list, etag string) bool {
	for _, e := range strings.Split(list, ",") {
		e = strings.TrimSpace(e)
		if e == "*" || unquoteETag(e) == etag {
			return true
		}
	}
	return false
}

// evalPreconditions applies RFC 9110's conditional headers (named with
// prefix: "" for GET, "X-Amz-Copy-Source-" for a copy's source) to an
// object: nil to go ahead, errPrecondition, or errNotModified.
func evalPreconditions(h http.Header, prefix, etag string, mod time.Time) *s3Error {
	mod = mod.Truncate(time.Second)
	if im := h.Get(prefix + "If-Match"); im != "" && !etagListMatches(im, etag) {
		return errPrecondition
	} else if im == "" && changedSince(h.Get(prefix+"If-Unmodified-Since"), mod) {
		return errPrecondition
	}
	if inm := h.Get(prefix + "If-None-Match"); inm != "" && etagListMatches(inm, etag) {
		return errNotModified
	} else if inm == "" && notChangedSince(h.Get(prefix+"If-Modified-Since"), mod) {
		return errNotModified
	}
	return nil
}

// changedSince reports whether mod is after an HTTP date (false when the
// date is absent or malformed, as RFC 9110 requires).
func changedSince(date string, mod time.Time) bool {
	t, err := http.ParseTime(date)
	return date != "" && err == nil && mod.After(t)
}

// notChangedSince reports whether mod is at or before an HTTP date.
func notChangedSince(date string, mod time.Time) bool {
	t, err := http.ParseTime(date)
	return date != "" && err == nil && !mod.After(t)
}

// parseCopySource reads x-amz-copy-source ("bucket/key", URL-encoded, a
// leading "/" allowed, "?versionId=null" allowed). It is decoded exactly
// once and the key must then pass validKey, so "%2e%2e%2f" is "../" and
// refused, never resolved.
func parseCopySource(v string) (copySource, error) {
	raw, qs, _ := strings.Cut(v, "?")
	if qs != "" {
		q, err := parseRawQuery(qs)
		if err != nil || len(q) != 1 || !q.Has("versionId") || (q.Get("versionId") != "null" && q.Get("versionId") != "") {
			return copySource{}, errCopyVersion
		}
	}
	dec, err := url.PathUnescape(raw)
	if err != nil {
		return copySource{}, errInvalidCopySource
	}
	bucket, key := splitBucketKey(dec)
	if !validBucket(bucket) || !validKey(key) || strings.HasSuffix(key, "/") {
		return copySource{}, errInvalidCopySource
	}
	return copySource{bucket: bucket, key: key}, nil
}

// parsePartNumber reads a part number: 1 to 10000.
func parsePartNumber(s string) (int, bool) {
	if !allDigits(s) || len(s) > 5 {
		return 0, false
	}
	n, err := strconv.Atoi(s)
	return n, err == nil && n >= 1 && n <= maxPartNumber
}

// parseMaxKeys reads max-keys (or max-parts, max-uploads): absent is def,
// past limit is limit, anything but digits is an error.
func parseMaxKeys(s string, def, limit int) (int, error) {
	if s == "" {
		return def, nil
	}
	if !allDigits(s) {
		return 0, errInvalidMaxKeys
	}
	if len(s) > 9 {
		return limit, nil
	}
	n, err := strconv.Atoi(s)
	if err != nil {
		return 0, errInvalidMaxKeys
	}
	return min(n, limit), nil
}

// isoTime is a time as S3's XML writes it.
func isoTime(t time.Time) string {
	return t.UTC().Format(isoLayout)
}

// manifestKey is the staging key of an upload's manifest.
func manifestKey(id string) string {
	return "s3m-" + id
}

// partStageKey is the staging key of one upload of one part; salt makes a
// part uploaded again (or twice at once) land in a file of its own.
func partStageKey(id string, n int, salt string) string {
	return "s3p-" + id + "-" + strconv.Itoa(n) + "-" + salt
}

// isPartStageKey reports whether key is one of upload id's part files —
// a manifest line naming anything else is ignored.
func isPartStageKey(id, key string) bool {
	return strings.HasPrefix(key, "s3p-"+id+"-") && fsys.ValidStageKey(key)
}

// clientIP is a remote address without its port.
func clientIP(remoteAddr string) string {
	if h, _, err := net.SplitHostPort(remoteAddr); err == nil {
		return h
	}
	return remoteAddr
}

// encodeListValue is a key or prefix as a listing writes it: as it is, or
// UriEncoded (slashes kept) for encoding-type=url.
func encodeListValue(s string, urlEncode bool) string {
	if !urlEncode {
		return s
	}
	return uriEncode(s, false)
}

// decodeContentMD5 reads a Content-MD5 header: base64 of 16 bytes.
func decodeContentMD5(v string) ([]byte, error) {
	b, err := base64.StdEncoding.DecodeString(strings.TrimSpace(v))
	if err != nil || len(b) != md5.Size {
		return nil, errInvalidDigest
	}
	return b, nil
}

// isBodyCut reports whether an error is a request body ending early.
func isBodyCut(err error) bool {
	return errors.Is(err, io.ErrUnexpectedEOF)
}

// zeroBytes overwrites key material in place (Rule 22).
func zeroBytes(b []byte) {
	for i := range b {
		b[i] = 0
	}
}

// listStartDir is the deepest directory a listing under prefix can start
// in: everything up to the prefix's last "/".
func listStartDir(prefix string) string {
	if i := strings.LastIndexByte(prefix, '/'); i >= 0 {
		return prefix[:i]
	}
	return ""
}

// keyRelevant reports whether a key (a directory's "dir/" included) can
// matter to a listing under prefix: it has the prefix, or it is a
// directory the prefix lies inside.
func keyRelevant(key, prefix string, dir bool) bool {
	return strings.HasPrefix(key, prefix) || (dir && strings.HasPrefix(prefix, key))
}

// sortByKeyOrder sorts a directory's entries into S3 key order.
func sortByKeyOrder(entries []fsys.Info) {
	sort.Slice(entries, func(i, j int) bool { return entrySortName(entries[i]) < entrySortName(entries[j]) })
}

// orDefault is v, or d when v is its type's zero value.
func orDefault[T comparable](v, d T) T {
	var zero T
	if v == zero {
		return d
	}
	return v
}

// sameBinding reports whether two uploads are bound to the same bucket,
// key and user.
func sameBinding(a, b uploadMeta) bool {
	return a.Bucket == b.Bucket && a.Key == b.Key && a.Owner == b.Owner
}

// parseManifestParts reads a manifest's part lines (after the binding
// line). A line that is not a well-formed record of this upload — bad
// JSON, a part number out of range, a staging key not of this upload — is
// skipped, so a damaged manifest can never name a file outside its upload.
func parseManifestParts(id string, buf []byte) manifest {
	m := manifest{latest: map[int]partRecord{}}
	lines := bytes.Split(buf, []byte("\n"))
	for _, l := range lines[1:] {
		var r partRecord
		if len(l) == 0 || json.Unmarshal(l, &r) != nil || !validPartRecord(id, r) {
			continue
		}
		m.stages = append(m.stages, r.Stage)
		m.latest[r.Number] = r
	}
	return m
}

// validPartRecord reports whether a manifest record is one of upload id's.
func validPartRecord(id string, r partRecord) bool {
	return r.Number >= 1 && r.Number <= maxPartNumber && r.Size >= 0 &&
		isPartStageKey(id, r.Stage) && isLowerHex(r.ETag, md5.Size*2)
}

// checkPartOrder checks a CompleteMultipartUpload part list: 1 to 10000
// parts, numbers valid and strictly ascending.
func checkPartOrder(parts []CompletePart) error {
	if len(parts) == 0 || len(parts) > maxPartNumber {
		return errMalformedXML
	}
	for i, p := range parts {
		if p.PartNumber < 1 || p.PartNumber > maxPartNumber {
			return errInvalidPart
		}
		if i > 0 && parts[i-1].PartNumber >= p.PartNumber {
			return errInvalidPartOrder
		}
	}
	return nil
}

// selectParts matches the parts a client names against those uploaded:
// each must exist with the same ETag, and every part but the last must be
// at least minPart bytes.
func selectParts(req []CompletePart, recs map[int]partRecord, minPart int64) ([]selectedPart, error) {
	out := make([]selectedPart, 0, len(req))
	for i, p := range req {
		rec, ok := recs[p.PartNumber]
		if !ok || unquoteETag(p.ETag) != rec.ETag {
			return nil, errInvalidPart
		}
		if i < len(req)-1 && rec.Size < minPart {
			return nil, errEntityTooSmall
		}
		sum, err := hex.DecodeString(rec.ETag)
		if err != nil {
			return nil, errInvalidPart
		}
		out = append(out, selectedPart{record: rec, md5: sum})
	}
	return out, nil
}

// closeQuietly closes a read-side handle whose Close error changes nothing
// (the data was already read, or the request already failed).
func closeQuietly(c io.Closer) {
	_ = c.Close()
}
