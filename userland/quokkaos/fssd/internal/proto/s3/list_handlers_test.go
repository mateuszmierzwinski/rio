package s3

import (
	"encoding/xml"
	"net/url"
	"strings"
	"testing"
)

// seedListing writes a small tree into photos.
func seedListing(h *harness) {
	for _, k := range []string{"a.txt", "a/b.txt", "a/c/d.txt", "a0.txt", "b/x.txt", "b/y.txt", "c.txt", "sp ace/z.txt"} {
		h.writeFile("photos", k, k)
	}
}

func listV2(t *testing.T, h *harness, q url.Values) ListBucketResultV2 {
	t.Helper()
	q.Set("list-type", "2")
	st, body, _ := h.do("GET", "/photos", q, nil, nil, signOpts{})
	mustStatus(t, "list v2", st, body, 200, "")
	var r ListBucketResultV2
	if err := xml.Unmarshal(body, &r); err != nil {
		t.Fatal(err)
	}
	return r
}

func keysOf(r listBucketBase) []string {
	var out []string
	for _, c := range r.Contents {
		out = append(out, c.Key)
	}
	for _, p := range r.CommonPrefixes {
		out = append(out, p.Prefix+"(p)")
	}
	return out
}

func TestListV2Flat(t *testing.T) {
	h := newHarness(t, nil)
	seedListing(h)
	r := listV2(t, h, url.Values{})
	want := "a.txt,a/b.txt,a/c/d.txt,a0.txt,b/x.txt,b/y.txt,c.txt,sp ace/z.txt"
	if got := strings.Join(keysOf(r.listBucketBase), ","); got != want || r.KeyCount != 8 || r.IsTruncated {
		t.Fatalf("flat list %s (%d, %v)", got, r.KeyCount, r.IsTruncated)
	}
}

func TestListV2Delimiter(t *testing.T) {
	h := newHarness(t, nil)
	seedListing(h)
	r := listV2(t, h, url.Values{"delimiter": {"/"}})
	if got := strings.Join(keysOf(r.listBucketBase), ","); got != "a.txt,a0.txt,c.txt,a/(p),b/(p),sp ace/(p)" {
		t.Fatalf("delimited %s", got)
	}
	r = listV2(t, h, url.Values{"delimiter": {"/"}, "prefix": {"a/"}})
	if got := strings.Join(keysOf(r.listBucketBase), ","); got != "a/b.txt,a/c/(p)" {
		t.Fatalf("under a/ %s", got)
	}
	r = listV2(t, h, url.Values{"prefix": {"b/x"}})
	if got := strings.Join(keysOf(r.listBucketBase), ","); got != "b/x.txt" {
		t.Fatalf("prefix b/x %s", got)
	}
}

func TestListV2Pagination(t *testing.T) {
	h := newHarness(t, nil)
	seedListing(h)
	var all []string
	q := url.Values{"max-keys": {"3"}}
	for page := 0; page < 10; page++ {
		r := listV2(t, h, q)
		all = append(all, keysOf(r.listBucketBase)...)
		if !r.IsTruncated {
			break
		}
		q = url.Values{"max-keys": {"3"}, "continuation-token": {r.NextContinuationToken}}
	}
	if got := strings.Join(all, ","); got != "a.txt,a/b.txt,a/c/d.txt,a0.txt,b/x.txt,b/y.txt,c.txt,sp ace/z.txt" {
		t.Fatalf("paged %s", got)
	}
}

func TestListV2DelimitedPagination(t *testing.T) {
	h := newHarness(t, nil)
	seedListing(h)
	var all []string
	q := url.Values{"max-keys": {"2"}, "delimiter": {"/"}}
	for page := 0; page < 10; page++ {
		r := listV2(t, h, q)
		all = append(all, keysOf(r.listBucketBase)...)
		if !r.IsTruncated {
			break
		}
		q = url.Values{"max-keys": {"2"}, "delimiter": {"/"}, "continuation-token": {r.NextContinuationToken}}
	}
	if got := strings.Join(all, ","); got != "a.txt,a/(p),a0.txt,b/(p),c.txt,sp ace/(p)" {
		t.Fatalf("paged delimited %s", got)
	}
}

func TestListV2StartAfterAndEncoding(t *testing.T) {
	h := newHarness(t, nil)
	seedListing(h)
	r := listV2(t, h, url.Values{"start-after": {"b/x.txt"}, "encoding-type": {"url"}})
	if got := strings.Join(keysOf(r.listBucketBase), ","); got != "b/y.txt,c.txt,sp%20ace/z.txt" || r.EncodingType != "url" {
		t.Fatalf("start-after %s", got)
	}
	st, body, _ := h.do("GET", "/photos", url.Values{"list-type": {"2"}, "encoding-type": {"xml"}}, nil, nil, signOpts{})
	mustStatus(t, "bad encoding", st, body, 400, "InvalidArgument")
	st, body, _ = h.do("GET", "/photos", url.Values{"list-type": {"2"}, "continuation-token": {"%%%"}}, nil, nil, signOpts{})
	mustStatus(t, "bad token", st, body, 400, "InvalidArgument")
	st, body, _ = h.do("GET", "/photos", url.Values{"list-type": {"2"}, "max-keys": {"-1"}}, nil, nil, signOpts{})
	mustStatus(t, "bad max-keys", st, body, 400, "InvalidArgument")
}

func TestListV1Marker(t *testing.T) {
	h := newHarness(t, nil)
	seedListing(h)
	st, body, _ := h.do("GET", "/photos", url.Values{"marker": {"a0.txt"}, "max-keys": {"2"}}, nil, nil, signOpts{})
	mustStatus(t, "list v1", st, body, 200, "")
	var r ListBucketResultV1
	if err := xml.Unmarshal(body, &r); err != nil {
		t.Fatal(err)
	}
	if got := strings.Join(keysOf(r.listBucketBase), ","); got != "b/x.txt,b/y.txt" || !r.IsTruncated || r.NextMarker != "b/y.txt" {
		t.Fatalf("v1 %s %v %q", got, r.IsTruncated, r.NextMarker)
	}
}

func TestListMaxKeysCapped(t *testing.T) {
	h := newHarness(t, nil)
	seedListing(h)
	r := listV2(t, h, url.Values{"max-keys": {"5000"}})
	if r.MaxKeys != 1000 {
		t.Fatalf("max-keys %d", r.MaxKeys)
	}
}

func BenchmarkListObjectsV2(b *testing.B) {
	h := newHarness(b, nil)
	for i := range 200 {
		h.writeFile("photos", "d/"+strings.Repeat("k", 1+i%7)+string(rune('a'+i%26)), "x")
	}
	for b.Loop() {
		h.do("GET", "/photos", url.Values{"list-type": {"2"}, "delimiter": {"/"}}, nil, nil, signOpts{})
	}
}
