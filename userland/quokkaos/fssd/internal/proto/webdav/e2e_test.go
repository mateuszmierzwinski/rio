package webdav

import (
	"encoding/xml"
	"net/http"
	"net/url"
	"slices"
	"strings"
	"testing"
)

// msTest is a multistatus as a client reads it (namespace-aware).
type msTest struct {
	Responses []msTestResponse `xml:"DAV: response"`
}

type msTestResponse struct {
	Href      string           `xml:"DAV: href"`
	Propstats []msTestPropstat `xml:"DAV: propstat"`
}

type msTestPropstat struct {
	Prop   msTestProp `xml:"DAV: prop"`
	Status string     `xml:"DAV: status"`
}

type msTestProp struct {
	Any []msTestAny `xml:",any"`
}

type msTestAny struct {
	XMLName xml.Name
	Inner   string `xml:",innerxml"`
}

func parseMS(t *testing.T, body string) msTest {
	t.Helper()
	var ms msTest
	if err := xml.Unmarshal([]byte(body), &ms); err != nil {
		t.Fatalf("multistatus does not parse: %v\n%s", err, body)
	}
	return ms
}

// hrefs is the decoded hrefs of a multistatus.
func hrefs(t *testing.T, ms msTest) []string {
	t.Helper()
	var out []string
	for _, r := range ms.Responses {
		p, err := url.PathUnescape(r.Href)
		if err != nil {
			t.Fatalf("href %q: %v", r.Href, err)
		}
		out = append(out, p)
	}
	return out
}

// propStatus is the status a response gives a property ("" if absent).
func propStatus(r msTestResponse, space, local string) (string, string) {
	for _, ps := range r.Propstats {
		for _, a := range ps.Prop.Any {
			if a.XMLName.Space == space && a.XMLName.Local == local {
				return ps.Status, a.Inner
			}
		}
	}
	return "", ""
}

func TestOptionsAnonymousOnlyAtRoot(t *testing.T) {
	d := newDAV(t, Config{})
	r := d.as("", http.MethodOptions, "/", "")
	d.want(r, http.StatusOK, "OPTIONS /")
	if r.hdr.Get("DAV") != "1, 2" || r.hdr.Get("MS-Author-Via") != "DAV" || !strings.Contains(r.hdr.Get("Allow"), "PROPFIND") {
		t.Fatalf("OPTIONS headers %v", r.hdr)
	}
	d.want(d.as("", http.MethodOptions, "/docs/", ""), http.StatusUnauthorized, "anonymous OPTIONS on a share")
	r = d.do(http.MethodOptions, "/docs/", "")
	d.want(r, http.StatusOK, "OPTIONS share")
	if !strings.Contains(r.hdr.Get("Allow"), "LOCK") {
		t.Fatal("share Allow lacks LOCK")
	}
}

func TestAuthAnswers(t *testing.T) {
	d := newDAV(t, Config{})
	r := d.as("", "PROPFIND", "/", "", "Depth: 0")
	d.want(r, http.StatusUnauthorized, "no credentials")
	if r.hdr.Get("WWW-Authenticate") != `Basic realm="fssd", charset="UTF-8"` {
		t.Fatalf("WWW-Authenticate %q", r.hdr.Get("WWW-Authenticate"))
	}
	req, _ := http.NewRequest("PROPFIND", d.base+"/", nil)
	req.SetBasicAuth("alice", "wrong")
	d.want(d.send(req), http.StatusUnauthorized, "wrong password")
	r = d.as("mallory", "PROPFIND", "/", "", "Depth: 0")
	d.want(r, http.StatusTooManyRequests, "locked out")
	if r.hdr.Get("Retry-After") == "" || r.hdr.Get("WWW-Authenticate") != "" {
		t.Fatalf("lockout headers %v", r.hdr)
	}
}

func TestPropfindRoot(t *testing.T) {
	d := newDAV(t, Config{})
	r := d.do("PROPFIND", "/", "", "Depth: 0")
	d.want(r, http.StatusMultiStatus, "PROPFIND / depth 0")
	if got := hrefs(t, parseMS(t, r.body)); !slices.Equal(got, []string{"/"}) {
		t.Fatalf("depth 0 hrefs %v", got)
	}
	r = d.do("PROPFIND", "/", "", "Depth: 1")
	got := hrefs(t, parseMS(t, r.body))
	if !slices.Equal(got, []string{"/", "/docs/", "/media/", "/other/"}) {
		t.Fatalf("depth 1 hrefs %v (private must not appear)", got)
	}
	if !strings.Contains(r.body, "<D:collection></D:collection>") {
		t.Fatalf("shares not collections:\n%s", r.body)
	}
}

func TestPropfindShareUnicodeAndHrefs(t *testing.T) {
	d := newDAV(t, Config{})
	names := []string{"zażółć gęślą.txt", "a#b?c%d.txt", "日本.mp4"}
	for _, n := range names {
		d.file("docs", n, "x")
	}
	d.file("docs", "dir with space/inner.txt", "y")
	r := d.do("PROPFIND", "/docs/", "", "Depth: 1")
	d.want(r, http.StatusMultiStatus, "PROPFIND share")
	got := hrefs(t, parseMS(t, r.body))
	want := []string{"/docs/", "/docs/a#b?c%d.txt", "/docs/dir with space/", "/docs/zażółć gęślą.txt", "/docs/日本.mp4"}
	if !slices.Equal(got, want) {
		t.Fatalf("hrefs %v\nwant %v", got, want)
	}
	for _, raw := range []string{"a%23b%3Fc%25d.txt", "dir%20with%20space/", "%E6%97%A5%E6%9C%AC.mp4"} {
		if !strings.Contains(r.body, raw) {
			t.Errorf("body lacks encoded href %q", raw)
		}
	}
	r = d.do("PROPFIND", "/docs/"+url.PathEscape("zażółć gęślą.txt"), "", "Depth: 0")
	d.want(r, http.StatusMultiStatus, "PROPFIND unicode file")
}

const propBody = `<?xml version="1.0"?><D:propfind xmlns:D="DAV:" xmlns:z="urn:zz"><D:prop>
<D:getcontentlength/><D:getetag/><D:getcontenttype/><D:quota-available-bytes/><D:quota-used-bytes/>
<D:getlastmodified/><D:lockdiscovery/><z:unknown/></D:prop></D:propfind>`

func TestPropfindNamedProps(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "a.txt", "hello")
	r := d.do("PROPFIND", "/docs/a.txt", propBody, "Depth: 0")
	d.want(r, http.StatusMultiStatus, "PROPFIND prop")
	resp := parseMS(t, r.body).Responses[0]
	if st, v := propStatus(resp, davNS, "getcontentlength"); !strings.Contains(st, "200") || v != "5" {
		t.Fatalf("getcontentlength %q %q", st, v)
	}
	if st, v := propStatus(resp, davNS, "getcontenttype"); !strings.Contains(st, "200") || !strings.HasPrefix(v, "text/plain") {
		t.Fatalf("getcontenttype %q %q", st, v)
	}
	if st, v := propStatus(resp, davNS, "quota-available-bytes"); !strings.Contains(st, "200") || v == "" {
		t.Fatalf("quota-available-bytes %q %q", st, v)
	}
	if st, _ := propStatus(resp, "urn:zz", "unknown"); !strings.Contains(st, "404") {
		t.Fatalf("unknown prop status %q", st)
	}
	if st, v := propStatus(resp, davNS, "getlastmodified"); !strings.Contains(st, "200") || !strings.HasSuffix(v, "GMT") {
		t.Fatalf("getlastmodified %q %q", st, v)
	}
}

func TestPropfindPropnameAndAllprop(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "a.txt", "hello")
	r := d.do("PROPFIND", "/docs/a.txt", `<propfind xmlns="DAV:"><propname/></propfind>`, "Depth: 0")
	d.want(r, http.StatusMultiStatus, "propname")
	if st, v := propStatus(parseMS(t, r.body).Responses[0], davNS, "getetag"); !strings.Contains(st, "200") || v != "" {
		t.Fatalf("propname getetag %q %q", st, v)
	}
	r = d.do("PROPFIND", "/docs/", `<D:propfind xmlns:D="DAV:"><D:allprop/></D:propfind>`, "Depth: 1")
	ms := parseMS(t, r.body)
	if st, _ := propStatus(ms.Responses[0], davNS, "quota-used-bytes"); st != "" {
		t.Fatal("allprop must not include quota properties")
	}
	if st, _ := propStatus(ms.Responses[1], davNS, "supportedlock"); !strings.Contains(st, "200") {
		t.Fatal("allprop lacks supportedlock")
	}
}

func TestPropfindDepthInfinityRefused(t *testing.T) {
	d := newDAV(t, Config{})
	r := d.do("PROPFIND", "/docs/", "", "Depth: infinity")
	d.want(r, http.StatusForbidden, "depth infinity")
	if !strings.Contains(r.body, "propfind-finite-depth") {
		t.Fatalf("no precondition element: %s", r.body)
	}
	d.want(d.do("PROPFIND", "/docs/", "", "Depth: 2"), http.StatusBadRequest, "depth 2")
}

func TestPutGetRangeDelete(t *testing.T) {
	d := newDAV(t, Config{})
	d.want(d.do(http.MethodPut, "/docs/f.txt", "0123456789"), http.StatusCreated, "PUT new")
	r := d.do(http.MethodPut, "/docs/f.txt", "abcdefghij")
	d.want(r, http.StatusNoContent, "PUT replace")
	etag := r.hdr.Get("ETag")
	r = d.do(http.MethodGet, "/docs/f.txt", "")
	d.want(r, http.StatusOK, "GET")
	if r.body != "abcdefghij" || r.hdr.Get("ETag") != etag || r.hdr.Get("X-Content-Type-Options") != "nosniff" {
		t.Fatalf("GET %q etag %q/%q hdr %v", r.body, r.hdr.Get("ETag"), etag, r.hdr)
	}
	r = d.do(http.MethodGet, "/docs/f.txt", "", "Range: bytes=2-4")
	if r.code != http.StatusPartialContent || r.body != "cde" {
		t.Fatalf("Range: %d %q", r.code, r.body)
	}
	d.want(d.do(http.MethodGet, "/docs/f.txt", "", "If-None-Match: "+etag), http.StatusNotModified, "If-None-Match")
	r = d.do(http.MethodHead, "/docs/f.txt", "")
	if r.code != http.StatusOK || r.body != "" || r.hdr.Get("Content-Length") != "10" {
		t.Fatalf("HEAD %d %q %v", r.code, r.body, r.hdr)
	}
	d.want(d.do(http.MethodPut, "/docs/f.txt", "x", "If-Match: \"nope\""), http.StatusPreconditionFailed, "If-Match")
	d.want(d.do(http.MethodPut, "/docs/f.txt", "x", "If-None-Match: *"), http.StatusPreconditionFailed, "If-None-Match *")
	d.want(d.do(http.MethodDelete, "/docs/f.txt", ""), http.StatusNoContent, "DELETE")
	d.want(d.do(http.MethodGet, "/docs/f.txt", ""), http.StatusNotFound, "GET deleted")
	d.want(d.do(http.MethodDelete, "/docs/f.txt", ""), http.StatusNotFound, "DELETE again")
}

func TestPutConflicts(t *testing.T) {
	d := newDAV(t, Config{MaxPutBytes: 8})
	d.want(d.do(http.MethodPut, "/docs/missing/f.txt", "x"), http.StatusConflict, "PUT, parent missing")
	d.file("docs", "dir/a", "1")
	d.want(d.do(http.MethodPut, "/docs/dir", "x"), http.StatusMethodNotAllowed, "PUT onto a collection")
	d.want(d.do(http.MethodPut, "/docs/big", "123456789"), http.StatusRequestEntityTooLarge, "PUT over cap")
	d.want(d.do(http.MethodPut, "/docs/r", "x", "Content-Range: bytes 0-0/1"), http.StatusBadRequest, "partial PUT")
	d.want(d.do(http.MethodPut, "/docs/", "x"), http.StatusForbidden, "PUT onto the share root")
	if _, ok := d.read("docs", "big"); ok {
		t.Fatal("over-cap PUT left a file")
	}
}

func TestMkcol(t *testing.T) {
	d := newDAV(t, Config{})
	d.want(d.do("MKCOL", "/docs/new", ""), http.StatusCreated, "MKCOL")
	d.want(d.do("MKCOL", "/docs/new", ""), http.StatusMethodNotAllowed, "MKCOL existing")
	d.want(d.do("MKCOL", "/docs/a/b", ""), http.StatusConflict, "MKCOL parent missing")
	d.want(d.do("MKCOL", "/docs/withbody", "<x/>"), http.StatusUnsupportedMediaType, "MKCOL body")
	d.want(d.do("MKCOL", "/", ""), http.StatusForbidden, "MKCOL /")
	d.want(d.do(http.MethodDelete, "/docs/new", ""), http.StatusNoContent, "DELETE collection")
	d.file("docs", "tree/a/b/c.txt", "1")
	d.want(d.do(http.MethodDelete, "/docs/tree", "", "Depth: 0"), http.StatusBadRequest, "DELETE depth 0")
	d.want(d.do(http.MethodDelete, "/docs/tree", ""), http.StatusNoContent, "DELETE tree")
	d.want(d.do(http.MethodDelete, "/docs/", ""), http.StatusForbidden, "DELETE share root")
}

func TestCopyMove(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "a.txt", "A")
	d.file("docs", "b.txt", "B")
	dest := func(p string) string { return "Destination: " + d.base + p }
	d.want(d.do("COPY", "/docs/a.txt", "", dest("/docs/c.txt")), http.StatusCreated, "COPY")
	d.want(d.do("COPY", "/docs/a.txt", "", dest("/docs/b.txt"), "Overwrite: F"), http.StatusPreconditionFailed, "COPY no overwrite")
	d.want(d.do("COPY", "/docs/a.txt", "", dest("/docs/b.txt")), http.StatusNoContent, "COPY overwrite")
	if s, _ := d.read("docs", "b.txt"); s != "A" {
		t.Fatalf("overwritten b.txt = %q", s)
	}
	d.file("docs", "dir/x/y.txt", "Y")
	d.want(d.do("COPY", "/docs/dir/", "", dest("/docs/dir2/")), http.StatusCreated, "COPY tree")
	if s, _ := d.read("docs", "dir2/x/y.txt"); s != "Y" {
		t.Fatal("tree not copied")
	}
	d.want(d.do("COPY", "/docs/dir/", "", dest("/docs/dir3/"), "Depth: 0"), http.StatusCreated, "COPY depth 0")
	if _, ok := d.read("docs", "dir3/x/y.txt"); ok {
		t.Fatal("depth 0 copy copied members")
	}
	d.want(d.do("MOVE", "/docs/c.txt", "", "Destination: /docs/moved.txt"), http.StatusCreated, "MOVE (path-only Destination)")
	d.want(d.do("MOVE", "/docs/dir2", "", dest("/docs/dir")), http.StatusNoContent, "MOVE dir overwrite")
	if _, ok := d.read("docs", "c.txt"); ok {
		t.Fatal("MOVE left the source")
	}
	d.want(d.do("COPY", "/docs/a.txt", "", dest("/other/a.txt")), http.StatusCreated, "COPY cross-share")
	if s, _ := d.read("other", "a.txt"); s != "A" {
		t.Fatal("cross-share copy content")
	}
	d.want(d.do("MOVE", "/docs/a.txt", "", dest("/other/z.txt")), http.StatusBadGateway, "MOVE cross-share")
}

// lockBody is an exclusive write lock request with an href owner.
const lockBody = `<?xml version="1.0" encoding="utf-8"?><D:lockinfo xmlns:D="DAV:">
<D:lockscope><D:exclusive/></D:lockscope><D:locktype><D:write/></D:locktype>
<D:owner><D:href>mailto:alice@example.com</D:href></D:owner></D:lockinfo>`

const sharedLockBody = `<D:lockinfo xmlns:D="DAV:"><D:lockscope><D:shared/></D:lockscope>
<D:locktype><D:write/></D:locktype></D:lockinfo>`

func (d *davTest) lock(user, path, body string, headers ...string) (result, string) {
	d.t.Helper()
	r := d.as(user, "LOCK", path, body, headers...)
	return r, trimCodedURL(r.hdr.Get("Lock-Token"))
}

func TestLockPutUnlock(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "f.txt", "v1")
	r, tok := d.lock("alice", "/docs/f.txt", lockBody, "Timeout: Second-600")
	d.want(r, http.StatusOK, "LOCK")
	if !strings.HasPrefix(tok, "opaquelocktoken:") || !strings.Contains(r.body, "Second-600") ||
		!strings.Contains(r.body, "mailto:alice@example.com") {
		t.Fatalf("LOCK answer token %q body %s", tok, r.body)
	}
	d.want(d.do(http.MethodPut, "/docs/f.txt", "v2"), http.StatusLocked, "PUT without token")
	d.want(d.as("bob", http.MethodPut, "/docs/f.txt", "v2", "If: (<"+tok+">)"), http.StatusLocked, "PUT with someone else's token")
	d.want(d.do(http.MethodPut, "/docs/f.txt", "v2", "If: (<"+tok+">)"), http.StatusNoContent, "PUT with token")
	d.want(d.do(http.MethodPut, "/docs/f.txt", "v3", "If: <"+d.base+"/docs/f.txt> (<"+tok+">)"), http.StatusNoContent, "PUT tagged If")
	d.want(d.do(http.MethodPut, "/docs/f.txt", "v4", "If: (<opaquelocktoken:nope>)"), http.StatusPreconditionFailed, "PUT unknown token")
	d.want(d.do(http.MethodDelete, "/docs/f.txt", ""), http.StatusLocked, "DELETE locked")
	d.want(d.do("MOVE", "/docs/f.txt", "", "Destination: /docs/g.txt"), http.StatusLocked, "MOVE locked")
	r, _ = d.lock("alice", "/docs/f.txt", "", "If: (<"+tok+">)", "Timeout: Infinite")
	d.want(r, http.StatusOK, "LOCK refresh")
	r = d.do("PROPFIND", "/docs/f.txt", "", "Depth: 0")
	if !strings.Contains(r.body, tok) {
		t.Fatal("lockdiscovery does not show the owner its token")
	}
	if r = d.as("bob", "PROPFIND", "/docs/f.txt", "", "Depth: 0"); strings.Contains(r.body, tok) {
		t.Fatal("lockdiscovery shows another user the token")
	}
	d.want(d.as("bob", "UNLOCK", "/docs/f.txt", "", "Lock-Token: <"+tok+">"), http.StatusForbidden, "UNLOCK by another user")
	d.want(d.do("UNLOCK", "/docs/f.txt", "", "Lock-Token: <opaquelocktoken:x>"), http.StatusConflict, "UNLOCK wrong token")
	d.want(d.do("UNLOCK", "/docs/f.txt", "", "Lock-Token: <"+tok+">"), http.StatusNoContent, "UNLOCK")
	d.want(d.do(http.MethodPut, "/docs/f.txt", "v5"), http.StatusNoContent, "PUT after unlock")
}

func TestLockNullAndCollections(t *testing.T) {
	d := newDAV(t, Config{})
	r, tok := d.lock("alice", "/docs/new.txt", lockBody)
	d.want(r, http.StatusCreated, "LOCK a missing name")
	if s, ok := d.read("docs", "new.txt"); !ok || s != "" {
		t.Fatal("locked empty resource not created")
	}
	d.want(d.do(http.MethodPut, "/docs/new.txt", "data", "If: (<"+tok+">)"), http.StatusNoContent, "PUT into lock-null")
	d.file("docs", "dir/a.txt", "a")
	_, dtok := d.lock("alice", "/docs/dir/", lockBody)
	d.want(d.do(http.MethodPut, "/docs/dir/b.txt", "b"), http.StatusLocked, "PUT into a depth-infinity locked collection")
	d.want(d.do(http.MethodPut, "/docs/dir/b.txt", "b", "If: (<"+dtok+">)"), http.StatusCreated, "PUT with the collection's token")
	r, _ = d.lock("bob", "/docs/dir/a.txt", lockBody)
	d.want(r, http.StatusLocked, "exclusive lock inside a locked collection")
	d.want(d.do(http.MethodDelete, "/docs/dir", ""), http.StatusLocked, "DELETE locked collection")
	d.want(d.do(http.MethodDelete, "/docs/dir", "", "If: (<"+dtok+">)"), http.StatusNoContent, "DELETE with token")
	r, _ = d.lock("alice", "/docs/dir/", lockBody)
	d.want(r, http.StatusCreated, "locks went with the deleted collection")
}

func TestSharedLocks(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "s.txt", "s")
	r, t1 := d.lock("alice", "/docs/s.txt", sharedLockBody)
	d.want(r, http.StatusOK, "shared lock 1")
	r, _ = d.lock("bob", "/docs/s.txt", sharedLockBody)
	d.want(r, http.StatusOK, "shared lock 2")
	r, _ = d.lock("bob", "/docs/s.txt", lockBody)
	d.want(r, http.StatusLocked, "exclusive over shared")
	d.want(d.do(http.MethodPut, "/docs/s.txt", "x", "If: (<"+t1+">)"), http.StatusNoContent, "PUT under a shared lock")
}

func TestProppatch(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "p.txt", "p")
	win := `<D:propertyupdate xmlns:D="DAV:" xmlns:Z="urn:schemas-microsoft-com:"><D:set><D:prop>
<Z:Win32LastModifiedTime>Mon, 02 Nov 2026 10:00:00 GMT</Z:Win32LastModifiedTime>
<Z:Win32FileAttributes>00000020</Z:Win32FileAttributes></D:prop></D:set></D:propertyupdate>`
	r := d.do("PROPPATCH", "/docs/p.txt", win)
	d.want(r, http.StatusMultiStatus, "PROPPATCH Win32")
	resp := parseMS(t, r.body).Responses[0]
	if st, _ := propStatus(resp, win32NS, "Win32FileAttributes"); !strings.Contains(st, "200") {
		t.Fatalf("Win32 prop status %q", st)
	}
	mixed := `<D:propertyupdate xmlns:D="DAV:" xmlns:Z="urn:schemas-microsoft-com:" xmlns:o="urn:other">
<D:set><D:prop><Z:Win32FileAttributes>1</Z:Win32FileAttributes><o:color>red</o:color></D:prop></D:set>
<D:remove><D:prop><D:getetag/></D:prop></D:remove></D:propertyupdate>`
	resp = parseMS(t, d.do("PROPPATCH", "/docs/p.txt", mixed).body).Responses[0]
	if st, _ := propStatus(resp, "urn:other", "color"); !strings.Contains(st, "403") {
		t.Fatalf("dead prop status %q", st)
	}
	if st, _ := propStatus(resp, win32NS, "Win32FileAttributes"); !strings.Contains(st, "424") {
		t.Fatalf("dependent status %q", st)
	}
	d.want(d.do("PROPPATCH", "/docs/missing", win), http.StatusNotFound, "PROPPATCH missing")
	d.want(d.do("PROPPATCH", "/docs/p.txt", "<x/>"), http.StatusBadRequest, "PROPPATCH bad body")
}

func TestReadOnlyShare(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("media", "song.mp3", "music")
	d.want(d.do(http.MethodGet, "/media/song.mp3", ""), http.StatusOK, "GET read-only")
	for _, c := range []methodCase{
		{http.MethodPut, "/media/new", ""}, {http.MethodDelete, "/media/song.mp3", ""},
		{"MKCOL", "/media/d", ""}, {"MOVE", "/media/song.mp3", "Destination: /media/x.mp3"},
		{"COPY", "/media/song.mp3", "Destination: /media/x.mp3"}, {"PROPPATCH", "/media/song.mp3", ""},
	} {
		d.want(d.do(c.m, c.p, "", c.h), http.StatusForbidden, c.m+" on a read-only share")
	}
	r, _ := d.lock("alice", "/media/song.mp3", lockBody)
	d.want(r, http.StatusForbidden, "LOCK on a read-only share")
	d.want(d.do("COPY", "/media/song.mp3", "", "Destination: /other/song.mp3"), http.StatusCreated, "COPY out of a read-only share")
	if s, _ := d.read("media", "song.mp3"); s != "music" {
		t.Fatal("read-only file changed")
	}
}

func TestPrefixAndListing(t *testing.T) {
	d := newDAV(t, Config{Prefix: "/dav/"})
	d.file("docs", "<i onload=x>.txt", "x")
	r := d.do("PROPFIND", "/docs/", "", "Depth: 1")
	d.want(r, http.StatusMultiStatus, "PROPFIND under prefix")
	if !strings.Contains(r.body, "<D:href>/dav/docs/</D:href>") {
		t.Fatalf("prefix missing from hrefs: %s", r.body)
	}
	r = d.do(http.MethodGet, "/docs/", "")
	d.want(r, http.StatusOK, "GET collection")
	if strings.Contains(r.body, "<i onload") || !strings.Contains(r.body, "&lt;i onload=x&gt;.txt") {
		t.Fatalf("listing not escaped: %s", r.body)
	}
	if r.hdr.Get("Content-Security-Policy") == "" {
		t.Fatal("listing without CSP")
	}
	d.base = "http://" + d.host
	d.want(d.do("PROPFIND", "/docs/", "", "Depth: 0"), http.StatusNotFound, "outside the prefix")
}

func TestUnknownMethod(t *testing.T) {
	d := newDAV(t, Config{})
	d.want(d.do("BREW", "/docs/", ""), http.StatusMethodNotAllowed, "unknown method")
	d.want(d.do("PROPFIND", "/nosuch/", "", "Depth: 0"), http.StatusNotFound, "unknown share")
}

// methodCase is one request of a table-driven test.
type methodCase struct {
	m, p, h string
}
