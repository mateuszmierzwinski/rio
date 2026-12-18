package s3

import (
	"crypto/md5" //nolint:gosec // S3 ETag
	"encoding/base64"
	"encoding/hex"
	"net/http"
	"strings"
	"testing"
	"time"
)

func md5Hex(s string) string {
	sum := md5.Sum([]byte(s)) //nolint:gosec // S3 ETag
	return hex.EncodeToString(sum[:])
}

func md5B64(s string) string {
	sum := md5.Sum([]byte(s)) //nolint:gosec // Content-MD5
	return base64.StdEncoding.EncodeToString(sum[:])
}

func TestPutGetHeadDelete(t *testing.T) {
	h := newHarness(t, nil)
	st, body, hdr := h.do("PUT", "/photos/2026/a b+c.txt", nil, []byte("hello world"), nil, signOpts{})
	mustStatus(t, "put", st, body, 200, "")
	if hdr.Get("ETag") != `"`+md5Hex("hello world")+`"` {
		t.Fatalf("put ETag %s", hdr.Get("ETag"))
	}
	if got, ok := h.file("photos", "2026/a b+c.txt"); !ok || got != "hello world" {
		t.Fatalf("on disk %q %v", got, ok)
	}
	st, body, hdr = h.do("GET", "/photos/2026/a b+c.txt", nil, nil, nil, signOpts{})
	if st != 200 || string(body) != "hello world" || hdr.Get("ETag") != `"`+md5Hex("hello world")+`"` {
		t.Fatalf("get %d %q %s", st, body, hdr.Get("ETag"))
	}
	if hdr.Get("Content-Type") != "text/plain; charset=utf-8" || hdr.Get("Accept-Ranges") != "bytes" {
		t.Fatalf("headers %v", hdr)
	}
	st, body, hdr = h.do("HEAD", "/photos/2026/a b+c.txt", nil, nil, nil, signOpts{})
	if st != 200 || len(body) != 0 || hdr.Get("Content-Length") != "11" {
		t.Fatalf("head %d %q %v", st, body, hdr)
	}
	st, body, _ = h.do("DELETE", "/photos/2026/a b+c.txt", nil, nil, nil, signOpts{})
	mustStatus(t, "delete", st, body, 204, "")
	if _, ok := h.file("photos", "2026"); ok {
		t.Fatal("the emptied folder should be gone, as on S3")
	}
	st, body, _ = h.do("GET", "/photos/2026/a b+c.txt", nil, nil, nil, signOpts{})
	mustStatus(t, "get deleted", st, body, 404, "NoSuchKey")
	st, body, _ = h.do("DELETE", "/photos/never", nil, nil, nil, signOpts{})
	mustStatus(t, "delete missing", st, body, 204, "")
}

func TestHeadMissingHasNoBody(t *testing.T) {
	h := newHarness(t, nil)
	st, body, _ := h.do("HEAD", "/photos/none", nil, nil, nil, signOpts{})
	if st != 404 || len(body) != 0 {
		t.Fatalf("head missing %d %q", st, body)
	}
}

func TestRanges(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "r.bin", "0123456789")
	cases := []struct {
		rng, want, cr string
		status        int
	}{
		{"bytes=2-4", "234", "bytes 2-4/10", 206},
		{"bytes=7-", "789", "bytes 7-9/10", 206},
		{"bytes=-3", "789", "bytes 7-9/10", 206},
		{"bytes=5-999", "56789", "bytes 5-9/10", 206},
		{"bytes=-100", "0123456789", "bytes 0-9/10", 206},
		{"bytes=0-1,4-5", "0123456789", "", 200},
		{"bits=0-1", "0123456789", "", 200},
		{"bytes=9-2", "0123456789", "", 200},
	}
	for _, c := range cases {
		st, body, hdr := h.do("GET", "/photos/r.bin", nil, nil, http.Header{"Range": {c.rng}}, signOpts{extra: []string{"range"}})
		if st != c.status || string(body) != c.want || hdr.Get("Content-Range") != c.cr {
			t.Errorf("%s: %d %q %q", c.rng, st, body, hdr.Get("Content-Range"))
		}
	}
	st, body, hdr := h.do("GET", "/photos/r.bin", nil, nil, http.Header{"Range": {"bytes=10-"}}, signOpts{})
	mustStatus(t, "past end", st, body, 416, "InvalidRange")
	if hdr.Get("Content-Range") != "bytes */10" {
		t.Fatalf("416 Content-Range %q", hdr.Get("Content-Range"))
	}
}

func TestConditionalGet(t *testing.T) {
	h := newHarness(t, nil)
	_, _, hdr := h.do("PUT", "/photos/c.txt", nil, []byte("v1"), nil, signOpts{})
	etag := hdr.Get("ETag")
	future := time.Now().Add(time.Hour).UTC().Format(http.TimeFormat)
	past := time.Now().Add(-time.Hour).UTC().Format(http.TimeFormat)
	cases := []struct {
		name, value string
		want        int
	}{
		{"If-Match", etag, 200}, {"If-Match", `"nope"`, 412}, {"If-Match", "*", 200},
		{"If-None-Match", etag, 304}, {"If-None-Match", `"nope"`, 200},
		{"If-Modified-Since", future, 304}, {"If-Modified-Since", past, 200},
		{"If-Unmodified-Since", past, 412}, {"If-Unmodified-Since", future, 200},
	}
	for _, c := range cases {
		st, body, _ := h.do("GET", "/photos/c.txt", nil, nil, http.Header{c.name: {c.value}}, signOpts{})
		if st != c.want {
			t.Errorf("%s: %s → %d %s", c.name, c.value, st, body)
		}
	}
}

func TestForeignFileGetsStableETag(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "ftp.txt", "from ftp")
	_, _, h1 := h.do("HEAD", "/photos/ftp.txt", nil, nil, nil, signOpts{})
	_, _, h2 := h.do("HEAD", "/photos/ftp.txt", nil, nil, nil, signOpts{})
	if e := h1.Get("ETag"); e == "" || e != h2.Get("ETag") || !strings.HasSuffix(e, `-1"`) {
		t.Fatalf("stable ETag %q %q", e, h2.Get("ETag"))
	}
}

func TestFolderMarker(t *testing.T) {
	h := newHarness(t, nil)
	st, body, hdr := h.do("PUT", "/photos/empty/", nil, nil, nil, signOpts{})
	mustStatus(t, "put folder", st, body, 200, "")
	if hdr.Get("ETag") != `"d41d8cd98f00b204e9800998ecf8427e"` {
		t.Fatalf("folder ETag %s", hdr.Get("ETag"))
	}
	st, body, _ = h.do("HEAD", "/photos/empty/", nil, nil, nil, signOpts{})
	mustStatus(t, "head folder", st, body, 200, "")
	st, body, _ = h.do("GET", "/photos/empty", nil, nil, nil, signOpts{})
	mustStatus(t, "folder as file", st, body, 404, "NoSuchKey")
	st, body, _ = h.do("PUT", "/photos/full/", nil, []byte("x"), nil, signOpts{})
	mustStatus(t, "folder with body", st, body, 400, "InvalidArgument")
	st, body, _ = h.do("DELETE", "/photos/empty/", nil, nil, nil, signOpts{})
	mustStatus(t, "delete folder", st, body, 204, "")
	if _, ok := h.file("photos", "empty"); ok {
		t.Fatal("folder not removed")
	}
}

func TestPutContentMD5(t *testing.T) {
	h := newHarness(t, nil)
	st, body, _ := h.do("PUT", "/photos/m.txt", nil, []byte("data"), http.Header{"Content-Md5": {md5B64("data")}}, signOpts{})
	mustStatus(t, "good md5", st, body, 200, "")
	st, body, _ = h.do("PUT", "/photos/m2.txt", nil, []byte("data"), http.Header{"Content-Md5": {md5B64("other")}}, signOpts{})
	mustStatus(t, "bad md5", st, body, 400, "BadDigest")
	if _, ok := h.file("photos", "m2.txt"); ok {
		t.Fatal("object committed despite a bad Content-MD5")
	}
	st, body, _ = h.do("PUT", "/photos/m3.txt", nil, []byte("data"), http.Header{"Content-Md5": {"!!"}}, signOpts{})
	mustStatus(t, "invalid md5", st, body, 400, "InvalidDigest")
}

func TestPutChecksumHeader(t *testing.T) {
	h := newHarness(t, nil)
	// CRC32 of "hello" is 0x3610a686.
	st, body, _ := h.do("PUT", "/photos/k.txt", nil, []byte("hello"), http.Header{"X-Amz-Checksum-Crc32": {"NhCmhg=="}}, signOpts{})
	mustStatus(t, "good crc32", st, body, 200, "")
	st, body, _ = h.do("PUT", "/photos/k2.txt", nil, []byte("hellO"), http.Header{"X-Amz-Checksum-Crc32": {"NhCmhg=="}}, signOpts{})
	mustStatus(t, "bad crc32", st, body, 400, "BadDigest")
	if _, ok := h.file("photos", "k2.txt"); ok {
		t.Fatal("committed despite a bad checksum")
	}
}

func TestPutOverDirectoryAndUnderFile(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "d/x", "1")
	st, body, _ := h.do("PUT", "/photos/d", nil, []byte("2"), nil, signOpts{})
	mustStatus(t, "over dir", st, body, 409, "XMinioObjectExistsAsDirectory")
	st, body, _ = h.do("PUT", "/photos/d/x/y", nil, []byte("3"), nil, signOpts{})
	mustStatus(t, "under file", st, body, 400, "XMinioParentIsObject")
}

func TestPutTooLarge(t *testing.T) {
	h := newHarness(t, func(c *Config) { c.MaxObjectSize = 8 })
	st, body, _ := h.do("PUT", "/photos/big", nil, []byte("123456789"), nil, signOpts{})
	mustStatus(t, "too large", st, body, 400, "EntityTooLarge")
	st, body, _ = h.do("PUT", "/photos/big", nil, []byte("12345678"), nil, signOpts{})
	mustStatus(t, "at limit", st, body, 200, "")
}

func TestUnsupportedSubresource(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "t.txt", "keep")
	st, body, _ := h.do("PUT", "/photos/t.txt", map[string][]string{"acl": {""}}, []byte("x"), nil, signOpts{})
	mustStatus(t, "put acl", st, body, 501, "NotImplemented")
	if got, _ := h.file("photos", "t.txt"); got != "keep" {
		t.Fatal("PUT ?acl overwrote the object")
	}
}

func BenchmarkGetObject(b *testing.B) {
	h := newHarness(b, nil)
	h.writeFile("photos", "b.bin", strings.Repeat("x", 4096))
	for b.Loop() {
		h.do("GET", "/photos/b.bin", nil, nil, nil, signOpts{})
	}
}
