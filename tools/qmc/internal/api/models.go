package api

// Request is one call, as any transport presents it: what was asked for
// and how. It carries no headers and no body — this API reads neither, and
// a model that offered them would invite a route to start depending on
// them.
type Request struct {
	Method string
	Path   string
}

// Response is what the transport must send: a status, a content type and
// the bytes. Nothing in it is a function or a stream, so a route cannot
// half-answer and a test can assert on the whole reply.
type Response struct {
	Status      int
	ContentType string
	Body        []byte
}

// The statuses this API uses, defined here rather than taken from
// net/http: the daemon is a static binary for a from-scratch kernel, and
// six integers are not a reason to link the whole HTTP package into it.
const (
	StatusOK               = 200
	StatusBadRequest       = 400
	StatusNotFound         = 404
	StatusMethodNotAllowed = 405
	StatusTooLarge         = 413
	StatusServerError      = 500
)

// MethodGet is the only method this API answers. A management console that
// has no configuration endpoints yet has nothing to POST to, and accepting
// a method that does nothing would be a surface with no purpose.
const MethodGet = "GET"
