package s3

import (
	"crypto/md5" //nolint:gosec // S3 ETag
	"encoding/hex"
	"encoding/xml"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// createUpload starts an upload of key in photos and answers its id.
func createUpload(t *testing.T, h *harness, key string, o signOpts) string {
	t.Helper()
	st, body, _ := h.do("POST", key, url.Values{"uploads": {""}}, nil, nil, o)
	mustStatus(t, "create upload", st, body, 200, "")
	var r InitiateMultipartUploadResult
	if err := xml.Unmarshal(body, &r); err != nil || !validUploadID(r.UploadID) {
		t.Fatalf("initiate %s", body)
	}
	return r.UploadID
}

// uploadPart sends one part and answers its ETag.
func uploadPart(t *testing.T, h *harness, key, id string, n int, data string) string {
	t.Helper()
	st, body, hdr := h.do("PUT", key, url.Values{"partNumber": {strconv.Itoa(n)}, "uploadId": {id}}, []byte(data), nil, signOpts{})
	mustStatus(t, "upload part", st, body, 200, "")
	return hdr.Get("ETag")
}

// completeXML is a CompleteMultipartUpload body.
func completeXML(parts map[int]string, order []int) []byte {
	var b strings.Builder
	b.WriteString("<CompleteMultipartUpload>")
	for _, n := range order {
		b.WriteString("<Part><PartNumber>" + strconv.Itoa(n) + "</PartNumber><ETag>" + parts[n] + "</ETag></Part>")
	}
	b.WriteString("</CompleteMultipartUpload>")
	return []byte(b.String())
}

func TestMultipartFullFlow(t *testing.T) {
	h := newHarness(t, nil)
	id := createUpload(t, h, "/photos/big/file.bin", signOpts{})
	etags := map[int]string{
		1: uploadPart(t, h, "/photos/big/file.bin", id, 1, "aaaaa"),
		2: uploadPart(t, h, "/photos/big/file.bin", id, 2, "bbbbb"),
	}
	etags[2] = uploadPart(t, h, "/photos/big/file.bin", id, 2, "BBBBB")
	etags[3] = uploadPart(t, h, "/photos/big/file.bin", id, 3, "cc")
	st, body, _ := h.do("GET", "/photos/big/file.bin", url.Values{"uploadId": {id}}, nil, nil, signOpts{})
	var lp ListPartsResult
	if st != 200 || xml.Unmarshal(body, &lp) != nil || len(lp.Parts) != 3 || lp.Parts[1].ETag != etags[2] {
		t.Fatalf("list parts %d %s", st, body)
	}
	st, body, _ = h.do("GET", "/photos", url.Values{"uploads": {""}}, nil, nil, signOpts{})
	var lu ListMultipartUploadsResult
	if st != 200 || xml.Unmarshal(body, &lu) != nil || len(lu.Uploads) != 1 || lu.Uploads[0].UploadID != id {
		t.Fatalf("list uploads %d %s", st, body)
	}
	st, body, _ = h.do("POST", "/photos/big/file.bin", url.Values{"uploadId": {id}}, completeXML(etags, []int{1, 2, 3}), nil, signOpts{})
	mustStatus(t, "complete", st, body, 200, "")
	var cr CompleteMultipartUploadResult
	if err := xml.Unmarshal(body, &cr); err != nil || cr.ETag != `"`+wantMultipartETag("aaaaa", "BBBBB", "cc")+`"` {
		t.Fatalf("complete result %s", body)
	}
	if got, _ := h.file("photos", "big/file.bin"); got != "aaaaaBBBBBcc" {
		t.Fatalf("assembled %q", got)
	}
	_, _, hdr := h.do("HEAD", "/photos/big/file.bin", nil, nil, nil, signOpts{})
	if hdr.Get("ETag") != cr.ETag {
		t.Fatalf("HEAD ETag %s; complete said %s", hdr.Get("ETag"), cr.ETag)
	}
	assertNoStaged(t, h, "photos")
	st, body, _ = h.do("PUT", "/photos/big/file.bin", url.Values{"partNumber": {"4"}, "uploadId": {id}}, []byte("x"), nil, signOpts{})
	mustStatus(t, "part after complete", st, body, 404, "NoSuchUpload")
}

// wantMultipartETag is S3's multipart ETag of these parts.
func wantMultipartETag(parts ...string) string {
	var cat []byte
	for _, p := range parts {
		s := md5.Sum([]byte(p)) //nolint:gosec // S3 ETag
		cat = append(cat, s[:]...)
	}
	s := md5.Sum(cat) //nolint:gosec // S3 ETag
	return hex.EncodeToString(s[:]) + "-" + strconv.Itoa(len(parts))
}

// assertNoStaged fails if a share's reserved area holds staged files.
func assertNoStaged(t *testing.T, h *harness, share string) {
	t.Helper()
	entries, _ := os.ReadDir(filepath.Join(h.roots[share], fsys.ReservedName, "stage"))
	if len(entries) != 0 {
		t.Fatalf("%d staged files left behind", len(entries))
	}
}

func TestMultipartCompleteChecks(t *testing.T) {
	h := newHarness(t, func(c *Config) { c.MinPartSize = 4 })
	key := "/photos/m.bin"
	id := createUpload(t, h, key, signOpts{})
	etags := map[int]string{1: uploadPart(t, h, key, id, 1, "aa"), 2: uploadPart(t, h, key, id, 2, "bbbb")}
	cases := []struct {
		body []byte
		code string
	}{
		{completeXML(etags, []int{2, 1}), "InvalidPartOrder"},
		{completeXML(etags, []int{1, 1}), "InvalidPartOrder"},
		{completeXML(map[int]string{2: `"0000"`}, []int{2}), "InvalidPart"},
		{completeXML(etags, []int{2, 3}), "InvalidPart"},
		{completeXML(etags, []int{1, 2}), "EntityTooSmall"},
		{[]byte("<CompleteMultipartUpload></CompleteMultipartUpload>"), "MalformedXML"},
		{[]byte("not xml"), "MalformedXML"},
	}
	for _, c := range cases {
		st, body, _ := h.do("POST", key, url.Values{"uploadId": {id}}, c.body, nil, signOpts{})
		mustStatus(t, "complete "+c.code, st, body, 400, c.code)
	}
	st, body, _ := h.do("POST", key, url.Values{"uploadId": {id}}, completeXML(etags, []int{2}), nil, signOpts{})
	mustStatus(t, "complete one part", st, body, 200, "")
	assertNoStaged(t, h, "photos")
}

func TestMultipartAbort(t *testing.T) {
	h := newHarness(t, nil)
	id := createUpload(t, h, "/photos/x", signOpts{})
	uploadPart(t, h, "/photos/x", id, 1, "data")
	st, body, _ := h.do("DELETE", "/photos/x", url.Values{"uploadId": {id}}, nil, nil, signOpts{})
	mustStatus(t, "abort", st, body, 204, "")
	assertNoStaged(t, h, "photos")
	st, body, _ = h.do("DELETE", "/photos/x", url.Values{"uploadId": {id}}, nil, nil, signOpts{})
	mustStatus(t, "abort twice", st, body, 404, "NoSuchUpload")
	if _, ok := h.file("photos", "x"); ok {
		t.Fatal("aborted upload produced an object")
	}
}

func TestMultipartSurvivesRestart(t *testing.T) {
	h := newHarness(t, nil)
	id := createUpload(t, h, "/photos/r.bin", signOpts{})
	e1 := uploadPart(t, h, "/photos/r.bin", id, 1, "first")
	h2 := &harness{t: t, logs: &syncBuffer{}, roots: h.roots, dir: h.dir, auth: h.auth}
	h2.start(Config{MinPartSize: 1})
	e2 := uploadPart(t, h2, "/photos/r.bin", id, 2, "second")
	st, body, _ := h2.do("POST", "/photos/r.bin", url.Values{"uploadId": {id}}, completeXML(map[int]string{1: e1, 2: e2}, []int{1, 2}), nil, signOpts{})
	mustStatus(t, "complete after restart", st, body, 200, "")
	if got, _ := h2.file("photos", "r.bin"); got != "firstsecond" {
		t.Fatalf("assembled %q", got)
	}
}

func TestUploadPartCopy(t *testing.T) {
	h := newHarness(t, nil)
	h.do("PUT", "/photos/src.bin", nil, []byte("0123456789"), nil, signOpts{})
	id := createUpload(t, h, "/photos/dst.bin", signOpts{})
	st, body, _ := h.do("PUT", "/photos/dst.bin", url.Values{"partNumber": {"1"}, "uploadId": {id}}, nil, http.Header{
		"X-Amz-Copy-Source": {"photos/src.bin"}, "X-Amz-Copy-Source-Range": {"bytes=2-6"},
	}, signOpts{})
	mustStatus(t, "upload part copy", st, body, 200, "")
	var cp CopyPartResult
	if err := xml.Unmarshal(body, &cp); err != nil || cp.ETag != `"`+md5Hex("23456")+`"` {
		t.Fatalf("copy part %s", body)
	}
	st, body, _ = h.do("PUT", "/photos/dst.bin", url.Values{"partNumber": {"2"}, "uploadId": {id}}, nil, http.Header{
		"X-Amz-Copy-Source": {"photos/src.bin"}, "X-Amz-Copy-Source-Range": {"bytes=5-10"},
	}, signOpts{})
	mustStatus(t, "copy range past end", st, body, 416, "InvalidRange")
	st, body, _ = h.do("POST", "/photos/dst.bin", url.Values{"uploadId": {id}}, completeXML(map[int]string{1: cp.ETag}, []int{1}), nil, signOpts{})
	mustStatus(t, "complete", st, body, 200, "")
	if got, _ := h.file("photos", "dst.bin"); got != "23456" {
		t.Fatalf("assembled %q", got)
	}
}

func TestUploadPartContentMD5(t *testing.T) {
	h := newHarness(t, nil)
	id := createUpload(t, h, "/photos/m", signOpts{})
	st, body, _ := h.do("PUT", "/photos/m", url.Values{"partNumber": {"1"}, "uploadId": {id}}, []byte("abc"),
		http.Header{"Content-Md5": {md5B64("abd")}}, signOpts{})
	mustStatus(t, "bad part md5", st, body, 400, "BadDigest")
	st, body, _ = h.do("GET", "/photos/m", url.Values{"uploadId": {id}}, nil, nil, signOpts{})
	var lp ListPartsResult
	if st != 200 || xml.Unmarshal(body, &lp) != nil || len(lp.Parts) != 0 {
		t.Fatalf("a refused part was recorded: %s", body)
	}
}

func TestListPartsPaging(t *testing.T) {
	h := newHarness(t, nil)
	id := createUpload(t, h, "/photos/p", signOpts{})
	for n := 1; n <= 5; n++ {
		uploadPart(t, h, "/photos/p", id, n, "part"+strconv.Itoa(n))
	}
	st, body, _ := h.do("GET", "/photos/p", url.Values{"uploadId": {id}, "max-parts": {"2"}, "part-number-marker": {"2"}}, nil, nil, signOpts{})
	var lp ListPartsResult
	if st != 200 || xml.Unmarshal(body, &lp) != nil || len(lp.Parts) != 2 || lp.Parts[0].PartNumber != 3 ||
		!lp.IsTruncated || lp.NextPartNumberMarker != 4 {
		t.Fatalf("paged parts %s", body)
	}
}

func TestTooManyUploads(t *testing.T) {
	h := newHarness(t, func(c *Config) { c.MaxUploads = 2 })
	createUpload(t, h, "/photos/1", signOpts{})
	createUpload(t, h, "/photos/2", signOpts{})
	st, body, _ := h.do("POST", "/photos/3", url.Values{"uploads": {""}}, nil, nil, signOpts{})
	mustStatus(t, "third upload", st, body, 503, "SlowDown")
}

func TestPartsReaderMissingPart(t *testing.T) {
	h := newHarness(t, nil)
	tree, _ := h.dir.Open(t.Context(), aliceWho(), shares.S3, "photos")
	pr := &partsReader{tree: tree, parts: []selectedPart{{record: partRecord{Stage: "bad/key", Size: 3}}}}
	if _, err := pr.Read(make([]byte, 4)); !errIsS3(err, errInvalidPart) {
		t.Fatalf("missing part: %v", err)
	}
}

func BenchmarkUploadPart(b *testing.B) {
	h := newHarness(b, nil)
	st, body, _ := h.do("POST", "/photos/bench", url.Values{"uploads": {""}}, nil, nil, signOpts{})
	var r InitiateMultipartUploadResult
	if st != 200 || xml.Unmarshal(body, &r) != nil {
		b.Fatal("create")
	}
	data := make([]byte, 4096)
	for b.Loop() {
		h.do("PUT", "/photos/bench", url.Values{"partNumber": {"1"}, "uploadId": {r.UploadID}}, data, nil, signOpts{})
	}
}
