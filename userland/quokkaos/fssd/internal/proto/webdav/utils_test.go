package webdav

import (
	"context"
	"errors"
	"net/http"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

func TestOrDefaultAndWithDefaults(t *testing.T) {
	if orDefault(0, 5) != 5 || orDefault(3, 5) != 3 || orDefault(-1, 5) != 5 {
		t.Fatal("orDefault")
	}
	c := withDefaults(Config{Prefix: "dav/", MaxPropfindEntries: 7})
	if c.Prefix != "/dav" || c.MaxPropfindEntries != 7 || c.MaxXMLBytes != 1<<20 || c.MaxLockTimeout != time.Hour {
		t.Fatalf("withDefaults %+v", c)
	}
	if c.MaxPutBytes != 0 {
		t.Fatal("PUT cap must default to unlimited")
	}
}

func TestNormalizePrefix(t *testing.T) {
	for in, want := range map[string]string{"": "", "/": "", "dav": "/dav", "/dav/": "/dav", "/a/b": "/a/b"} {
		if got := normalizePrefix(in); got != want {
			t.Errorf("normalizePrefix(%q) = %q", in, got)
		}
	}
}

func TestSplitDAVPathAccepts(t *testing.T) {
	cases := map[string][2]string{
		"/":                 {"", ""},
		"":                  {"", ""},
		"/docs":             {"docs", ""},
		"/docs/":            {"docs", ""},
		"/docs/a/b.txt":     {"docs", "a/b.txt"},
		"/docs/a%20b/%23.x": {"docs", "a b/#.x"},
		"/docs/%252e%252e":  {"docs", "%2e%2e"}, // decoded once only
		"//docs//a":         {"docs", "/a"},
		"/d%C3%B3cs/x":      {"dócs", "x"},
	}
	for in, want := range cases {
		s, n, err := splitDAVPath(in, "")
		if err != nil || s != want[0] || n != want[1] {
			t.Errorf("splitDAVPath(%q) = %q %q %v; want %v", in, s, n, err, want)
		}
	}
}

func TestSplitDAVPathRefuses(t *testing.T) {
	for _, in := range []string{"/%zz", "/..", "/%2e%2e/x", "/./x", "/a%5Cb/x", "/%ff/x", "/a%00/x"} {
		if _, _, err := splitDAVPath(in, ""); !errors.Is(err, errBadPath) {
			t.Errorf("splitDAVPath(%q) err = %v", in, err)
		}
	}
	if _, _, err := splitDAVPath("/other/x", "/dav"); !errors.Is(err, errOutsidePrefix) {
		t.Errorf("outside prefix: %v", err)
	}
	if _, _, err := splitDAVPath("/davx/x", "/dav"); !errors.Is(err, errOutsidePrefix) {
		t.Errorf("prefix must match a whole segment: %v", err)
	}
}

func TestStripPrefix(t *testing.T) {
	if p, err := stripPrefix("/dav", "/dav"); err != nil || p != "/" {
		t.Fatal("exact prefix")
	}
	if p, err := stripPrefix("/dav/a", "/dav"); err != nil || p != "/a" {
		t.Fatal("under prefix")
	}
	if _, err := stripPrefix("/x", "/dav"); err == nil {
		t.Fatal("outside prefix accepted")
	}
}

func TestEncodeHref(t *testing.T) {
	cases := []hrefCase{
		{"", "", "", true, "/"},
		{"/dav", "", "", true, "/dav/"},
		{"", "docs", "", true, "/docs/"},
		{"", "docs", "a b/c#?%.txt", false, "/docs/a%20b/c%23%3F%25.txt"},
		{"", "docs", "zażółć", true, "/docs/za%C5%BC%C3%B3%C5%82%C4%87/"},
	}
	for _, c := range cases {
		if got := encodeHref(c.prefix, c.share, c.name, c.dir); got != c.want {
			t.Errorf("encodeHref(%q,%q,%q) = %q; want %q", c.prefix, c.share, c.name, got, c.want)
		}
		if s, n, err := splitDAVPath(c.want, c.prefix); err != nil || s != c.share || strings.TrimSuffix(n, "/") != c.name {
			t.Errorf("round trip of %q: %q %q %v", c.want, s, n, err)
		}
	}
}

func TestParseDepth(t *testing.T) {
	for in, want := range map[string]int{"": depthOne, "0": depthZero, "1": depthOne, "Infinity": depthInfinity, " infinity ": depthInfinity} {
		if got, err := parseDepth(in, depthOne); err != nil || got != want {
			t.Errorf("parseDepth(%q) = %d %v", in, got, err)
		}
	}
	for _, in := range []string{"2", "-1", "inf", "0,1"} {
		if _, err := parseDepth(in, depthOne); !errors.Is(err, errBadDepth) {
			t.Errorf("parseDepth(%q) accepted", in)
		}
	}
}

func TestParseOverwrite(t *testing.T) {
	for in, want := range map[string]bool{"": true, "T": true, "F": false, "f": false} {
		if got, err := parseOverwrite(in); err != nil || got != want {
			t.Errorf("parseOverwrite(%q) = %v %v", in, got, err)
		}
	}
	if _, err := parseOverwrite("yes"); !errors.Is(err, errBadOverwrite) {
		t.Fatal("parseOverwrite accepted yes")
	}
}

func TestParseTimeout(t *testing.T) {
	max := time.Hour
	cases := map[string]time.Duration{
		"": max, "Infinite": max, "Second-60": time.Minute, "Second-99999999": max,
		"Infinite, Second-4100000000": max, "Second-0, Second-30": 30 * time.Second,
		"Second-x": max, "Second-99999999999999999999": max, "second-10": 10 * time.Second,
	}
	for in, want := range cases {
		if got := parseTimeout(in, max); got != want {
			t.Errorf("parseTimeout(%q) = %v; want %v", in, got, want)
		}
	}
}

func TestFormatters(t *testing.T) {
	if formatTimeout(90*time.Second) != "Second-90" || formatDepth(true) != "infinity" || formatDepth(false) != "0" {
		t.Fatal("formatters")
	}
	if statusLine(207) != "HTTP/1.1 207 Multi-Status" {
		t.Fatal(statusLine(207))
	}
}

func TestKeys(t *testing.T) {
	if lockKey("docs", "") != "docs" || lockKey("docs", "a/b") != "docs/a/b" {
		t.Fatal("lockKey")
	}
	if parentKey("docs/a/b") != "docs/a" || parentKey("docs/a") != "docs" || parentKey("docs") != "" {
		t.Fatal("parentKey")
	}
	if !isInside("docs/a/b", "docs/a") || !isInside("docs", "docs") || isInside("docs/ab", "docs/a") || isInside("docs", "docs/a") {
		t.Fatal("isInside")
	}
}

func TestETags(t *testing.T) {
	info := fsys.Info{Size: 10, ModTime: time.Unix(1, 5)}
	e := etagOf(info)
	if e != `"3b9aca05-a"` {
		t.Fatalf("etagOf = %s", e)
	}
	if etagOf(fsys.Info{Size: 11, ModTime: info.ModTime}) == e {
		t.Fatal("etag ignores size")
	}
	if !etagListMatches("*", e, true) || etagListMatches("*", e, false) {
		t.Fatal("star")
	}
	if !etagListMatches(`"x", W/`+e, e, true) || etagListMatches(`"x"`, e, true) || etagListMatches(e, e, false) {
		t.Fatal("list")
	}
}

func TestContentTypes(t *testing.T) {
	if contentTypeFor("A.JPG") != "image/jpeg" || contentTypeFor("noext") != "application/octet-stream" ||
		!strings.HasPrefix(contentTypeFor("x.html"), "text/html") {
		t.Fatal("contentTypeFor")
	}
	for _, ct := range []string{"text/html; charset=utf-8", "image/svg+xml", "application/xml", "application/xhtml+xml", "TEXT/XML"} {
		if !mustDownload(ct) {
			t.Errorf("mustDownload(%q) = false", ct)
		}
	}
	for _, ct := range []string{"image/png", "text/plain; charset=utf-8", "video/mp4", "application/octet-stream"} {
		if mustDownload(ct) {
			t.Errorf("mustDownload(%q) = true", ct)
		}
	}
}

func TestStatusOf(t *testing.T) {
	cases := map[error]int{
		fsys.ErrNotFound: 404, shares.ErrNoShare: 404, fsys.ErrReadOnly: 403, fsys.ErrInvalidName: 400,
		fsys.ErrNoSpace: 507, errXMLTooLarge: 413, errLockConflict: 423, errForeignDestination: 502,
		newStatus(418): 418, errors.New("disk on fire"): 500, context.Canceled: 500,
	}
	for err, want := range cases {
		if got := statusOf(err); got != want {
			t.Errorf("statusOf(%v) = %d; want %d", err, got, want)
		}
	}
}

func TestRemoteHost(t *testing.T) {
	if remoteHost("1.2.3.4:5") != "1.2.3.4" || remoteHost("[::1]:80") != "::1" || remoteHost("junk") != "junk" {
		t.Fatal("remoteHost")
	}
}

func TestNewLockToken(t *testing.T) {
	a, b := newLockToken(), newLockToken()
	if a == b || !strings.HasPrefix(a, "opaquelocktoken:") || len(a) != len("opaquelocktoken:")+36 || a[16+14] != '4' {
		t.Fatalf("tokens %q %q", a, b)
	}
}

func TestTrimCodedURL(t *testing.T) {
	if trimCodedURL(" <urn:x> ") != "urn:x" || trimCodedURL("urn:x") != "urn:x" || trimCodedURL("<") != "<" {
		t.Fatal("trimCodedURL")
	}
}

func TestParseDestination(t *testing.T) {
	s, n, err := parseDestination("http://Host:8071/docs/a%20b", "host:8071", "")
	if err != nil || s != "docs" || n != "a b" {
		t.Fatalf("absolute: %q %q %v", s, n, err)
	}
	if s, n, err = parseDestination("/docs/x", "h", ""); err != nil || s != "docs" || n != "x" {
		t.Fatalf("path-only: %q %q %v", s, n, err)
	}
	if _, _, err = parseDestination("http://evil:8071/docs/x", "host:8071", ""); !errors.Is(err, errForeignDestination) {
		t.Fatalf("other host: %v", err)
	}
	if _, _, err = parseDestination("http://h:80/docs/x", "h", ""); err != nil {
		t.Fatalf("default port: %v", err)
	}
	for _, bad := range []string{"", "mailto:x@y", "docs/x", "http://h/%zz", "http://h/../x"} {
		if _, _, err := parseDestination(bad, "h", ""); err == nil {
			t.Errorf("parseDestination(%q) accepted", bad)
		}
	}
}

func TestSameHost(t *testing.T) {
	if !sameHost("A:80", "a") || !sameHost("a:443", "A") || sameHost("a:8080", "a") || stripDefaultPort("x:80") != "x" {
		t.Fatal("sameHost")
	}
}

func TestHasBody(t *testing.T) {
	r, _ := http.NewRequest("MKCOL", "http://h/", nil)
	if hasBody(r) {
		t.Fatal("no body")
	}
	r.ContentLength = 3
	if !hasBody(r) {
		t.Fatal("body")
	}
	r.ContentLength, r.TransferEncoding = -1, []string{"chunked"}
	if !hasBody(r) {
		t.Fatal("chunked")
	}
}

func TestReadCapped(t *testing.T) {
	if b, err := readCapped(strings.NewReader("abc"), 3); err != nil || string(b) != "abc" {
		t.Fatal("within cap")
	}
	if _, err := readCapped(strings.NewReader("abcd"), 3); !errors.Is(err, errXMLTooLarge) {
		t.Fatal("over cap")
	}
	if b, err := readCapped(nil, 3); err != nil || b != nil {
		t.Fatal("nil reader")
	}
}

func BenchmarkOrDefault(b *testing.B) {
	for b.Loop() {
		_ = orDefault(0, 5)
	}
}

func BenchmarkWithDefaults(b *testing.B) {
	for b.Loop() {
		_ = withDefaults(Config{Prefix: "/dav"})
	}
}

func BenchmarkNormalizePrefix(b *testing.B) {
	for b.Loop() {
		_ = normalizePrefix("/dav/")
	}
}

func BenchmarkSplitDAVPath(b *testing.B) {
	for b.Loop() {
		_, _, _ = splitDAVPath("/dav/docs/photos/2026/IMG%200001.jpg", "/dav")
	}
}

func BenchmarkStripPrefix(b *testing.B) {
	for b.Loop() {
		_, _ = stripPrefix("/dav/docs/a", "/dav")
	}
}

func BenchmarkEncodeHref(b *testing.B) {
	for b.Loop() {
		_ = encodeHref("/dav", "docs", "photos/2026/IMG 0001.jpg", false)
	}
}

func BenchmarkParseDepth(b *testing.B) {
	for b.Loop() {
		_, _ = parseDepth("infinity", depthOne)
	}
}

func BenchmarkParseOverwrite(b *testing.B) {
	for b.Loop() {
		_, _ = parseOverwrite("F")
	}
}

func BenchmarkParseTimeout(b *testing.B) {
	for b.Loop() {
		_ = parseTimeout("Infinite, Second-4100000000", time.Hour)
	}
}

func BenchmarkFormatTimeout(b *testing.B) {
	for b.Loop() {
		_ = formatTimeout(time.Hour)
	}
}

func BenchmarkFormatDepth(b *testing.B) {
	for b.Loop() {
		_ = formatDepth(true)
	}
}

func BenchmarkLockKey(b *testing.B) {
	for b.Loop() {
		_ = lockKey("docs", "a/b/c")
	}
}

func BenchmarkParentKey(b *testing.B) {
	for b.Loop() {
		_ = parentKey("docs/a/b/c")
	}
}

func BenchmarkIsInside(b *testing.B) {
	for b.Loop() {
		_ = isInside("docs/a/b/c", "docs/a")
	}
}

func BenchmarkEtagOf(b *testing.B) {
	info := fsys.Info{Size: 1 << 20, ModTime: time.Unix(1e9, 0)}
	for b.Loop() {
		_ = etagOf(info)
	}
}

func BenchmarkEtagListMatches(b *testing.B) {
	for b.Loop() {
		_ = etagListMatches(`"a", "b", W/"c"`, `"c"`, true)
	}
}

func BenchmarkContentTypeFor(b *testing.B) {
	for b.Loop() {
		_ = contentTypeFor("holiday.MP4")
	}
}

func BenchmarkMustDownload(b *testing.B) {
	for b.Loop() {
		_ = mustDownload("image/svg+xml")
	}
}

func BenchmarkStatusLine(b *testing.B) {
	for b.Loop() {
		_ = statusLine(404)
	}
}

func BenchmarkStatusOf(b *testing.B) {
	for b.Loop() {
		_ = statusOf(errForeignDestination)
	}
}

func BenchmarkRemoteHost(b *testing.B) {
	for b.Loop() {
		_ = remoteHost("192.168.1.5:51234")
	}
}

func BenchmarkNewLockToken(b *testing.B) {
	for b.Loop() {
		_ = newLockToken()
	}
}

func BenchmarkTrimCodedURL(b *testing.B) {
	for b.Loop() {
		_ = trimCodedURL("<opaquelocktoken:0a1b2c3d-0000-4000-8000-000000000000>")
	}
}

func BenchmarkParseDestination(b *testing.B) {
	for b.Loop() {
		_, _, _ = parseDestination("http://nas:8071/dav/docs/a%20b.txt", "nas:8071", "/dav")
	}
}

func BenchmarkSameHost(b *testing.B) {
	for b.Loop() {
		_ = sameHost("NAS:80", "nas")
	}
}

func BenchmarkStripDefaultPort(b *testing.B) {
	for b.Loop() {
		_ = stripDefaultPort("nas:443")
	}
}

func BenchmarkHasBody(b *testing.B) {
	r, _ := http.NewRequest("MKCOL", "http://h/", nil)
	for b.Loop() {
		_ = hasBody(r)
	}
}

func BenchmarkReadCapped(b *testing.B) {
	body := strings.Repeat("x", 4096)
	for b.Loop() {
		_, _ = readCapped(strings.NewReader(body), 1<<20)
	}
}

// hrefCase is one encodeHref expectation.
type hrefCase struct {
	prefix, share, name string
	dir                 bool
	want                string
}

func TestWebScheme(t *testing.T) {
	if !webScheme("") || !webScheme("HTTPS") || webScheme("file") || webScheme("javascript") {
		t.Fatal("webScheme")
	}
}

func BenchmarkWebScheme(b *testing.B) {
	for b.Loop() {
		_ = webScheme("https")
	}
}
