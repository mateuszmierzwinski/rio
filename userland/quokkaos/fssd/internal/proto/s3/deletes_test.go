package s3

import (
	"encoding/xml"
	"net/http"
	"net/url"
	"strings"
	"testing"
)

// deleteXML is a DeleteObjects body for keys.
func deleteXML(quiet bool, keys ...string) string {
	var b strings.Builder
	b.WriteString("<Delete>")
	if quiet {
		b.WriteString("<Quiet>true</Quiet>")
	}
	for _, k := range keys {
		b.WriteString("<Object><Key>" + k + "</Key></Object>")
	}
	b.WriteString("</Delete>")
	return b.String()
}

// multiDelete posts a DeleteObjects request with a correct Content-MD5.
func multiDelete(t *testing.T, h *harness, bucket, body string) (int, []byte) {
	t.Helper()
	st, b, _ := h.do("POST", "/"+bucket, url.Values{"delete": {""}}, []byte(body), http.Header{"Content-Md5": {md5B64(body)}}, signOpts{})
	return st, b
}

func TestDeleteObjects(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "a.txt", "1")
	h.writeFile("photos", "d/b.txt", "2")
	st, body := multiDelete(t, h, "photos", deleteXML(false, "a.txt", "d/b.txt", "missing", "../escape"))
	mustStatus(t, "multi delete", st, body, 200, "")
	var r DeleteResult
	if err := xml.Unmarshal(body, &r); err != nil {
		t.Fatal(err)
	}
	if len(r.Deleted) != 3 || len(r.Errors) != 1 || r.Errors[0].Key != "../escape" || r.Errors[0].Code != "InvalidArgument" {
		t.Fatalf("result %s", body)
	}
	if _, ok := h.file("photos", "a.txt"); ok {
		t.Fatal("a.txt not deleted")
	}
	st, body = multiDelete(t, h, "photos", deleteXML(true, "x"))
	if st != 200 || strings.Contains(string(body), "<Deleted>") {
		t.Fatalf("quiet %d %s", st, body)
	}
}

func TestDeleteObjectsIntegrity(t *testing.T) {
	h := newHarness(t, nil)
	body := deleteXML(false, "a")
	st, b, _ := h.do("POST", "/photos", url.Values{"delete": {""}}, []byte(body), nil, signOpts{})
	mustStatus(t, "no md5", st, b, 400, "InvalidRequest")
	st, b, _ = h.do("POST", "/photos", url.Values{"delete": {""}}, []byte(body), http.Header{"Content-Md5": {md5B64("x")}}, signOpts{})
	mustStatus(t, "wrong md5", st, b, 400, "BadDigest")
}

func TestDeleteObjectsLimits(t *testing.T) {
	h := newHarness(t, nil)
	keys := make([]string, 1001)
	for i := range keys {
		keys[i] = "k"
	}
	st, body := multiDelete(t, h, "photos", deleteXML(false, keys...))
	mustStatus(t, "1001 keys", st, body, 400, "MalformedXML")
	st, body = multiDelete(t, h, "photos", "<Delete></Delete>")
	mustStatus(t, "no keys", st, body, 400, "MalformedXML")
	st, body = multiDelete(t, h, "docs", deleteXML(false, "a"))
	mustStatus(t, "read-only bucket", st, body, 403, "AccessDenied")
}

func BenchmarkDeleteObjects(b *testing.B) {
	h := newHarness(b, nil)
	body := deleteXML(true, "a", "b", "c")
	hdr := http.Header{"Content-Md5": {md5B64(body)}}
	for b.Loop() {
		h.do("POST", "/photos", url.Values{"delete": {""}}, []byte(body), hdr, signOpts{})
	}
}
