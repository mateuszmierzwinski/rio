package s3

// Rule 25: the S3 server's security regression suite. Each test is written
// from an attacker's side — unauthenticated, or alice probing bob's
// buckets — and names the class of vulnerability it guards against. The
// classes are those disclosed against S3-compatible servers with the same
// functionality: MinIO, Ceph RGW, SeaweedFS, Garage, Zenko/CloudServer.

import (
	"bytes"
	"encoding/xml"
	"net"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// Signature bypass: a request with no, empty, malformed or SigV2
// signature is refused (MinIO / SeaweedFS unauthenticated-access class).
func TestCVESignatureMissingOrEmpty(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "secret.txt", "private")
	for name, hdr := range map[string]string{
		"none":      "",
		"empty sig": "AWS4-HMAC-SHA256 Credential=" + aliceKey + "/20260101/us-east-1/s3/aws4_request, SignedHeaders=host, Signature=",
		"garbage":   "AWS4-HMAC-SHA256 garbage",
		"sigv2":     "AWS " + aliceKey + ":c2lnbmF0dXJl",
		"bearer":    "Bearer x",
	} {
		req, _ := http.NewRequest("GET", h.base+"/photos/secret.txt", nil)
		if hdr != "" {
			req.Header.Set("Authorization", hdr)
		}
		st, body, _ := h.send(req)
		if st < 400 || strings.Contains(string(body), "private") {
			t.Errorf("%s: %d %s", name, st, body)
		}
	}
	st, body, _ := h.get("GET", h.base+"/photos/secret.txt?X-Amz-Algorithm=AWS4-HMAC-SHA256", nil)
	if st < 400 || strings.Contains(string(body), "private") {
		t.Fatalf("half a presigned URL: %d", st)
	}
}

// Signature bypass: wrong region or service in the scope (signature
// confusion across services, Ceph RGW / MinIO).
func TestCVEWrongRegionOrService(t *testing.T) {
	h := newHarness(t, nil)
	st, body, _ := h.do("GET", "/", nil, nil, nil, signOpts{region: "eu-west-1"})
	mustStatus(t, "wrong region", st, body, 400, "AuthorizationHeaderMalformed")
	st, body, _ = h.do("GET", "/", nil, nil, nil, signOpts{service: "iam"})
	mustStatus(t, "wrong service", st, body, 400, "AuthorizationHeaderMalformed")
}

// Signature bypass: a header that is not signed is never trusted — an
// x-amz-* header added in transit is refused, a signed one changed breaks
// the signature (Ceph RGW unsigned-header class).
func TestCVEUnsignedOrSwappedHeaders(t *testing.T) {
	h := newHarness(t, nil)
	h.do("PUT", "/photos/a.txt", nil, []byte("a"), nil, signOpts{})
	st, body, _ := h.do("PUT", "/photos/b.txt", nil, nil, nil, signOpts{unsigned: http.Header{"X-Amz-Copy-Source": {"docs/x"}}})
	mustStatus(t, "unsigned copy source", st, body, 403, "AccessDenied")
	st, body, _ = h.do("PUT", "/photos/b.txt", nil, nil, http.Header{"X-Amz-Copy-Source": {"photos/a.txt"}}, signOpts{
		mutate: func(r *http.Request) { r.Header.Set("X-Amz-Copy-Source", "docs/readme") },
	})
	mustStatus(t, "swapped copy source", st, body, 403, "SignatureDoesNotMatch")
	st, body, _ = h.do("GET", "/photos/a.txt", nil, nil, nil, signOpts{mutate: func(r *http.Request) {
		r.Header.Set("Authorization", strings.Replace(r.Header.Get("Authorization"), "host;", "", 1))
	}})
	if st != 400 && st != 403 {
		t.Fatalf("host not signed: %d %s", st, body)
	}
}

// Replay with an altered method, path or query: the signature covers all
// three (CloudServer / MinIO canonical-request confusion).
func TestCVEReplayAltered(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "a.txt", "a")
	h.writeFile("photos", "b.txt", "b")
	alter := map[string]func(*http.Request){
		"method": func(r *http.Request) { r.Method = "DELETE" },
		"path":   func(r *http.Request) { r.URL.Path = "/photos/b.txt"; r.URL.RawPath = "" },
		"query":  func(r *http.Request) { r.URL.RawQuery = "uploads=" },
		"host":   func(r *http.Request) { r.Host = "evil.example" },
	}
	for name, f := range alter {
		st, body, _ := h.do("GET", "/photos/a.txt", nil, nil, nil, signOpts{mutate: f})
		mustStatus(t, "altered "+name, st, body, 403, "SignatureDoesNotMatch")
	}
	if _, ok := h.file("photos", "a.txt"); !ok {
		t.Fatal("a replayed request with an altered method deleted the object")
	}
	st, body, _ := h.do("GET", "/photos/a.txt", nil, nil, nil, signOpts{host: "other.host:9000", mutate: func(r *http.Request) { r.Host = h.host }})
	mustStatus(t, "signed for another host", st, body, 403, "SignatureDoesNotMatch")
}

// Clock skew: a header-signed request more than 15 minutes from now is
// refused, so a captured request cannot be replayed later.
func TestCVEClockSkew(t *testing.T) {
	h := newHarness(t, nil)
	for _, d := range []time.Duration{16 * time.Minute, -16 * time.Minute, 24 * time.Hour} {
		st, body, _ := h.do("GET", "/", nil, nil, nil, signOpts{when: time.Now().Add(d)})
		mustStatus(t, "skew "+d.String(), st, body, 403, "RequestTimeTooSkewed")
	}
	st, body, _ := h.do("GET", "/", nil, nil, nil, signOpts{when: time.Now().Add(-10 * time.Minute)})
	mustStatus(t, "within skew", st, body, 200, "")
}

// Presigned URLs: expired, valid for more than 7 days, dated in the
// future, or re-used for another method or object.
func TestCVEPresignedExpiry(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "p.txt", "p")
	st, body, _ := h.get("GET", h.presign("GET", "/photos/p.txt", nil, "60", signOpts{when: time.Now().Add(-2 * time.Minute)}), nil)
	mustStatus(t, "expired", st, body, 403, "AccessDenied")
	st, body, _ = h.get("GET", h.presign("GET", "/photos/p.txt", nil, "604801", signOpts{}), nil)
	mustStatus(t, "> 7 days", st, body, 400, "AuthorizationQueryParametersError")
	st, body, _ = h.get("GET", h.presign("GET", "/photos/p.txt", nil, "0", signOpts{}), nil)
	mustStatus(t, "0 seconds", st, body, 400, "AuthorizationQueryParametersError")
	st, body, _ = h.get("GET", h.presign("GET", "/photos/p.txt", nil, "3600", signOpts{when: time.Now().Add(time.Hour)}), nil)
	mustStatus(t, "future date", st, body, 403, "AccessDenied")
	u := h.presign("GET", "/photos/p.txt", nil, "60", signOpts{})
	st, body, _ = h.get("DELETE", u, nil)
	mustStatus(t, "GET URL used for DELETE", st, body, 403, "SignatureDoesNotMatch")
	st, body, _ = h.get("GET", strings.Replace(u, "/p.txt", "/q.txt", 1), nil)
	mustStatus(t, "URL for another key", st, body, 403, "SignatureDoesNotMatch")
	st, body, _ = h.get("GET", u+"&X-Amz-Signature=00", nil)
	mustStatus(t, "repeated signature", st, body, 400, "AuthorizationQueryParametersError")
}

// Both auth forms at once is refused, not resolved in the attacker's favour.
func TestCVETwoAuthMechanisms(t *testing.T) {
	h := newHarness(t, nil)
	u := h.presign("GET", "/photos/x", nil, "60", signOpts{})
	st, body, _ := h.get("GET", u, http.Header{"Authorization": {"AWS4-HMAC-SHA256 x"}})
	mustStatus(t, "two mechanisms", st, body, 400, "InvalidArgument")
}

// A forged signature is reported to the Authenticator (lockout), an
// unknown key looks exactly like a wrong secret, and a locked-out key is
// refused without a signature check.
func TestCVEFailuresCountedAndKeysNotEnumerable(t *testing.T) {
	h := newHarness(t, nil)
	st, b1, _ := h.do("GET", "/", nil, nil, nil, signOpts{key: aliceKey, secret: "guess"})
	mustStatus(t, "wrong secret", st, b1, 403, "SignatureDoesNotMatch")
	if h.auth.failureCount() != 1 {
		t.Fatalf("failures %d", h.auth.failureCount())
	}
	st, b2, _ := h.do("GET", "/", nil, nil, nil, signOpts{key: "AKIANOBODY", secret: "guess"})
	mustStatus(t, "unknown key", st, b2, 403, "SignatureDoesNotMatch")
	h.auth.mu.Lock()
	h.auth.locked[aliceKey] = true
	h.auth.mu.Unlock()
	st, b3, _ := h.do("GET", "/", nil, nil, nil, signOpts{})
	mustStatus(t, "locked", st, b3, 403, "AccessDenied")
}

// Path traversal through keys: "..", encoded dots and slashes, backslash,
// NUL, the reserved area — never resolved, always refused, nothing written
// outside the share (MinIO CVE-2021-21287-style path handling, SeaweedFS
// traversal).
func TestCVEPathTraversalKeys(t *testing.T) {
	h := newHarness(t, nil)
	outside := filepath.Dir(h.roots["photos"])
	for _, raw := range []string{
		"/photos/../docs/x", "/photos/%2e%2e/docs/x", "/photos/a/%2E%2E/%2E%2E/x", "/photos/a%2F..%2F..%2Fx",
		"/photos/a%5C..%5Cx", "/photos/a%00b", "/photos/.fssd/stage/s3m-x", "/photos/.FSSD/x", "/photos//x",
		"/photos/./x", "/photos/a/./b",
	} {
		req, _ := http.NewRequest("PUT", h.base+"/", strings.NewReader("evil"))
		req.URL.Opaque = ""
		req.URL.RawPath = raw
		req.URL.Path, _ = url.PathUnescape(raw)
		st, body, _ := h.send(signRaw(h, req))
		if st != 400 {
			t.Errorf("%s: %d %s", raw, st, body)
		}
	}
	if entries, _ := os.ReadDir(outside); len(entries) != 1 {
		t.Fatalf("something was written beside the share: %d entries", len(entries))
	}
}

// signRaw signs a request whose path was set by hand.
func signRaw(h *harness, req *http.Request) *http.Request {
	signed, _ := h.newSigned(req.Method, req.URL.Path, nil, []byte("evil"), nil, signOpts{})
	signed.URL.RawPath = req.URL.RawPath
	signed.URL.Path = req.URL.Path
	return signed
}

// Path traversal through a copy source: the source is decoded once and
// must be a valid key in a bucket the caller may read.
func TestCVECopySourceTraversal(t *testing.T) {
	h := newHarness(t, nil)
	for _, src := range []string{
		"photos/../bobs/x", "photos/%2e%2e/bobs/x", "photos/a%2F..%2F..%2Fbobs%2Fx", "/../../etc/passwd",
		"photos/%252e%252e/x", "photos", "photos/", "photos/.fssd/stage/s3m-x", "photos/a%5Cb",
	} {
		st, body, _ := h.do("PUT", "/photos/dst", nil, nil, http.Header{"X-Amz-Copy-Source": {src}}, signOpts{})
		if st != 400 && st != 404 {
			t.Errorf("copy source %q: %d %s", src, st, body)
		}
	}
	if _, ok := h.file("photos", "dst"); ok {
		t.Fatal("a traversal copy produced an object")
	}
}

// Cross-tenant access: alice cannot list, read, write, delete in, or learn
// of a bucket shared with bob only (Garage / Zenko bucket-ACL class).
func TestCVECrossTenantBuckets(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("bobs", "private.txt", "bob's")
	for _, c := range []struct{ method, path string }{
		{"GET", "/bobs"}, {"GET", "/bobs/private.txt"}, {"HEAD", "/bobs/private.txt"},
		{"PUT", "/bobs/new.txt"}, {"DELETE", "/bobs/private.txt"}, {"POST", "/bobs/x?uploads"},
	} {
		path, rawq, _ := strings.Cut(c.path, "?")
		q, _ := parseRawQuery(rawq)
		st, body, _ := h.do(c.method, path, q, nil, nil, signOpts{})
		if st != 404 || strings.Contains(string(body), "bob's") {
			t.Errorf("%s %s: %d %s", c.method, c.path, st, body)
		}
	}
	_, body, _ := h.do("GET", "/", nil, nil, nil, signOpts{})
	if strings.Contains(string(body), "bobs") {
		t.Fatal("ListBuckets shows another user's bucket")
	}
	if got, _ := h.file("bobs", "private.txt"); got != "bob's" {
		t.Fatal("bob's object changed")
	}
}

// Copy from a bucket the caller cannot read: the source bucket is checked
// for the caller (MinIO privilege-escalation class, CVE-2023-28432's
// "trust the request's claims" family).
func TestCVECopyFromUnreadableBucket(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("bobs", "private.txt", "bob's")
	st, body, _ := h.do("PUT", "/photos/stolen.txt", nil, nil, http.Header{"X-Amz-Copy-Source": {"bobs/private.txt"}}, signOpts{})
	mustStatus(t, "copy from bobs", st, body, 404, "NoSuchBucket")
	id := createUpload(t, h, "/photos/stolen2.txt", signOpts{})
	st, body, _ = h.do("PUT", "/photos/stolen2.txt", url.Values{"partNumber": {"1"}, "uploadId": {id}}, nil,
		http.Header{"X-Amz-Copy-Source": {"bobs/private.txt"}}, signOpts{})
	mustStatus(t, "part copy from bobs", st, body, 404, "NoSuchBucket")
	if _, ok := h.file("photos", "stolen.txt"); ok {
		t.Fatal("copied from an unreadable bucket")
	}
}

// Read-only shares: every write is AccessDenied and nothing changes.
func TestCVEReadOnlyShareWritesDenied(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("docs", "r.txt", "original")
	writes := []struct {
		method, path string
		q            url.Values
		hdr          http.Header
	}{
		{"PUT", "/docs/r.txt", nil, nil},
		{"PUT", "/docs/new/", nil, nil},
		{"DELETE", "/docs/r.txt", nil, nil},
		{"PUT", "/docs/c.txt", nil, http.Header{"X-Amz-Copy-Source": {"docs/r.txt"}}},
		{"POST", "/docs/m.bin", url.Values{"uploads": {""}}, nil},
	}
	for _, w := range writes {
		st, body, _ := h.do(w.method, w.path, w.q, []byte("x"), w.hdr, signOpts{})
		mustStatus(t, w.method+" "+w.path, st, body, 403, "AccessDenied")
	}
	st, body := multiDelete(t, h, "docs", deleteXML(false, "r.txt"))
	mustStatus(t, "multi delete", st, body, 403, "AccessDenied")
	if got, _ := h.file("docs", "r.txt"); got != "original" {
		t.Fatal("read-only object changed")
	}
	if _, ok := h.file("docs", ".fssd"); ok {
		t.Fatal("a read-only share got a reserved area")
	}
}

// POST policy uploads are refused (MinIO CVE-2023-28434: a crafted POST
// policy bypassed write checks).
func TestCVEPostPolicyRefused(t *testing.T) {
	h := newHarness(t, nil)
	form := "--b\r\nContent-Disposition: form-data; name=\"key\"\r\n\r\nx.txt\r\n--b\r\nContent-Disposition: form-data; name=\"file\"; filename=\"x\"\r\n\r\nevil\r\n--b--\r\n"
	req, _ := http.NewRequest("POST", h.base+"/photos", strings.NewReader(form))
	req.Header.Set("Content-Type", "multipart/form-data; boundary=b")
	st, _, _ := h.send(req)
	if st != 403 {
		t.Fatalf("anonymous POST policy: %d", st)
	}
	st, body, _ := h.do("POST", "/photos", nil, []byte(form), http.Header{"Content-Type": {"multipart/form-data; boundary=b"}}, signOpts{})
	mustStatus(t, "signed POST policy", st, body, 501, "NotImplemented")
	if _, ok := h.file("photos", "x.txt"); ok {
		t.Fatal("POST policy upload wrote an object")
	}
}

// XML bombs and oversized bodies: entity expansion, DOCTYPE, deep nesting
// and bodies past 1 MiB are refused before they cost anything.
func TestCVEXMLBombsAndOversize(t *testing.T) {
	h := newHarness(t, func(c *Config) { c.MaxXMLBytes = 64 << 10 })
	bombs := map[string]string{
		"billion laughs": `<?xml version="1.0"?><!DOCTYPE lolz [<!ENTITY lol "lol"><!ENTITY lol2 "&lol;&lol;&lol;">]><Delete><Object><Key>&lol2;</Key></Object></Delete>`,
		"external":       `<?xml version="1.0"?><!DOCTYPE x [<!ENTITY xxe SYSTEM "file:///etc/passwd">]><Delete><Object><Key>&xxe;</Key></Object></Delete>`,
		"deep":           strings.Repeat("<a>", 100) + strings.Repeat("</a>", 100),
		"undefined":      `<Delete><Object><Key>&nope;</Key></Object></Delete>`,
	}
	for name, body := range bombs {
		st, b := multiDelete(t, h, "photos", body)
		mustStatus(t, name, st, b, 400, "MalformedXML")
	}
	big := "<Delete>" + strings.Repeat("<Object><Key>k</Key></Object>", 4000) + "</Delete>"
	st, b := multiDelete(t, h, "photos", big)
	mustStatus(t, "oversized XML", st, b, 400, "MaxMessageLengthExceeded")
}

// Multipart abuse: part numbers out of range, a 10001st part, another
// user's upload id, a forged or traversal upload id.
func TestCVEMultipartAbuse(t *testing.T) {
	h := newHarness(t, nil)
	id := createUpload(t, h, "/docs/shared.bin", signOpts{key: bobKey, secret: bobSecret})
	for _, n := range []string{"0", "10001", "-1", "1e3", "99999999999999999999", ""} {
		st, body, _ := h.do("PUT", "/photos/x", url.Values{"partNumber": {n}, "uploadId": {id}}, []byte("x"), nil, signOpts{})
		mustStatus(t, "part "+n, st, body, 400, "InvalidArgument")
	}
	st, body, _ := h.do("GET", "/docs/shared.bin", url.Values{"uploadId": {id}}, nil, nil, signOpts{})
	mustStatus(t, "alice lists bob's parts (read-only share)", st, body, 403, "AccessDenied")
	h.dir.setPerm("docs", "alice", fsys.PermWrite)
	for _, c := range []struct{ method, key string }{{"GET", "/docs/shared.bin"}, {"DELETE", "/docs/shared.bin"}, {"POST", "/docs/shared.bin"}, {"PUT", "/docs/other.bin"}} {
		q := url.Values{"uploadId": {id}}
		if c.method == "PUT" {
			q.Set("partNumber", "1")
		}
		st, body, _ := h.do(c.method, c.key, q, []byte(deleteXML(false)), nil, signOpts{})
		mustStatus(t, "alice uses bob's upload: "+c.method, st, body, 404, "NoSuchUpload")
	}
	for _, bad := range []string{"../../x", "s3m-" + id, strings.ToUpper(id), id + "0", "%2e%2e%2fx"} {
		st, body, _ := h.do("PUT", "/photos/x", url.Values{"partNumber": {"1"}, "uploadId": {bad}}, []byte("x"), nil, signOpts{})
		mustStatus(t, "upload id "+bad, st, body, 404, "NoSuchUpload")
	}
	complete := "<CompleteMultipartUpload>" + strings.Repeat("<Part><PartNumber>1</PartNumber><ETag>x</ETag></Part>", 10001) + "</CompleteMultipartUpload>"
	own := createUpload(t, h, "/photos/many", signOpts{})
	st, body, _ = h.do("POST", "/photos/many", url.Values{"uploadId": {own}}, []byte(complete), nil, signOpts{})
	mustStatus(t, "10001 parts", st, body, 400, "MalformedXML")
}

// Range header abuse: many ranges, overflowing numbers and inverted
// ranges never serve more than the object or fail open.
func TestCVERangeAbuse(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "r", "0123456789")
	many := "bytes=" + strings.Repeat("0-1,", 2000) + "0-1"
	for _, rng := range []string{many, "bytes=0-99999999999999999999999", "bytes=-99999999999999999999", "bytes=9223372036854775807-", "bytes=+1-2", "bytes=1--2"} {
		st, body, _ := h.do("GET", "/photos/r", nil, nil, http.Header{"Range": {rng}}, signOpts{})
		if (st != 200 && st != 206 && st != 416) || len(body) > 10 && st != 416 {
			t.Errorf("range %.40s: %d %d bytes", rng, st, len(body))
		}
	}
}

// A payload whose hash does not match commits nothing: not the object, not
// its folders, not a part.
func TestCVEPayloadHashMismatchCommitsNothing(t *testing.T) {
	h := newHarness(t, nil)
	wrong := strings.Repeat("ab", 32)
	st, body, _ := h.do("PUT", "/photos/new/dir/x.bin", nil, []byte("payload"), nil, signOpts{payload: wrong})
	mustStatus(t, "hash mismatch", st, body, 400, "XAmzContentSHA256Mismatch")
	if _, ok := h.file("photos", "new"); ok {
		t.Fatal("hash mismatch left a folder or object behind")
	}
	id := createUpload(t, h, "/photos/p.bin", signOpts{})
	st, body, _ = h.do("PUT", "/photos/p.bin", url.Values{"partNumber": {"1"}, "uploadId": {id}}, []byte("part"), nil, signOpts{payload: wrong})
	mustStatus(t, "part hash mismatch", st, body, 400, "XAmzContentSHA256Mismatch")
	st, body, _ = h.do("GET", "/photos/p.bin", url.Values{"uploadId": {id}}, nil, nil, signOpts{})
	var lp ListPartsResult
	if st != 200 || xml.Unmarshal(body, &lp) != nil || len(lp.Parts) != 0 {
		t.Fatalf("a mismatched part was recorded: %s", body)
	}
	entries, _ := os.ReadDir(filepath.Join(h.roots["photos"], ".fssd", "stage"))
	if len(entries) != 1 {
		t.Fatalf("staged files: %d; only the manifest should remain", len(entries))
	}
}

// Secrets never leave: not in a response, not in the log, and every
// secret handed out is zeroed after its check.
func TestCVESecretNeverLeaks(t *testing.T) {
	h := newHarness(t, nil)
	var all bytes.Buffer
	collect := func(st int, body []byte, hdr http.Header) {
		all.Write(body)
		for k, v := range hdr {
			all.WriteString(k + strings.Join(v, ","))
		}
	}
	collect(h.do("PUT", "/photos/s.txt", nil, []byte("x"), nil, signOpts{}))
	collect(h.do("GET", "/photos/s.txt", nil, nil, nil, signOpts{secret: "wrong", key: aliceKey}))
	collect(h.do("GET", "/nosuch/x", nil, nil, nil, signOpts{}))
	collect(h.get("GET", h.presign("GET", "/photos/s.txt", nil, "60", signOpts{}), nil))
	collect(h.chunkedPutResult("/photos/c.bin"))
	for _, s := range []string{aliceSecret, bobSecret, h.roots["photos"]} {
		if strings.Contains(all.String(), s) || strings.Contains(h.logs.String(), s) {
			t.Fatalf("%q leaked", s)
		}
	}
	if !h.auth.allZeroed() {
		t.Fatal("a secret handed out was not zeroed")
	}
}

// chunkedPutResult adapts chunkedPut to the collector's shape.
func (h *harness) chunkedPutResult(path string) (int, []byte, http.Header) {
	st, b := h.chunkedPut(path, []byte("chunked"), 4, nil)
	return st, b, nil
}

// Errors carry no host path or OS error text.
func TestCVEErrorsCarryNoHostDetail(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "f", "x")
	for _, p := range []string{"/photos/f/under", "/photos/missing", "/nosuch/k"} {
		_, body, _ := h.do("GET", p, nil, nil, nil, signOpts{})
		if strings.Contains(string(body), h.roots["photos"]) || strings.Contains(string(body), "no such file") {
			t.Errorf("%s: %s", p, body)
		}
	}
}

// Resource exhaustion: past MaxConnsPerIP a connection is closed at once,
// and a stalled body read is cut by the idle deadline.
func TestCVEConnectionCapAndSlowBody(t *testing.T) {
	h := newHarness(t, func(c *Config) { c.MaxConnsPerIP = 2; c.BodyIdleTimeout = 300 * time.Millisecond })
	var conns []net.Conn
	for range 2 {
		c, err := net.Dial("tcp", h.host)
		if err != nil {
			t.Fatal(err)
		}
		conns = append(conns, c)
	}
	c3, err := net.Dial("tcp", h.host)
	if err == nil {
		_ = c3.SetReadDeadline(time.Now().Add(2 * time.Second))
		if n, rerr := c3.Read(make([]byte, 1)); n != 0 || rerr == nil {
			t.Fatal("third connection from one address was served")
		}
		_ = c3.Close()
	}
	for _, c := range conns {
		_ = c.Close()
	}
	time.Sleep(300 * time.Millisecond)
	req, _ := h.newSigned("PUT", "/photos/slow", nil, nil, nil, signOpts{payload: unsignedPayload})
	c, err := net.Dial("tcp", h.host)
	if err != nil {
		t.Fatal(err)
	}
	defer closeQuietly(c)
	head := "PUT /photos/slow HTTP/1.1\r\nHost: " + req.Host + "\r\nContent-Length: 100\r\n"
	for k, v := range req.Header {
		head += k + ": " + v[0] + "\r\n"
	}
	_, _ = c.Write([]byte(head + "\r\nonly-a-little"))
	_ = c.SetReadDeadline(time.Now().Add(3 * time.Second))
	buf := make([]byte, 512)
	n, _ := c.Read(buf)
	if n > 0 && !strings.Contains(string(buf[:n]), "400") {
		t.Fatalf("stalled body answered %q", buf[:n])
	}
	if _, ok := h.file("photos", "slow"); ok {
		t.Fatal("a stalled upload was committed")
	}
}

// Oversized headers are refused by the server's header limit.
func TestCVEOversizedHeaders(t *testing.T) {
	h := newHarness(t, func(c *Config) { c.MaxHeaderBytes = 4096 })
	req, _ := http.NewRequest("GET", h.base+"/", nil)
	req.Header.Set("X-Big", strings.Repeat("a", 20000))
	st, _, _ := h.send(req)
	if st != http.StatusRequestHeaderFieldsTooLarge {
		t.Fatalf("oversized header: %d", st)
	}
}

// Listing is bounded: max-keys past 1000 is capped and a huge directory
// is cut at the walk limit (and continues correctly).
func TestCVEListingBounded(t *testing.T) {
	h := newHarness(t, func(c *Config) { c.ListWalkLimit = 10 })
	for i := range 25 {
		h.writeFile("photos", "k"+strconv.Itoa(100+i), "x")
	}
	var all []string
	q := url.Values{"list-type": {"2"}, "max-keys": {"100000"}}
	for range 20 {
		st, body, _ := h.do("GET", "/photos", q, nil, nil, signOpts{})
		var r ListBucketResultV2
		if st != 200 || xml.Unmarshal(body, &r) != nil || len(r.Contents) > 10 {
			t.Fatalf("page %d %s", st, body)
		}
		all = append(all, keysOf(r.listBucketBase)...)
		if !r.IsTruncated {
			break
		}
		q.Set("continuation-token", r.NextContinuationToken)
	}
	if len(all) != 25 {
		t.Fatalf("walk-limited listing found %d of 25 keys", len(all))
	}
}
