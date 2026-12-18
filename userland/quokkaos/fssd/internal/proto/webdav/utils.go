package webdav

import (
	"crypto/rand"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"path"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Errors only utils.go's parsers produce.
var (
	errOutsidePrefix      = errors.New("webdav: path outside the served prefix")
	errForeignDestination = errors.New("webdav: destination on another server")
)

// orDefault is v, or d when v is the zero value.
func orDefault[T int | int64 | time.Duration](v, d T) T {
	if v <= 0 {
		return d
	}
	return v
}

// withDefaults fills every unset Config field with its documented default
// and normalises the prefix.
func withDefaults(c Config) Config {
	c.Prefix = normalizePrefix(c.Prefix)
	c.MaxXMLBytes = orDefault(c.MaxXMLBytes, 1<<20)
	c.MaxXMLDepth = orDefault(c.MaxXMLDepth, 32)
	c.MaxXMLNodes = orDefault(c.MaxXMLNodes, 4096)
	c.MaxPropfindEntries = orDefault(c.MaxPropfindEntries, 10000)
	c.MaxCopyEntries = orDefault(c.MaxCopyEntries, 100000)
	c.MaxLockTimeout = orDefault(c.MaxLockTimeout, time.Hour)
	c.MaxLocks = orDefault(c.MaxLocks, 10000)
	c.MaxLocksPerUser = orDefault(c.MaxLocksPerUser, 1000)
	c.MaxIfHeaderBytes = orDefault(c.MaxIfHeaderBytes, 4096)
	c.MaxConns = orDefault(c.MaxConns, 256)
	c.MaxConnsPerIP = orDefault(c.MaxConnsPerIP, 32)
	c.ReadHeaderTimeout = orDefault(c.ReadHeaderTimeout, 10*time.Second)
	c.IdleTimeout = orDefault(c.IdleTimeout, 120*time.Second)
	c.MaxHeaderBytes = orDefault(c.MaxHeaderBytes, 64<<10)
	c.ShutdownTimeout = orDefault(c.ShutdownTimeout, 5*time.Second)
	return c
}

// normalizePrefix is a prefix with one leading slash and no trailing one;
// "" for the root.
func normalizePrefix(p string) string {
	p = strings.Trim(p, "/")
	if p == "" {
		return ""
	}
	return "/" + p
}

// splitDAVPath percent-decodes an escaped request path exactly once, strips
// the prefix and splits it into the share and the (uncleaned) name inside
// it. The share segment must be one plain component; the name is left for
// fsys.Clean, which refuses "..", backslashes and the reserved area.
func splitDAVPath(escaped, prefix string) (string, string, error) {
	p, err := url.PathUnescape(escaped)
	if err != nil || !utf8.ValidString(p) {
		return "", "", errBadPath
	}
	p, err = stripPrefix(p, prefix)
	if err != nil {
		return "", "", err
	}
	p = strings.TrimLeft(p, "/")
	share, name, _ := strings.Cut(p, "/")
	if share == "" {
		return "", "", nil
	}
	if c, err := fsys.Clean(share); err != nil || c != share {
		return "", "", errBadPath
	}
	return share, name, nil
}

// stripPrefix removes the served prefix from a decoded path.
func stripPrefix(p, prefix string) (string, error) {
	if prefix == "" {
		return p, nil
	}
	if p == prefix {
		return "/", nil
	}
	if strings.HasPrefix(p, prefix+"/") {
		return p[len(prefix):], nil
	}
	return "", errOutsidePrefix
}

// encodeHref is the percent-encoded href of a resource: each segment
// escaped on its own (spaces, '#', '?', '%', non-ASCII), and a trailing
// slash on a collection.
func encodeHref(prefix, share, name string, dir bool) string {
	var b strings.Builder
	b.WriteString(prefix)
	b.WriteByte('/')
	if share == "" {
		return b.String()
	}
	b.WriteString(url.PathEscape(share))
	if name != "" {
		for _, c := range strings.Split(name, "/") {
			b.WriteByte('/')
			b.WriteString(url.PathEscape(c))
		}
	}
	if dir {
		b.WriteByte('/')
	}
	return b.String()
}

// parseDepth reads a Depth header; def when it is absent.
func parseDepth(h string, def int) (int, error) {
	switch strings.ToLower(strings.TrimSpace(h)) {
	case "":
		return def, nil
	case "0":
		return depthZero, nil
	case "1":
		return depthOne, nil
	case "infinity":
		return depthInfinity, nil
	}
	return 0, errBadDepth
}

// parseOverwrite reads an Overwrite header: T (the default) or F.
func parseOverwrite(h string) (bool, error) {
	switch strings.TrimSpace(h) {
	case "", "T", "t":
		return true, nil
	case "F", "f":
		return false, nil
	}
	return false, errBadOverwrite
}

// parseTimeout reads a Timeout header (RFC 4918 §10.7): the first
// understood value, capped at limit; limit when none is understood.
func parseTimeout(h string, limit time.Duration) time.Duration {
	for _, v := range strings.Split(h, ",") {
		v = strings.TrimSpace(v)
		if strings.EqualFold(v, "Infinite") {
			return limit
		}
		if len(v) > 7 && strings.EqualFold(v[:7], "Second-") {
			if n, err := strconv.ParseInt(v[7:], 10, 64); err == nil && n > 0 {
				return min(time.Duration(min(n, 1<<32))*time.Second, limit)
			}
		}
	}
	return limit
}

// formatTimeout is a lock's timeout as DAV:timeout writes it.
func formatTimeout(d time.Duration) string {
	return "Second-" + strconv.FormatInt(int64(d/time.Second), 10)
}

// formatDepth is a lock's depth as DAV:depth writes it.
func formatDepth(infinite bool) string {
	if infinite {
		return "infinity"
	}
	return "0"
}

// lockKey is the key the lock table files a resource under.
func lockKey(share, name string) string {
	if name == "" {
		return share
	}
	return share + "/" + name
}

// parentKey is the lock key of a key's parent collection ("" for a share).
func parentKey(key string) string {
	if i := strings.LastIndexByte(key, '/'); i >= 0 {
		return key[:i]
	}
	return ""
}

// isInside reports whether key a is b or lies beneath it.
func isInside(a, b string) bool {
	return a == b || len(a) > len(b) && strings.HasPrefix(a, b) && a[len(b)] == '/'
}

// etagOf is an entry's strong entity tag: its modification time and size.
func etagOf(info fsys.Info) string {
	return fmt.Sprintf(`"%x-%x"`, info.ModTime.UnixNano(), info.Size)
}

// etagListMatches reports whether an If-Match / If-None-Match value names
// etag: "*" matches any existing entity, otherwise a comma list of tags
// compared with any weak marker ignored.
func etagListMatches(h, etag string, exists bool) bool {
	if strings.TrimSpace(h) == "*" {
		return exists
	}
	if !exists {
		return false
	}
	for _, t := range strings.Split(h, ",") {
		if strings.TrimPrefix(strings.TrimSpace(t), "W/") == etag {
			return true
		}
	}
	return false
}

// contentTypes is the media type by file extension. A table of its own
// rather than mime.TypeByExtension, whose answer depends on the host's
// mime.types files and so differs between the board and a PC.
var contentTypes = map[string]string{
	".html": "text/html; charset=utf-8", ".htm": "text/html; charset=utf-8",
	".xhtml": "application/xhtml+xml", ".xml": "application/xml", ".svg": "image/svg+xml",
	".xsl": "application/xslt+xml", ".css": "text/css; charset=utf-8",
	".js": "text/javascript; charset=utf-8", ".json": "application/json",
	".txt": "text/plain; charset=utf-8", ".md": "text/markdown; charset=utf-8",
	".csv": "text/csv; charset=utf-8", ".log": "text/plain; charset=utf-8",
	".pdf": "application/pdf", ".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg",
	".gif": "image/gif", ".webp": "image/webp", ".bmp": "image/bmp", ".ico": "image/x-icon",
	".heic": "image/heic", ".avif": "image/avif", ".tif": "image/tiff", ".tiff": "image/tiff",
	".mp4": "video/mp4", ".m4v": "video/mp4", ".mkv": "video/x-matroska", ".webm": "video/webm",
	".mov": "video/quicktime", ".avi": "video/x-msvideo", ".mp3": "audio/mpeg", ".m4a": "audio/mp4",
	".flac": "audio/flac", ".wav": "audio/wav", ".ogg": "audio/ogg", ".opus": "audio/ogg",
	".zip": "application/zip", ".gz": "application/gzip", ".tar": "application/x-tar",
	".xz": "application/x-xz", ".7z": "application/x-7z-compressed", ".iso": "application/x-iso9660-image",
	".docx": "application/vnd.openxmlformats-officedocument.wordprocessingml.document",
	".xlsx": "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
	".pptx": "application/vnd.openxmlformats-officedocument.presentationml.presentation",
	".odt":  "application/vnd.oasis.opendocument.text",
}

// contentTypeFor is a file's media type by extension; octet-stream if unknown.
func contentTypeFor(name string) string {
	if t, ok := contentTypes[strings.ToLower(path.Ext(name))]; ok {
		return t
	}
	return "application/octet-stream"
}

// mustDownload reports whether a media type is one a browser would run
// script in (HTML, SVG, XML and kin): those are served as attachments, so a
// file someone uploaded is never rendered in the server's origin.
func mustDownload(ctype string) bool {
	mt, _, _ := strings.Cut(ctype, ";")
	mt = strings.ToLower(strings.TrimSpace(mt))
	return mt == "text/html" || strings.Contains(mt, "xml")
}

// statusLine is a multistatus DAV:status value.
func statusLine(code int) string {
	return "HTTP/1.1 " + strconv.Itoa(code) + " " + http.StatusText(code)
}

// statusTable maps the errors a handler can meet to the status answered.
// Checked in order with errors.Is; anything else is 500.
var statusTable = []statusPair{
	{fsys.ErrNotFound, http.StatusNotFound}, {shares.ErrNoShare, http.StatusNotFound},
	{errOutsidePrefix, http.StatusNotFound}, {fsys.ErrReadOnly, http.StatusForbidden},
	{fsys.ErrExists, http.StatusMethodNotAllowed}, {fsys.ErrIsDir, http.StatusMethodNotAllowed},
	{fsys.ErrInvalidName, http.StatusBadRequest}, {fsys.ErrNotDir, http.StatusConflict},
	{fsys.ErrNotEmpty, http.StatusConflict}, {fsys.ErrNoSpace, http.StatusInsufficientStorage},
	{errBadDepth, http.StatusBadRequest}, {errBadOverwrite, http.StatusBadRequest},
	{errBadDestination, http.StatusBadRequest}, {errBadIfHeader, http.StatusBadRequest},
	{errIfTooLong, http.StatusBadRequest}, {errBadPath, http.StatusBadRequest},
	{errBadXML, http.StatusBadRequest}, {errXMLTooDeep, http.StatusBadRequest},
	{errXMLDoctype, http.StatusBadRequest}, {errXMLTooLarge, http.StatusRequestEntityTooLarge},
	{errBodyTooLarge, http.StatusRequestEntityTooLarge}, {errLockConflict, http.StatusLocked},
	{errTooManyLocks, http.StatusServiceUnavailable}, {errNoSuchLock, http.StatusConflict},
	{errLockNotOwned, http.StatusForbidden}, {errForeignDestination, http.StatusBadGateway},
}

// statusOf is the HTTP status an error is answered with.
func statusOf(err error) int {
	var se *statusError
	if errors.As(err, &se) {
		return se.status
	}
	for _, p := range statusTable {
		if errors.Is(err, p.err) {
			return p.code
		}
	}
	return http.StatusInternalServerError
}

// remoteHost is a RemoteAddr's host without the port.
func remoteHost(addr string) string {
	if h, _, err := net.SplitHostPort(addr); err == nil {
		return h
	}
	return addr
}

// newLockToken is a fresh opaquelocktoken: URN (RFC 4918 Appendix C) with
// a random (version 4) UUID.
func newLockToken() string {
	var b [16]byte
	_, _ = rand.Read(b[:])
	b[6] = b[6]&0x0f | 0x40
	b[8] = b[8]&0x3f | 0x80
	h := hex.EncodeToString(b[:])
	return "opaquelocktoken:" + h[0:8] + "-" + h[8:12] + "-" + h[12:16] + "-" + h[16:20] + "-" + h[20:]
}

// trimCodedURL strips the angle brackets of a Coded-URL ("<urn:x>").
func trimCodedURL(s string) string {
	s = strings.TrimSpace(s)
	if len(s) >= 2 && s[0] == '<' && s[len(s)-1] == '>' {
		return s[1 : len(s)-1]
	}
	return s
}

// parseDestination resolves a Destination header (or an If header resource
// tag) to a share and name. An absolute URI must name this server (host as
// the request gave it); the path decodes like a request path.
func parseDestination(h, host, prefix string) (string, string, error) {
	u, err := url.Parse(strings.TrimSpace(h))
	if err != nil || u.Opaque != "" || h == "" || !webScheme(u.Scheme) {
		return "", "", errBadDestination
	}
	if u.Host != "" && !sameHost(u.Host, host) {
		return "", "", errForeignDestination
	}
	if !strings.HasPrefix(u.EscapedPath(), "/") {
		return "", "", errBadDestination
	}
	return splitDAVPath(u.EscapedPath(), prefix)
}

// hasBody reports whether a request carries a body.
func hasBody(r *http.Request) bool {
	return r.ContentLength > 0 || len(r.TransferEncoding) > 0
}

// sameHost compares two Host values, ignoring case and a default port.
func sameHost(a, b string) bool {
	return strings.EqualFold(stripDefaultPort(a), stripDefaultPort(b))
}

// stripDefaultPort drops ":80" or ":443" from a host.
func stripDefaultPort(h string) string {
	return strings.TrimSuffix(strings.TrimSuffix(h, ":80"), ":443")
}

// readCapped reads all of r, refusing more than limit bytes.
func readCapped(r io.Reader, limit int64) ([]byte, error) {
	if r == nil {
		return nil, nil
	}
	body, err := io.ReadAll(io.LimitReader(r, limit+1))
	if err != nil {
		return nil, errBadXML
	}
	if int64(len(body)) > limit {
		return nil, errXMLTooLarge
	}
	return body, nil
}

// webScheme reports whether a URI scheme can name this server: none (a
// path), http or https.
func webScheme(s string) bool {
	switch strings.ToLower(s) {
	case "", "http", "https":
		return true
	}
	return false
}
