package s3

import (
	"encoding/xml"
	"net/url"
	"testing"
)

func TestListBuckets(t *testing.T) {
	h := newHarness(t, nil)
	st, body, _ := h.do("GET", "/", nil, nil, nil, signOpts{})
	mustStatus(t, "list buckets", st, body, 200, "")
	var r ListAllMyBucketsResult
	if err := xml.Unmarshal(body, &r); err != nil {
		t.Fatal(err)
	}
	if len(r.Buckets) != 2 || r.Buckets[0].Name != "docs" || r.Buckets[1].Name != "photos" || r.Owner.ID != "alice" {
		t.Fatalf("buckets %+v", r)
	}
}

func TestHeadBucketAndLocation(t *testing.T) {
	h := newHarness(t, nil)
	st, body, hdr := h.do("HEAD", "/photos", nil, nil, nil, signOpts{})
	if st != 200 || hdr.Get("X-Amz-Bucket-Region") != "us-east-1" {
		t.Fatalf("head bucket %d %s", st, body)
	}
	st, _, _ = h.do("HEAD", "/bobs", nil, nil, nil, signOpts{})
	if st != 404 {
		t.Fatalf("head another user's bucket %d", st)
	}
	st, body, _ = h.do("GET", "/photos", url.Values{"location": {""}}, nil, nil, signOpts{})
	var loc LocationConstraint
	if st != 200 || xml.Unmarshal(body, &loc) != nil || loc.Region != "" {
		t.Fatalf("location %d %s", st, body)
	}
	st, body, _ = h.do("GET", "/photos", url.Values{"versioning": {""}}, nil, nil, signOpts{})
	mustStatus(t, "versioning", st, body, 200, "")
}

func TestBucketsAreMadeInThePanel(t *testing.T) {
	h := newHarness(t, nil)
	st, body, _ := h.do("PUT", "/newbucket", nil, nil, nil, signOpts{})
	mustStatus(t, "create bucket", st, body, 403, "AccessDenied")
	st, body, _ = h.do("DELETE", "/photos", nil, nil, nil, signOpts{})
	mustStatus(t, "delete bucket", st, body, 403, "AccessDenied")
	st, body, _ = h.do("GET", "/nosuch", nil, nil, nil, signOpts{})
	mustStatus(t, "list missing bucket", st, body, 404, "NoSuchBucket")
}

func TestCreatedFallsBackToEpoch(t *testing.T) {
	e := &env{buckets: &shareBuckets{dir: &fakeDirectory{}}}
	got := (&listBucketsHandler{e: e}).created(&call{}, "gone")
	if got.Unix() != 0 {
		t.Fatalf("created %v", got)
	}
}
