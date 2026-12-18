package s3

import (
	"context"
	"errors"
	"net/http"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// shareBuckets is buckets as the shares the caller may use over S3. Every
// call asks the Directory again, so a permission changed in the panel
// applies to the next request — and a copy's source bucket is checked for
// the caller exactly as the destination is.
type shareBuckets struct {
	dir shares.Directory
}

// open is one bucket's Tree, write access checked when asked for.
func (b *shareBuckets) open(ctx context.Context, who auth.Principal, bucket string, write bool) (fsys.Tree, error) {
	t, err := b.dir.Open(ctx, who, shares.S3, bucket)
	if errors.Is(err, shares.ErrNoShare) {
		return nil, errNoSuchBucket
	}
	if err != nil {
		return nil, errInternal
	}
	if t.Perm() < fsys.PermRead || (write && !fsys.CanWrite(t.Perm())) {
		return nil, errAccessDenied
	}
	return t, nil
}

// list is the buckets the caller may use.
func (b *shareBuckets) list(ctx context.Context, who auth.Principal) ([]shares.View, error) {
	v, err := b.dir.Shares(ctx, who, shares.S3)
	if err != nil {
		return nil, errInternal
	}
	return v, nil
}

// listBucketsHandler is ListBuckets (GET /).
type listBucketsHandler struct{ e *env }

func (h *listBucketsHandler) serve(c *call) error {
	views, err := h.e.buckets.list(c.ctx, c.who)
	if err != nil {
		return err
	}
	out := ListAllMyBucketsResult{s3Doc: s3Doc{Xmlns: s3Namespace}, Owner: ownerOf(c.who.User)}
	out.Buckets = make([]BucketEntry, 0, len(views))
	for _, v := range views {
		out.Buckets = append(out.Buckets, BucketEntry{Name: v.Name, CreationDate: isoTime(h.created(c, v.Name))})
	}
	return writeXML(c, http.StatusOK, out)
}

// created is a bucket's "creation date": its directory's modification
// time (shares carry no creation date of their own), or the epoch.
func (h *listBucketsHandler) created(c *call, name string) time.Time {
	t, err := h.e.buckets.open(c.ctx, c.who, name, false)
	if err != nil {
		return time.Unix(0, 0)
	}
	info, err := t.Stat("")
	if err != nil {
		return time.Unix(0, 0)
	}
	return info.ModTime
}

// headBucketHandler is HeadBucket.
type headBucketHandler struct{ e *env }

func (h *headBucketHandler) serve(c *call) error {
	if _, err := h.e.buckets.open(c.ctx, c.who, c.bucket, false); err != nil {
		return err
	}
	c.w.Header().Set("X-Amz-Bucket-Region", h.e.cfg.Region)
	writeEmpty(c, http.StatusOK)
	return nil
}

// bucketLocationHandler is GetBucketLocation: empty for us-east-1, as S3.
type bucketLocationHandler struct{ e *env }

func (h *bucketLocationHandler) serve(c *call) error {
	if _, err := h.e.buckets.open(c.ctx, c.who, c.bucket, false); err != nil {
		return err
	}
	region := h.e.cfg.Region
	if region == defaultRegion {
		region = ""
	}
	return writeXML(c, http.StatusOK, LocationConstraint{s3Doc: s3Doc{Xmlns: s3Namespace}, Region: region})
}

// bucketVersioningHandler is GetBucketVersioning: never enabled.
type bucketVersioningHandler struct{ e *env }

func (h *bucketVersioningHandler) serve(c *call) error {
	if _, err := h.e.buckets.open(c.ctx, c.who, c.bucket, false); err != nil {
		return err
	}
	return writeXML(c, http.StatusOK, VersioningConfiguration{s3Doc: s3Doc{Xmlns: s3Namespace}})
}

// bucketAdminHandler is CreateBucket and DeleteBucket: buckets are shares,
// made and removed in the panel only.
type bucketAdminHandler struct{}

func (h *bucketAdminHandler) serve(*call) error { return errBucketsInPanel }

// postObjectHandler is a browser POST upload (POST policy): refused, so the
// MinIO CVE-2023-28434 class of policy-bypassed writes cannot arise.
type postObjectHandler struct{}

func (h *postObjectHandler) serve(*call) error { return errPostObject }
