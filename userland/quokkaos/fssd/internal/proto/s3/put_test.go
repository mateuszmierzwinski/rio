package s3

import (
	"encoding/xml"
	"net/http"
	"testing"
)

func TestCopyObject(t *testing.T) {
	h := newHarness(t, nil)
	h.do("PUT", "/photos/src.txt", nil, []byte("copy me"), nil, signOpts{})
	st, body, _ := h.do("PUT", "/photos/dir/dst.txt", nil, nil, http.Header{"X-Amz-Copy-Source": {"/photos/src.txt"}}, signOpts{})
	mustStatus(t, "copy", st, body, 200, "")
	var res CopyObjectResult
	if err := xml.Unmarshal(body, &res); err != nil || res.ETag != `"`+md5Hex("copy me")+`"` {
		t.Fatalf("copy result %s %v", body, err)
	}
	if got, _ := h.file("photos", "dir/dst.txt"); got != "copy me" {
		t.Fatalf("copied %q", got)
	}
	st, body, _ = h.do("PUT", "/photos/from-docs.txt", nil, nil, http.Header{"X-Amz-Copy-Source": {"docs/readme.txt"}}, signOpts{})
	mustStatus(t, "copy missing", st, body, 404, "NoSuchKey")
}

func TestCopyEncodedSource(t *testing.T) {
	h := newHarness(t, nil)
	h.do("PUT", "/photos/a b/ü.txt", nil, []byte("x"), nil, signOpts{})
	src := "photos/" + uriEncode("a b/ü.txt", false)
	st, body, _ := h.do("PUT", "/photos/c.txt", nil, nil, http.Header{"X-Amz-Copy-Source": {src}}, signOpts{})
	mustStatus(t, "encoded source", st, body, 200, "")
}

func TestCopyToItself(t *testing.T) {
	h := newHarness(t, nil)
	h.do("PUT", "/photos/s.txt", nil, []byte("same"), nil, signOpts{})
	st, body, _ := h.do("PUT", "/photos/s.txt", nil, nil, http.Header{"X-Amz-Copy-Source": {"photos/s.txt"}}, signOpts{})
	mustStatus(t, "self copy", st, body, 400, "InvalidRequest")
	st, body, _ = h.do("PUT", "/photos/s.txt", nil, nil, http.Header{
		"X-Amz-Copy-Source": {"photos/s.txt"}, "X-Amz-Metadata-Directive": {"REPLACE"},
	}, signOpts{})
	mustStatus(t, "self copy REPLACE", st, body, 200, "")
	if got, _ := h.file("photos", "s.txt"); got != "same" {
		t.Fatalf("after self copy %q", got)
	}
}

func TestCopySourceConditions(t *testing.T) {
	h := newHarness(t, nil)
	_, _, hdr := h.do("PUT", "/photos/s.txt", nil, []byte("v"), nil, signOpts{})
	st, body, _ := h.do("PUT", "/photos/d.txt", nil, nil, http.Header{
		"X-Amz-Copy-Source": {"photos/s.txt"}, "X-Amz-Copy-Source-If-Match": {`"nope"`},
	}, signOpts{})
	mustStatus(t, "if-match fails", st, body, 412, "PreconditionFailed")
	st, body, _ = h.do("PUT", "/photos/d.txt", nil, nil, http.Header{
		"X-Amz-Copy-Source": {"photos/s.txt"}, "X-Amz-Copy-Source-If-None-Match": {hdr.Get("ETag")},
	}, signOpts{})
	mustStatus(t, "if-none-match fails", st, body, 412, "PreconditionFailed")
}

func TestCopyVersionID(t *testing.T) {
	h := newHarness(t, nil)
	h.do("PUT", "/photos/s.txt", nil, []byte("v"), nil, signOpts{})
	st, body, _ := h.do("PUT", "/photos/d.txt", nil, nil, http.Header{"X-Amz-Copy-Source": {"photos/s.txt?versionId=null"}}, signOpts{})
	mustStatus(t, "versionId=null", st, body, 200, "")
	st, body, _ = h.do("PUT", "/photos/d.txt", nil, nil, http.Header{"X-Amz-Copy-Source": {"photos/s.txt?versionId=3"}}, signOpts{})
	mustStatus(t, "versionId=3", st, body, 400, "InvalidArgument")
}

func BenchmarkPutObject(b *testing.B) {
	h := newHarness(b, nil)
	data := make([]byte, 4096)
	for b.Loop() {
		h.do("PUT", "/photos/bench.bin", nil, data, nil, signOpts{})
	}
}
