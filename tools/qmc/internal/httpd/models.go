package httpd

// The bounds this server reads within. Each one exists because the value
// it bounds comes from the network: a request line, a header count, a
// header's length. A server that waited for an unbounded one would be
// stopped by a single client typing slowly (ROADMAP.md §1 — there is no
// authentication in front of it).
const (
	// MaxLine bounds one line, request line or header. It is also the read
	// buffer's size, so the bound is structural rather than counted: a
	// longer line cannot be accumulated in the first place.
	MaxLine = 2048
	// MaxHeaders bounds how many header lines are skipped before the blank
	// line that ends them. A client that sends more is refused rather than
	// read.
	MaxHeaders = 64
	// MaxPath bounds the request target. The routes are exact matches a
	// couple of dozen bytes long, so anything near this is a probe.
	MaxPath = 512
)

// The status lines, one per status this API answers. Written out rather
// than taken from net/http: the daemon is a static binary for a
// from-scratch kernel, and the reason phrase is six strings.
var statusLines = map[int]string{
	200: "200 OK",
	400: "400 Bad Request",
	404: "404 Not Found",
	405: "405 Method Not Allowed",
	413: "413 Content Too Large",
	500: "500 Internal Server Error",
}

// request is one parsed request line. The headers are skipped and the body
// is never read, so there is nothing else to hold.
type request struct {
	method  string
	target  string
	version string
}
