// Package proto is the contract between the console and the board daemon:
// the paths, the API version, and the JSON shapes both ends agree on.
//
// **Why JSON over HTTP/1.1.** The alternative — boardfs's line protocol —
// is better for a file service and worse here: a management console shows a
// set of named numbers that will grow (load, tasks, charts), and a
// self-describing document absorbs that growth without either end being
// taught a new line format. HTTP also means the daemon can be driven with
// `curl` from any machine on the LAN, which matters when the question is
// whether the *board* is answering at all. What it does not mean is
// `net/http` on the board: see internal/httpd for the subset the daemon
// speaks and why it is hand-written.
//
// **Why no build version on the wire.** Rule 28.3 — a version tells a
// caller which known defects apply, and today every caller is anonymous
// (ROADMAP.md §1). `Version` below is the protocol's, which is a
// compatibility fact rather than an inventory of the binary.
package proto

import (
	"encoding/json"
	"strconv"
)

// Version is the API version both ends must agree on. It is bumped when a
// change would break a reader, never for an added metric or an added
// optional field: a metric is a member of a list and an older console
// simply does not draw it, and the process table (Snapshot.Processes) is
// an omitempty field an older console's decoder ignores.
const Version = 1

// The paths. Versioned in the path rather than in a header so that a
// `curl` by hand cannot accidentally ask for a version it is not reading.
const (
	PathMetrics = "/v1/metrics"
	PathHealth  = "/v1/health"
)

// DefaultPort is where qmcd listens. It is in the same family as boardfs's
// 9900 — the board-instrument range, deliberately clear of ORG.md §9's
// 80xx service block, which belongs to the deployed LXC services. It is
// one constant because both ends read it: the daemon's default -addr and
// the console's address completion.
const DefaultPort = "9910"

// ContentType is what every reply carries, including the refusals.
const ContentType = "application/json"

// MaxBody bounds what a client will read from a daemon. A console that
// trusted a length from the network would let one bad answer exhaust it,
// and a snapshot of a few dozen metrics is kilobytes.
const MaxBody = 1 << 20

// EncodeSnapshot, EncodeHealth and EncodeFault are the facades (Rule 5.2)
// over one encoder: the API version is stamped in exactly one place, so no
// shape can be sent without it.

// EncodeSnapshot is a snapshot as it goes on the wire.
func EncodeSnapshot(s Snapshot) ([]byte, error) {
	s.API = Version
	return marshal(s)
}

// EncodeHealth is a health reply as it goes on the wire.
func EncodeHealth(h Health) ([]byte, error) {
	h.API = Version
	return marshal(h)
}

// EncodeFault is a refusal as it goes on the wire.
func EncodeFault(message string) ([]byte, error) {
	return marshal(Fault{API: Version, Error: message})
}

// marshal is the general encoder the three facades share.
func marshal(v any) ([]byte, error) {
	return json.Marshal(v)
}

// DecodeSnapshot reads a snapshot, refusing one from a version this build
// does not speak.
func DecodeSnapshot(data []byte) (Snapshot, error) {
	var s Snapshot
	err := unmarshal(data, &s)
	return s, err
}

// DecodeHealth reads a health reply, refusing one from a version this
// build does not speak.
func DecodeHealth(data []byte) (Health, error) {
	var h Health
	err := unmarshal(data, &h)
	return h, err
}

// DecodeFault reads a refusal. It is the one shape whose message is shown
// to a person, so a daemon's words reach the console's status line.
func DecodeFault(data []byte) (Fault, error) {
	var f Fault
	err := unmarshal(data, &f)
	return f, err
}

// envelope is the one field every shape shares, read first so that a
// stranger is refused before any of its other fields are believed.
type envelope struct {
	API int `json:"api"`
}

// unmarshal is the general decoder: the version check, then the shape.
// Reading the bytes twice is deliberate — the alternative is every shape
// knowing how to validate itself, which is the same check in six places.
func unmarshal(data []byte, into any) error {
	if len(data) > MaxBody {
		return ErrTooLarge
	}
	var env envelope
	if err := json.Unmarshal(data, &env); err != nil {
		return err
	}
	if env.API != Version {
		return &ErrVersion{Got: env.API}
	}
	return json.Unmarshal(data, into)
}

// Describe is a metric as one line of text: the label, then the value or
// the reason there is none. It is here rather than in the console because
// both the console and a scripted check want the same sentence.
func Describe(m Metric) string {
	if !m.Available {
		return m.Label + ": unavailable (" + m.Note + ")"
	}
	return m.Label + ": " + strconv.FormatFloat(m.Value, 'f', -1, 64) + " " + m.Unit
}
