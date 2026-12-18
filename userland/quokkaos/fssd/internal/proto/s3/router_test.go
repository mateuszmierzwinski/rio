package s3

import (
	"net/http"
	"net/url"
	"testing"
)

func TestClassify(t *testing.T) {
	copyHdr := http.Header{"X-Amz-Copy-Source": {"b/k"}}
	cases := []struct {
		method, bucket, key, query string
		h                          http.Header
		want                       string
	}{
		{"GET", "", "", "", nil, opListBuckets},
		{"GET", "b", "", "", nil, opListV1},
		{"GET", "b", "", "list-type=2", nil, opListV2},
		{"GET", "b", "", "location", nil, opBucketLocation},
		{"GET", "b", "", "uploads", nil, opListUploads},
		{"GET", "b", "", "versioning", nil, opBucketVersions},
		{"HEAD", "b", "", "", nil, opHeadBucket},
		{"PUT", "b", "", "", nil, opBucketAdmin},
		{"DELETE", "b", "", "", nil, opBucketAdmin},
		{"POST", "b", "", "delete", nil, opDeleteObjects},
		{"POST", "b", "", "", nil, opPostObject},
		{"GET", "b", "k", "", nil, opGetObject},
		{"GET", "b", "k", "versionId=null", nil, opGetObject},
		{"GET", "b", "k", "uploadId=x", nil, opListParts},
		{"HEAD", "b", "k", "", nil, opHeadObject},
		{"PUT", "b", "k", "", nil, opPutObject},
		{"PUT", "b", "k", "", copyHdr, opCopyObject},
		{"PUT", "b", "k", "partNumber=1&uploadId=x", nil, opUploadPart},
		{"PUT", "b", "k", "partNumber=1&uploadId=x", copyHdr, opUploadPartCopy},
		{"POST", "b", "k", "uploads", nil, opCreateUpload},
		{"POST", "b", "k", "uploadId=x", nil, opCompleteUpload},
		{"DELETE", "b", "k", "", nil, opDeleteObject},
		{"DELETE", "b", "k", "uploadId=x", nil, opAbortUpload},
	}
	for _, c := range cases {
		q, _ := url.ParseQuery(c.query)
		got, err := classify(c.method, c.bucket, c.key, q, c.h)
		if err != nil || got != c.want {
			t.Errorf("%s /%s/%s?%s = %q %v; want %q", c.method, c.bucket, c.key, c.query, got, err, c.want)
		}
	}
}

func TestClassifyRefuses(t *testing.T) {
	cases := []struct {
		method, bucket, key, query string
		want                       *s3Error
	}{
		{"PUT", "", "", "", errMethodNotAllowed},
		{"PATCH", "b", "", "", errMethodNotAllowed},
		{"PATCH", "b", "k", "", errMethodNotAllowed},
		{"POST", "b", "k", "", errMethodNotAllowed},
		{"GET", "b", "", "acl", errNotImplemented},
		{"PUT", "b", "", "policy", errNotImplemented},
		{"GET", "b", "", "list-type=3", errInvalidArgument},
		{"PUT", "b", "k", "tagging", errNotImplemented},
		{"GET", "b", "k", "versionId=3", errNotImplemented},
		{"GET", "b", "k", "partNumber=1", errNotImplemented},
		{"POST", "b", "k", "select", errNotImplemented},
	}
	for _, c := range cases {
		q, _ := url.ParseQuery(c.query)
		if _, err := classify(c.method, c.bucket, c.key, q, http.Header{}); !errIsS3(err, c.want) {
			t.Errorf("%s /%s/%s?%s: %v; want %s", c.method, c.bucket, c.key, c.query, err, c.want.Code)
		}
	}
}

func TestRoutesCoverEveryOperation(t *testing.T) {
	rt := newRoutes(&env{}).(*routes)
	if len(rt.ops) != 21 {
		t.Fatalf("%d operations routed", len(rt.ops))
	}
	for op, h := range rt.ops {
		if h == nil {
			t.Errorf("%s has no handler", op)
		}
	}
}

func BenchmarkClassify(b *testing.B) {
	q := url.Values{"partNumber": {"1"}, "uploadId": {"x"}}
	h := http.Header{}
	for b.Loop() {
		_, _ = classify("PUT", "b", "k", q, h)
	}
}
