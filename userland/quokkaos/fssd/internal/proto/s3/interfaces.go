// Package s3 is fssd's S3-compatible object server: our own implementation
// of the MinIO-style subset of the S3 REST API over net/http, with AWS
// Signature Version 4 (header, presigned query and aws-chunked streaming).
//
// Buckets are the shares a caller may use over S3; an object key is a path
// inside the share's Tree ("a/b/c.jpg") and directories are implicit — they
// appear as CommonPrefixes in a "/"-delimited listing. Buckets are made and
// removed in the panel, never over S3: CreateBucket and DeleteBucket answer
// AccessDenied. There is no anonymous access.
package s3

import (
	"context"
	"hash"
	"net"
	"net/http"
	"net/url"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Server serves S3 on a listener until ctx ends (the protocol contract).
type Server interface {
	// Serve answers requests on ln until ctx ends, then closes ln and every
	// connection it accepted and returns nil; any other end is its error.
	Serve(ctx context.Context, ln net.Listener) error
}

// opHandler serves one S3 operation for a verified request (Rule 6: the
// router's associative map holds one named struct per operation).
type opHandler interface {
	serve(c *call) error
}

// bucketOpener is a bucket as the caller may use it: the share's Tree, or
// NoSuchBucket, or AccessDenied when write access was asked for and the
// share is read-only for this caller.
type bucketOpener interface {
	open(ctx context.Context, who auth.Principal, bucket string, write bool) (fsys.Tree, error)
	list(ctx context.Context, who auth.Principal) ([]shares.View, error)
}

// etagStore remembers the MD5 ETags of objects fssd itself wrote, so a GET
// answers the ETag the PUT did; an object it did not write (or that changed
// since) gets a stable ETag derived from its size and modification time.
type etagStore interface {
	get(bucket, key string, info fsys.Info) string
	put(bucket, key string, info fsys.Info, etag string)
	forget(bucket, key string)
}

// uploadRegistry keeps multipart uploads: their binding to a bucket, key and
// user, and their parts, staged in the bucket's reserved area so an upload
// survives a restart.
type uploadRegistry interface {
	// create starts an upload and answers its unguessable id.
	create(tree fsys.Tree, meta uploadMeta) (string, error)
	// meta answers an upload's binding when it matches want's bucket, key
	// and owner; NoSuchUpload otherwise (someone else's id included).
	meta(tree fsys.Tree, id string, want uploadMeta) (uploadMeta, error)
	// addPart records a part whose bytes are staged under rec.Stage.
	addPart(tree fsys.Tree, id string, rec partRecord) error
	// parts answers the newest record of every part, by number.
	parts(tree fsys.Tree, id string) (map[int]partRecord, error)
	// claim marks an upload as completing, so no part is added meanwhile;
	// release undoes it when completing failed.
	claim(id string) error
	release(id string)
	// finish discards every staged file of the upload and forgets it.
	finish(tree fsys.Tree, id string) error
	// list is the caller's uploads in progress in one bucket.
	list(bucket, owner string) []uploadListing
}

// requestVerifier checks a request's signature: who signed it, and how its
// body is protected.
type requestVerifier interface {
	authenticate(ctx context.Context, r *http.Request, q url.Values) (auth.Principal, payloadSpec, error)
}

// operationRouter picks the operation a request names.
type operationRouter interface {
	handler(method, bucket, key string, q url.Values, h http.Header) (opHandler, error)
}

// checksumKind makes the hash of one x-amz-checksum-* algorithm.
type checksumKind interface {
	newHash() hash.Hash
}
