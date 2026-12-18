package s3

import (
	"net/http"
	"net/url"
)

// The operations, as the router's map names them.
const (
	opListBuckets    = "ListBuckets"
	opHeadBucket     = "HeadBucket"
	opBucketLocation = "GetBucketLocation"
	opBucketVersions = "GetBucketVersioning"
	opBucketAdmin    = "CreateOrDeleteBucket"
	opPostObject     = "PostObject"
	opListV1         = "ListObjects"
	opListV2         = "ListObjectsV2"
	opListUploads    = "ListMultipartUploads"
	opDeleteObjects  = "DeleteObjects"
	opGetObject      = "GetObject"
	opHeadObject     = "HeadObject"
	opPutObject      = "PutObject"
	opCopyObject     = "CopyObject"
	opDeleteObject   = "DeleteObject"
	opCreateUpload   = "CreateMultipartUpload"
	opUploadPart     = "UploadPart"
	opUploadPartCopy = "UploadPartCopy"
	opListParts      = "ListParts"
	opCompleteUpload = "CompleteMultipartUpload"
	opAbortUpload    = "AbortMultipartUpload"
)

// unsupportedSubresources are S3 features fssd does not have: a request
// naming one answers NotImplemented instead of being mistaken for a plain
// GET or PUT of the object (a "PUT ?acl" must not overwrite the file).
var unsupportedSubresources = []string{
	"acl", "policy", "policyStatus", "tagging", "lifecycle", "cors", "encryption",
	"replication", "website", "logging", "notification", "object-lock", "retention",
	"legal-hold", "versions", "torrent", "restore", "select", "accelerate",
	"requestPayment", "analytics", "inventory", "metrics", "ownershipControls",
	"publicAccessBlock", "intelligent-tiering", "attributes", "renameObject",
}

// routes is the associative map from operation to handler (Rule 6).
type routes struct {
	ops map[string]opHandler
}

// newRoutes builds the map once, in the constructor (Rule 6.1).
func newRoutes(e *env) operationRouter {
	return &routes{ops: map[string]opHandler{
		opListBuckets:    &listBucketsHandler{e: e},
		opHeadBucket:     &headBucketHandler{e: e},
		opBucketLocation: &bucketLocationHandler{e: e},
		opBucketVersions: &bucketVersioningHandler{e: e},
		opBucketAdmin:    &bucketAdminHandler{},
		opPostObject:     &postObjectHandler{},
		opListV1:         &listV1Handler{e: e},
		opListV2:         &listV2Handler{e: e},
		opListUploads:    &listUploadsHandler{e: e},
		opDeleteObjects:  &deleteObjectsHandler{e: e},
		opGetObject:      &getObjectHandler{e: e},
		opHeadObject:     &getObjectHandler{e: e, head: true},
		opPutObject:      &putObjectHandler{e: e},
		opCopyObject:     &copyObjectHandler{e: e},
		opDeleteObject:   &deleteObjectHandler{e: e},
		opCreateUpload:   &createUploadHandler{e: e},
		opUploadPart:     &uploadPartHandler{e: e},
		opUploadPartCopy: &uploadPartHandler{e: e, copy: true},
		opListParts:      &listPartsHandler{e: e},
		opCompleteUpload: &completeUploadHandler{e: e},
		opAbortUpload:    &abortUploadHandler{e: e},
	}}
}

// handler is the operation a request names, or the error that it names
// none fssd serves.
func (rt *routes) handler(method, bucket, key string, q url.Values, h http.Header) (opHandler, error) {
	op, err := classify(method, bucket, key, q, h)
	if err != nil {
		return nil, err
	}
	return rt.ops[op], nil
}

// classify names the operation of a request by its method, whether it
// names a bucket and a key, and its subresources.
func classify(method, bucket, key string, q url.Values, h http.Header) (string, error) {
	switch {
	case bucket == "":
		if method == http.MethodGet {
			return opListBuckets, nil
		}
		return "", errMethodNotAllowed
	case key == "":
		return classifyBucket(method, q)
	default:
		return classifyObject(method, q, h)
	}
}

// classifyBucket names a bucket-level operation.
func classifyBucket(method string, q url.Values) (string, error) {
	switch method {
	case http.MethodGet:
		return classifyBucketGet(q)
	case http.MethodHead:
		return opHeadBucket, nil
	case http.MethodPut, http.MethodDelete:
		if hasUnsupported(q) {
			return "", errNotImplemented
		}
		return opBucketAdmin, nil
	case http.MethodPost:
		if q.Has("delete") {
			return opDeleteObjects, nil
		}
		return opPostObject, nil
	}
	return "", errMethodNotAllowed
}

// classifyBucketGet names a GET on a bucket.
func classifyBucketGet(q url.Values) (string, error) {
	switch {
	case q.Has("location"):
		return opBucketLocation, nil
	case q.Has("uploads"):
		return opListUploads, nil
	case q.Has("versioning"):
		return opBucketVersions, nil
	case hasUnsupported(q):
		return "", errNotImplemented
	case q.Get("list-type") == "2":
		return opListV2, nil
	case q.Has("list-type"):
		return "", errInvalidArgument
	}
	return opListV1, nil
}

// classifyObject names an object-level operation.
func classifyObject(method string, q url.Values, h http.Header) (string, error) {
	if hasUnsupported(q) || (q.Has("versionId") && q.Get("versionId") != "null") {
		return "", errNotImplemented
	}
	switch method {
	case http.MethodGet:
		return classifyObjectGet(q)
	case http.MethodHead:
		return opHeadObject, nil
	case http.MethodPut:
		return classifyObjectPut(q, h), nil
	case http.MethodPost:
		return classifyObjectPost(q)
	case http.MethodDelete:
		if q.Has("uploadId") {
			return opAbortUpload, nil
		}
		return opDeleteObject, nil
	}
	return "", errMethodNotAllowed
}

// classifyObjectGet names a GET on an object.
func classifyObjectGet(q url.Values) (string, error) {
	if q.Has("uploadId") {
		return opListParts, nil
	}
	if q.Has("partNumber") {
		return "", errNotImplemented
	}
	return opGetObject, nil
}

// classifyObjectPut names a PUT on an object: a part (copied or sent), a
// copy, or a plain upload.
func classifyObjectPut(q url.Values, h http.Header) string {
	isCopy := h.Get("X-Amz-Copy-Source") != ""
	isPart := q.Has("partNumber") || q.Has("uploadId")
	switch {
	case isPart && isCopy:
		return opUploadPartCopy
	case isPart:
		return opUploadPart
	case isCopy:
		return opCopyObject
	}
	return opPutObject
}

// classifyObjectPost names a POST on an object.
func classifyObjectPost(q url.Values) (string, error) {
	if q.Has("uploads") {
		return opCreateUpload, nil
	}
	if q.Has("uploadId") {
		return opCompleteUpload, nil
	}
	return "", errMethodNotAllowed
}

// hasUnsupported reports whether a query names an unsupported subresource.
func hasUnsupported(q url.Values) bool {
	for _, s := range unsupportedSubresources {
		if q.Has(s) {
			return true
		}
	}
	return false
}
