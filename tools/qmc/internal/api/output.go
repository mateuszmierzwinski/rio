package api

import (
	"strconv"

	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// Where every reply is built. The routes above choose *what* to answer;
// nothing but this file decides how it is wrapped, so the content type, the
// version stamp and the behaviour on an encoding failure are each in one
// place.

// snapshotResponse is a collected snapshot as a reply.
func snapshotResponse(snap metrics.Snapshot) Response {
	body, err := proto.EncodeSnapshot(wireSnapshot(snap))
	return encoded(body, err)
}

// healthResponse is a liveness reply.
func healthResponse(uptime int64) Response {
	body, err := proto.EncodeHealth(proto.Health{OK: true, UptimeNS: uptime})
	return encoded(body, err)
}

// faultResponse is a refusal with a status. The message is written here
// and never taken from the request, so it cannot carry a caller's text.
func faultResponse(status int, message string) Response {
	body, err := proto.EncodeFault(message)
	if err != nil {
		return plainFault(status)
	}
	return Response{Status: status, ContentType: proto.ContentType, Body: body}
}

// encoded is the general wrapper the two success replies share: the body
// when it encoded, and a refusal when it did not.
//
// An encoding failure here cannot come from the caller — it would mean this
// daemon built a document it cannot serialise — so it is reported as the
// server's fault and says nothing about what went wrong.
func encoded(body []byte, err error) Response {
	if err != nil {
		return faultResponse(StatusServerError, "the daemon could not encode its own answer")
	}
	return Response{Status: StatusOK, ContentType: proto.ContentType, Body: body}
}

// plainFault is the last resort: a refusal whose own encoding failed. It is
// hand-written JSON because at this point the encoder is what is broken.
func plainFault(status int) Response {
	return Response{
		Status:      status,
		ContentType: proto.ContentType,
		Body:        []byte(`{"api":` + versionText() + `,"error":"refused"}`),
	}
}

// versionText is the API version as text, for the two messages that name
// it. It is the protocol's version, never the build's.
func versionText() string {
	return strconv.Itoa(proto.Version)
}
