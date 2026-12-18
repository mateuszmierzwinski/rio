package s3

import (
	"errors"
	"net/http"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// s3Error is an S3 error answer: its code, HTTP status and a message that
// never carries a host path, an OS error or anything secret.
type s3Error struct {
	Code    string
	Status  int
	Message string
}

func (e *s3Error) Error() string { return e.Code + ": " + e.Message }

// newS3Error is a named S3 error (only for the table below).
func newS3Error(code string, status int, msg string) *s3Error {
	return &s3Error{Code: code, Status: status, Message: msg}
}

// The S3 errors fssd answers with.
var (
	errAccessDenied        = newS3Error("AccessDenied", http.StatusForbidden, "Access Denied.")
	errBucketsInPanel      = newS3Error("AccessDenied", http.StatusForbidden, "Buckets are shares; they are created and removed in the fssd panel.")
	errSignatureMismatch   = newS3Error("SignatureDoesNotMatch", http.StatusForbidden, "The request signature we calculated does not match the signature you provided.")
	errTimeSkewed          = newS3Error("RequestTimeTooSkewed", http.StatusForbidden, "The difference between the request time and the server's time is too large.")
	errExpired             = newS3Error("AccessDenied", http.StatusForbidden, "Request has expired.")
	errNotYetValid         = newS3Error("AccessDenied", http.StatusForbidden, "Request is not valid yet.")
	errLocked              = newS3Error("AccessDenied", http.StatusForbidden, "Too many failed attempts; try again later.")
	errSigV2               = newS3Error("AccessDenied", http.StatusForbidden, "Only AWS Signature Version 4 is supported.")
	errAuthMalformed       = newS3Error("AuthorizationHeaderMalformed", http.StatusBadRequest, "The authorization header is malformed.")
	errWrongRegion         = newS3Error("AuthorizationHeaderMalformed", http.StatusBadRequest, "The authorization header names the wrong region or service.")
	errQueryAuthMalformed  = newS3Error("AuthorizationQueryParametersError", http.StatusBadRequest, "The presigned URL's authorization parameters are malformed.")
	errExpiresRange        = newS3Error("AuthorizationQueryParametersError", http.StatusBadRequest, "X-Amz-Expires must be between 1 and 604800 seconds.")
	errTwoAuth             = newS3Error("InvalidArgument", http.StatusBadRequest, "Only one auth mechanism allowed.")
	errUnsignedHeader      = newS3Error("AccessDenied", http.StatusForbidden, "There were headers present in the request which were not signed.")
	errMissingSHA          = newS3Error("InvalidRequest", http.StatusBadRequest, "Missing required header for this request: x-amz-content-sha256.")
	errBadPayloadHash      = newS3Error("InvalidArgument", http.StatusBadRequest, "x-amz-content-sha256 must be UNSIGNED-PAYLOAD, a streaming mode or a SHA-256 in hex.")
	errSHAMismatch         = newS3Error("XAmzContentSHA256Mismatch", http.StatusBadRequest, "The provided 'x-amz-content-sha256' header does not match what was computed.")
	errBadDigest           = newS3Error("BadDigest", http.StatusBadRequest, "The Content-MD5 or checksum you specified did not match what we received.")
	errInvalidDigest       = newS3Error("InvalidDigest", http.StatusBadRequest, "The Content-MD5 or checksum you specified is not valid.")
	errMissingMD5          = newS3Error("InvalidRequest", http.StatusBadRequest, "Missing required header for this request: Content-MD5.")
	errChunkSignature      = newS3Error("SignatureDoesNotMatch", http.StatusForbidden, "A chunk signature of the streamed body does not match.")
	errChunkMalformed      = newS3Error("IncompleteBody", http.StatusBadRequest, "The aws-chunked body is malformed.")
	errIncompleteBody      = newS3Error("IncompleteBody", http.StatusBadRequest, "You did not provide the number of bytes specified by the Content-Length HTTP header.")
	errMissingDecodedLen   = newS3Error("MissingContentLength", http.StatusLengthRequired, "x-amz-decoded-content-length is required with a streaming payload.")
	errNoSuchBucket        = newS3Error("NoSuchBucket", http.StatusNotFound, "The specified bucket does not exist.")
	errInvalidBucket       = newS3Error("InvalidBucketName", http.StatusBadRequest, "The specified bucket is not valid.")
	errNoSuchKey           = newS3Error("NoSuchKey", http.StatusNotFound, "The specified key does not exist.")
	errNoSuchUpload        = newS3Error("NoSuchUpload", http.StatusNotFound, "The specified multipart upload does not exist.")
	errInvalidKey          = newS3Error("InvalidArgument", http.StatusBadRequest, "The object key is not valid here.")
	errInvalidArgument     = newS3Error("InvalidArgument", http.StatusBadRequest, "Invalid argument.")
	errInvalidQuery        = newS3Error("InvalidArgument", http.StatusBadRequest, "The query string is malformed.")
	errInvalidMaxKeys      = newS3Error("InvalidArgument", http.StatusBadRequest, "max-keys must be a non-negative integer.")
	errInvalidToken        = newS3Error("InvalidArgument", http.StatusBadRequest, "The continuation token provided is incorrect.")
	errInvalidEncoding     = newS3Error("InvalidArgument", http.StatusBadRequest, "Invalid Encoding Method specified in Request.")
	errInvalidPartNumber   = newS3Error("InvalidArgument", http.StatusBadRequest, "Part number must be an integer between 1 and 10000, inclusive.")
	errInvalidCopySource   = newS3Error("InvalidArgument", http.StatusBadRequest, "Copy Source must mention the source bucket and key: sourcebucket/sourcekey.")
	errCopyVersion         = newS3Error("InvalidArgument", http.StatusBadRequest, "Versioning is not supported; versionId must be absent or null.")
	errCopyToItself        = newS3Error("InvalidRequest", http.StatusBadRequest, "This copy request is illegal because it is trying to copy an object to itself without changing the object's metadata.")
	errDirBody             = newS3Error("InvalidArgument", http.StatusBadRequest, "A key ending in '/' is a folder and takes no body.")
	errInvalidRange        = newS3Error("InvalidRange", http.StatusRequestedRangeNotSatisfiable, "The requested range is not satisfiable.")
	errEntityTooLarge      = newS3Error("EntityTooLarge", http.StatusBadRequest, "Your proposed upload exceeds the maximum allowed object size.")
	errEntityTooSmall      = newS3Error("EntityTooSmall", http.StatusBadRequest, "Your proposed upload is smaller than the minimum allowed object size.")
	errInvalidPart         = newS3Error("InvalidPart", http.StatusBadRequest, "One or more of the specified parts could not be found or its entity tag did not match.")
	errInvalidPartOrder    = newS3Error("InvalidPartOrder", http.StatusBadRequest, "The list of parts was not in ascending order.")
	errMalformedXML        = newS3Error("MalformedXML", http.StatusBadRequest, "The XML you provided was not well-formed or did not validate against our published schema.")
	errXMLTooLarge         = newS3Error("MaxMessageLengthExceeded", http.StatusBadRequest, "Your request was too big.")
	errNotImplemented      = newS3Error("NotImplemented", http.StatusNotImplemented, "A header or query you provided implies functionality that is not implemented.")
	errPostObject          = newS3Error("NotImplemented", http.StatusNotImplemented, "Browser POST uploads (POST policy) are not supported.")
	errMethodNotAllowed    = newS3Error("MethodNotAllowed", http.StatusMethodNotAllowed, "The specified method is not allowed against this resource.")
	errPrecondition        = newS3Error("PreconditionFailed", http.StatusPreconditionFailed, "At least one of the pre-conditions you specified did not hold.")
	errNotModified         = newS3Error("NotModified", http.StatusNotModified, "Not Modified.")
	errSlowDown            = newS3Error("SlowDown", http.StatusServiceUnavailable, "Please reduce your request rate.")
	errTooManyUploads      = newS3Error("SlowDown", http.StatusServiceUnavailable, "Too many multipart uploads in progress.")
	errParentIsObject      = newS3Error("XMinioParentIsObject", http.StatusBadRequest, "Object-prefix is already an object, please choose a different object-prefix name.")
	errObjectIsDirectory   = newS3Error("XMinioObjectExistsAsDirectory", http.StatusConflict, "Object name already exists as a directory.")
	errStorageFull         = newS3Error("XMinioStorageFull", http.StatusInsufficientStorage, "Storage backend has reached its minimum free drive threshold.")
	errRequestTimeout      = newS3Error("RequestTimeout", http.StatusBadRequest, "Your socket connection to the server was not read from or written to within the timeout period.")
	errInternal            = newS3Error("InternalError", http.StatusInternalServerError, "We encountered an internal error. Please try again.")
	errTooManyDeleteKeys   = newS3Error("MalformedXML", http.StatusBadRequest, "A DeleteObjects request names at most 1000 keys.")
	errUnsupportedChecksum = newS3Error("InvalidRequest", http.StatusBadRequest, "The checksum algorithm is not supported.")
)

// fsysErrorMap is the Tree's errors as S3's, for a read or a write.
var fsysErrorMap = map[error]*s3Error{
	fsys.ErrNotFound:    errNoSuchKey,
	fsys.ErrIsDir:       errObjectIsDirectory,
	fsys.ErrNotDir:      errParentIsObject,
	fsys.ErrReadOnly:    errAccessDenied,
	fsys.ErrInvalidName: errInvalidKey,
	fsys.ErrNoSpace:     errStorageFull,
	fsys.ErrExists:      errObjectIsDirectory,
	fsys.ErrNotEmpty:    errObjectIsDirectory,
}

// asS3Error is any error as the S3 answer it deserves: an S3 error as it
// is, a Tree error by the table, a body cut off as IncompleteBody, and
// everything else InternalError — whose text never reaches the client.
func asS3Error(err error) *s3Error {
	var se *s3Error
	if errors.As(err, &se) {
		return se
	}
	var tooBig *http.MaxBytesError
	if errors.As(err, &tooBig) {
		return errEntityTooLarge
	}
	for target, mapped := range fsysErrorMap {
		if errors.Is(err, target) {
			return mapped
		}
	}
	if isBodyCut(err) {
		return errIncompleteBody
	}
	if errors.Is(err, os.ErrDeadlineExceeded) {
		return errRequestTimeout
	}
	return errInternal
}
