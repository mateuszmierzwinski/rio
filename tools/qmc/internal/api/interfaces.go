package api

import "mattmierzwinski.com/rio/tools/qmc/internal/metrics"

// Collector is what the controller needs from the core: one snapshot, on
// demand. It is declared here rather than imported as the core's own
// interface because a port belongs to the side that needs it — this
// package names what it asks for, and the core happens to satisfy it.
type Collector interface {
	Collect() metrics.Snapshot
}

// Clock is the daemon's uptime, which is the only time the board can
// honestly report (it has no real-time clock).
type Clock interface {
	UptimeNanos() int64
}

// Handler answers one request. The transport — internal/httpd, or a test
// calling it directly — depends on this and never on the controller's
// concrete type.
type Handler interface {
	Handle(req Request) Response
}

// Route is one endpoint. Every entry of the controller's path table is a
// named struct implementing this (Rule 6.3), so each endpoint is testable
// and inspectable on its own rather than being a function value in a map.
type Route interface {
	Serve() Response
}
