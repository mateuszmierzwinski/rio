package s3

import (
	"context"
	"encoding/xml"
	"hash"
	"io"
	"log/slog"
	"net/http"
	"net/url"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Config is the S3 server's addresses-independent settings: the region it
// signs for, the limits it enforces and its timeouts. A zero field takes the
// default New documents (Config.withDefaults).
type Config struct {
	// Region is the only region a signature may be scoped to ("us-east-1").
	Region string
	// Domain enables virtual-host addressing: "<bucket>.<Domain>" names the
	// bucket. Empty is path-style only (http://host:9000/bucket/key).
	Domain string
	// MaxObjectSize bounds one PutObject or CopyObject (5 GiB, as S3).
	MaxObjectSize int64
	// MaxPartSize bounds one multipart part (5 GiB, as S3).
	MaxPartSize int64
	// MinPartSize is the smallest part but the last (5 MiB, as S3).
	MinPartSize int64
	// MaxXMLBytes bounds an XML request body (1 MiB).
	MaxXMLBytes int64
	// MaxHeaderBytes bounds a request's header block (64 KiB).
	MaxHeaderBytes int
	// MaxConcurrent is how many requests are served at once; the rest get
	// 503 SlowDown (64).
	MaxConcurrent int
	// MaxConns and MaxConnsPerIP bound open connections (256 and 32).
	MaxConns      int
	MaxConnsPerIP int
	// MaxUploads bounds the multipart uploads in progress (1000).
	MaxUploads int
	// ListWalkLimit bounds the entries one listing request may visit; past
	// it the page is cut short and continues on the next (100000).
	ListWalkLimit int
	// ReadHeaderTimeout, IdleTimeout: net/http's (10 s and 60 s).
	ReadHeaderTimeout time.Duration
	IdleTimeout       time.Duration
	// BodyIdleTimeout is how long a body read or a response write may stall
	// before the connection is dropped (60 s).
	BodyIdleTimeout time.Duration
	// ShutdownTimeout is how long Serve waits for requests in flight once
	// its context ends (5 s).
	ShutdownTimeout time.Duration
	// MaxClockSkew is the distance a signed request's date may be from now
	// (15 minutes, as S3).
	MaxClockSkew time.Duration
	// Now is the clock (time.Now); tests replace it.
	Now func() time.Time
}

// Deps is what the S3 server is wired to (the protocol server contract).
type Deps struct {
	Directory shares.Directory
	Auth      auth.Authenticator
	Log       *slog.Logger
}

// s3Namespace is the XML namespace of every S3 response document.
const s3Namespace = "http://s3.amazonaws.com/doc/2006-03-01/"

// s3Doc is the decoration every S3 response document carries.
type s3Doc struct {
	Xmlns string `xml:"xmlns,attr,omitempty"`
}

// ErrorResponse is S3's error body.
type ErrorResponse struct {
	XMLName   xml.Name `xml:"Error"`
	Code      string   `xml:"Code"`
	Message   string   `xml:"Message"`
	Resource  string   `xml:"Resource"`
	RequestID string   `xml:"RequestId"`
}

// Owner is a bucket's or upload's owner (the fssd user).
type Owner struct {
	ID          string `xml:"ID"`
	DisplayName string `xml:"DisplayName"`
}

// BucketEntry is one bucket of ListBuckets.
type BucketEntry struct {
	Name         string `xml:"Name"`
	CreationDate string `xml:"CreationDate"`
}

// ListAllMyBucketsResult is ListBuckets' answer.
type ListAllMyBucketsResult struct {
	XMLName xml.Name `xml:"ListAllMyBucketsResult"`
	s3Doc
	Owner   Owner         `xml:"Owner"`
	Buckets []BucketEntry `xml:"Buckets>Bucket"`
}

// LocationConstraint is GetBucketLocation's answer (empty for us-east-1).
type LocationConstraint struct {
	XMLName xml.Name `xml:"LocationConstraint"`
	s3Doc
	Region string `xml:",chardata"`
}

// VersioningConfiguration is GetBucketVersioning's answer: never enabled.
type VersioningConfiguration struct {
	XMLName xml.Name `xml:"VersioningConfiguration"`
	s3Doc
}

// ObjectEntry is one object of a listing.
type ObjectEntry struct {
	Key          string `xml:"Key"`
	LastModified string `xml:"LastModified"`
	ETag         string `xml:"ETag"`
	Size         int64  `xml:"Size"`
	StorageClass string `xml:"StorageClass"`
}

// CommonPrefix is one rolled-up "directory" of a delimited listing.
type CommonPrefix struct {
	Prefix string `xml:"Prefix"`
}

// listBucketBase is what ListObjects V1 and V2 answers share.
type listBucketBase struct {
	s3Doc
	Name           string         `xml:"Name"`
	Prefix         string         `xml:"Prefix"`
	Delimiter      string         `xml:"Delimiter,omitempty"`
	MaxKeys        int            `xml:"MaxKeys"`
	EncodingType   string         `xml:"EncodingType,omitempty"`
	IsTruncated    bool           `xml:"IsTruncated"`
	Contents       []ObjectEntry  `xml:"Contents"`
	CommonPrefixes []CommonPrefix `xml:"CommonPrefixes"`
}

// ListBucketResultV2 is ListObjectsV2's answer.
type ListBucketResultV2 struct {
	XMLName xml.Name `xml:"ListBucketResult"`
	listBucketBase
	KeyCount              int    `xml:"KeyCount"`
	ContinuationToken     string `xml:"ContinuationToken,omitempty"`
	NextContinuationToken string `xml:"NextContinuationToken,omitempty"`
	StartAfter            string `xml:"StartAfter,omitempty"`
}

// ListBucketResultV1 is ListObjects' (V1) answer.
type ListBucketResultV1 struct {
	XMLName xml.Name `xml:"ListBucketResult"`
	listBucketBase
	Marker     string `xml:"Marker"`
	NextMarker string `xml:"NextMarker,omitempty"`
}

// copyResultBase is what CopyObject and UploadPartCopy answer with.
type copyResultBase struct {
	s3Doc
	LastModified string `xml:"LastModified"`
	ETag         string `xml:"ETag"`
}

// CopyObjectResult is CopyObject's answer.
type CopyObjectResult struct {
	XMLName xml.Name `xml:"CopyObjectResult"`
	copyResultBase
}

// CopyPartResult is UploadPartCopy's answer.
type CopyPartResult struct {
	XMLName xml.Name `xml:"CopyPartResult"`
	copyResultBase
}

// InitiateMultipartUploadResult is CreateMultipartUpload's answer.
type InitiateMultipartUploadResult struct {
	XMLName xml.Name `xml:"InitiateMultipartUploadResult"`
	s3Doc
	Bucket   string `xml:"Bucket"`
	Key      string `xml:"Key"`
	UploadID string `xml:"UploadId"`
}

// CompletePart is one part a CompleteMultipartUpload request names.
type CompletePart struct {
	PartNumber int    `xml:"PartNumber"`
	ETag       string `xml:"ETag"`
}

// CompleteMultipartUpload is CompleteMultipartUpload's request body.
type CompleteMultipartUpload struct {
	XMLName xml.Name       `xml:"CompleteMultipartUpload"`
	Parts   []CompletePart `xml:"Part"`
}

// CompleteMultipartUploadResult is CompleteMultipartUpload's answer.
type CompleteMultipartUploadResult struct {
	XMLName xml.Name `xml:"CompleteMultipartUploadResult"`
	s3Doc
	Location string `xml:"Location"`
	Bucket   string `xml:"Bucket"`
	Key      string `xml:"Key"`
	ETag     string `xml:"ETag"`
}

// PartEntry is one part of ListParts.
type PartEntry struct {
	PartNumber   int    `xml:"PartNumber"`
	LastModified string `xml:"LastModified"`
	ETag         string `xml:"ETag"`
	Size         int64  `xml:"Size"`
}

// ListPartsResult is ListParts' answer.
type ListPartsResult struct {
	XMLName xml.Name `xml:"ListPartsResult"`
	s3Doc
	Bucket               string      `xml:"Bucket"`
	Key                  string      `xml:"Key"`
	UploadID             string      `xml:"UploadId"`
	PartNumberMarker     int         `xml:"PartNumberMarker"`
	NextPartNumberMarker int         `xml:"NextPartNumberMarker"`
	MaxParts             int         `xml:"MaxParts"`
	IsTruncated          bool        `xml:"IsTruncated"`
	Parts                []PartEntry `xml:"Part"`
	Initiator            Owner       `xml:"Initiator"`
	Owner                Owner       `xml:"Owner"`
	StorageClass         string      `xml:"StorageClass"`
}

// UploadEntry is one upload of ListMultipartUploads.
type UploadEntry struct {
	Key          string `xml:"Key"`
	UploadID     string `xml:"UploadId"`
	Initiator    Owner  `xml:"Initiator"`
	Owner        Owner  `xml:"Owner"`
	StorageClass string `xml:"StorageClass"`
	Initiated    string `xml:"Initiated"`
}

// ListMultipartUploadsResult is ListMultipartUploads' answer.
type ListMultipartUploadsResult struct {
	XMLName xml.Name `xml:"ListMultipartUploadsResult"`
	s3Doc
	Bucket         string        `xml:"Bucket"`
	KeyMarker      string        `xml:"KeyMarker"`
	UploadIDMarker string        `xml:"UploadIdMarker"`
	Prefix         string        `xml:"Prefix"`
	MaxUploads     int           `xml:"MaxUploads"`
	IsTruncated    bool          `xml:"IsTruncated"`
	Uploads        []UploadEntry `xml:"Upload"`
}

// DeleteObjectID is one key a DeleteObjects request names.
type DeleteObjectID struct {
	Key       string `xml:"Key"`
	VersionID string `xml:"VersionId,omitempty"`
}

// DeleteRequest is DeleteObjects' request body.
type DeleteRequest struct {
	XMLName xml.Name         `xml:"Delete"`
	Quiet   bool             `xml:"Quiet"`
	Objects []DeleteObjectID `xml:"Object"`
}

// DeletedEntry is a key DeleteObjects removed.
type DeletedEntry struct {
	Key string `xml:"Key"`
}

// DeleteErrorEntry is a key DeleteObjects could not remove.
type DeleteErrorEntry struct {
	Key     string `xml:"Key"`
	Code    string `xml:"Code"`
	Message string `xml:"Message"`
}

// DeleteResult is DeleteObjects' answer.
type DeleteResult struct {
	XMLName xml.Name `xml:"DeleteResult"`
	s3Doc
	Deleted []DeletedEntry     `xml:"Deleted"`
	Errors  []DeleteErrorEntry `xml:"Error"`
}

// authScope is a credential: "<key>/<yyyymmdd>/<region>/<service>/aws4_request".
type authScope struct {
	AccessKey string
	Date      string
	Region    string
	Service   string
}

// authHeader is a parsed "Authorization: AWS4-HMAC-SHA256 ..." header.
type authHeader struct {
	Scope         authScope
	SignedHeaders []string
	Signature     string
}

// sigRequest is everything a signature check needs from one request,
// whichever of the two forms (header, presigned query) carried it.
type sigRequest struct {
	authHeader
	AmzDate   string
	When      time.Time
	Payload   string
	Presigned bool
	Expires   time.Duration
}

// payloadMode is how a request's body is protected.
type payloadMode uint8

// The payload modes: x-amz-content-sha256's values.
const (
	payloadUnsigned payloadMode = iota
	payloadSHA256
	payloadStreamSigned
	payloadStreamSignedTrailer
	payloadStreamUnsignedTrailer
)

// signingState is what aws-chunked needs to check each chunk's signature:
// the derived signing key (never the secret; zeroed when the body ends),
// the request's date and scope, and the previous signature in the chain.
type signingState struct {
	key     []byte
	amzDate string
	scope   string
	prevSig string
}

// payloadSpec is the body protection a verified request declared.
type payloadSpec struct {
	mode    payloadMode
	sha256  []byte
	signing *signingState
}

// byteRange is an inclusive range of an object's bytes.
type byteRange struct {
	start int64
	end   int64
}

// rangeOutcome is what a Range header means for one object.
type rangeOutcome uint8

// The Range outcomes: serve all of it, one range, or 416.
const (
	rangeNone rangeOutcome = iota
	rangeOK
	rangeUnsatisfiable
)

// listQuery is one listing request, V1 or V2, after parsing.
type listQuery struct {
	prefix    string
	delimiter string
	marker    string
	maxKeys   int
}

// listedObject is one object a listing found.
type listedObject struct {
	key  string
	info fsys.Info
}

// listResult is one page of a listing. next is where the following page
// starts (the last key or prefix this one covered).
type listResult struct {
	objects   []listedObject
	prefixes  []string
	truncated bool
	next      string
}

// uploadMeta is a multipart upload's identity, the first line of its
// manifest: the bucket, key and user it is bound to.
type uploadMeta struct {
	Bucket    string `json:"bucket"`
	Key       string `json:"key"`
	Owner     string `json:"owner"`
	Initiated int64  `json:"initiated"`
}

// partRecord is one uploaded part, a later line of the manifest; a part
// uploaded again appends a newer record that wins.
type partRecord struct {
	Number   int    `json:"n"`
	Stage    string `json:"stage"`
	ETag     string `json:"etag"`
	Size     int64  `json:"size"`
	Modified int64  `json:"mod"`
}

// uploadListing is one in-progress upload as ListMultipartUploads shows it.
type uploadListing struct {
	ID   string
	Meta uploadMeta
}

// etagEntry is the MD5 ETag of an object fssd wrote, valid while the file
// still has the size and modification time it had then.
type etagEntry struct {
	size  int64
	mod   time.Time
	etag  string
	stamp uint64
}

// call is one request in flight: the transport, the verified caller and
// the request's parsed parts. Handlers read it; output.go answers through it.
type call struct {
	ctx      context.Context
	w        http.ResponseWriter
	r        *http.Request
	id       string
	who      auth.Principal
	bucket   string
	key      string
	query    url.Values
	body     io.Reader
	bodySize int64
}

// checksumSpec is a body checksum a request declared (x-amz-checksum-*),
// in a header or a trailer, base64 as S3 sends it.
type checksumSpec struct {
	header string
	want   string
	hash   hash.Hash
}

// selectedPart is a part chosen for CompleteMultipartUpload, in order.
type selectedPart struct {
	record partRecord
	md5    []byte
}

// copySource is a parsed x-amz-copy-source.
type copySource struct {
	bucket string
	key    string
}

// env is what the operation handlers are given: the configuration and the
// collaborators they work through, all behind interfaces. It is a data
// carrier, not the server (Rule 1.5): no handler can reach the listener.
type env struct {
	cfg     Config
	buckets bucketOpener
	etags   etagStore
	uploads uploadRegistry
}

// uploadState is an upload the registry knows in memory: its binding, and
// whether a CompleteMultipartUpload or an abort has claimed it.
type uploadState struct {
	meta    uploadMeta
	claimed bool
}

// manifest is an upload's manifest as read back: the newest record of each
// part, and every part file it names (superseded ones too, so finishing
// the upload leaves none behind).
type manifest struct {
	latest map[int]partRecord
	stages []string
}
