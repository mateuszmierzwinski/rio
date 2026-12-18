package api

import (
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/url"
	"path"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// octetStream is the type of anything not on the inline list.
const octetStream = "application/octet-stream"

// inlineTypes are the media a browser may show in place: video, audio,
// raster images and plain text. Everything else — HTML, SVG, XML, scripts,
// PDFs — is served as an attachment of type octet-stream, so a file a user
// uploaded can never run as a page of this origin (stored XSS).
var inlineTypes = map[string]string{
	".mp4": "video/mp4", ".m4v": "video/mp4", ".webm": "video/webm", ".mkv": "video/x-matroska",
	".mov": "video/quicktime", ".ogv": "video/ogg",
	".mp3": "audio/mpeg", ".m4a": "audio/mp4", ".aac": "audio/aac", ".ogg": typeOgg, ".oga": typeOgg,
	".opus": typeOgg, ".wav": "audio/wav", ".flac": "audio/flac",
	".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".png": "image/png", ".gif": "image/gif",
	".webp": "image/webp", ".avif": "image/avif", ".bmp": "image/bmp",
	".txt": typeText, ".log": typeText, ".md": typeText,
}

// decodeJSON reads one JSON value into v, refusing unknown fields and
// anything after the value.
func decodeJSON(r io.Reader, v any) error {
	dec := json.NewDecoder(r)
	dec.DisallowUnknownFields()
	if err := dec.Decode(v); err != nil {
		var tooLarge *http.MaxBytesError
		if errors.As(err, &tooLarge) {
			return ErrTooLarge
		}
		return ErrBadJSON
	}
	if dec.More() {
		return ErrBadJSON
	}
	return nil
}

// parseContentRange reads "bytes start-end/total" with every number a
// non-negative decimal and start <= end < total.
func parseContentRange(h string) (contentRange, error) {
	rest, ok := strings.CutPrefix(h, "bytes ")
	if !ok {
		return contentRange{}, ErrBadRange
	}
	span, totalText, ok := strings.Cut(rest, "/")
	startText, endText, ok2 := strings.Cut(span, "-")
	if !ok || !ok2 {
		return contentRange{}, ErrBadRange
	}
	start, e1 := parseNonNegative(startText)
	end, e2 := parseNonNegative(endText)
	total, e3 := parseNonNegative(totalText)
	if e1 != nil || e2 != nil || e3 != nil || start > end || end >= total {
		return contentRange{}, ErrBadRange
	}
	return contentRange{Start: start, End: end, Total: total}, nil
}

// parseNonNegative is a decimal of digits only (no sign, no spaces).
func parseNonNegative(s string) (int64, error) {
	if s == "" || strings.Trim(s, "0123456789") != "" {
		return 0, ErrBadRange
	}
	return strconv.ParseInt(s, 10, 64)
}

// mediaType is the Content-Type a file is served with and whether it may
// be shown inline.
func mediaType(name string) (string, bool) {
	if t, ok := inlineTypes[strings.ToLower(path.Ext(name))]; ok {
		return t, true
	}
	return octetStream, false
}

// contentDisposition is the header for serving name: inline or attachment,
// with an ASCII fallback name and the exact one as RFC 5987 UTF-8.
func contentDisposition(name string, inline bool) string {
	kind := "attachment"
	if inline {
		kind = "inline"
	}
	return kind + `; filename="` + asciiFallback(name) + `"; filename*=UTF-8''` + url.PathEscape(name)
}

// asciiFallback is name with anything outside printable ASCII, and the
// characters that could end the quoted string or read as markup to a
// careless parser (quote, backslash, angle brackets, semicolon, backtick,
// apostrophe), replaced by "_". The exact name is in filename*.
func asciiFallback(name string) string {
	b := []byte(name)
	for i, c := range b {
		if c < 0x20 || c > 0x7e || strings.IndexByte(`"\\<>;'`+"`", c) >= 0 {
			b[i] = '_'
		}
	}
	return string(b)
}

// sameOrigin reports whether an Origin (or Referer) URL names host over
// http or https. "null" and anything unparsable are not the same origin.
func sameOrigin(raw, host string) bool {
	u, err := url.Parse(raw)
	if err != nil || (u.Scheme != "http" && u.Scheme != "https") {
		return false
	}
	return strings.EqualFold(u.Host, host)
}

// permName is a permission as the API spells it.
func permName(p fsys.Perm) string {
	switch p {
	case fsys.PermWrite:
		return "write"
	case fsys.PermRead:
		return "read"
	default:
		return "none"
	}
}

// shareFromBody is a share request as the configuration's model.
func shareFromBody(b shareBody) config.Share {
	out := config.Share{Name: b.Name, Drive: b.Drive, Path: b.Path, Grants: map[string]config.Access{}}
	for _, p := range b.Protocols {
		out.Protocols = append(out.Protocols, shares.Protocol(p))
	}
	for user, a := range b.Grants {
		out.Grants[user] = config.Access(a)
	}
	return out
}

// filePath is a Gin catch-all parameter ("/a/b") as a share-relative name.
func filePath(param string) string {
	return strings.TrimPrefix(param, "/")
}
