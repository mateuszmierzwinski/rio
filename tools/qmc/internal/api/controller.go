// Package api is the daemon's controller: it maps a request's path to the
// endpoint that answers it, and nothing else. It knows the core's
// Collector port and the wire shapes, and nothing about sockets — which is
// what lets every endpoint be tested by calling Handle with a Request.
package api

import "mattmierzwinski.com/rio/tools/qmc/internal/proto"

// controller holds the path table. The table is built in the constructor
// (Rule 6.1) so that every endpoint's dependencies are injected once, at
// composition time, and a route cannot reach for a global.
type controller struct {
	routes map[string]Route
}

// New wires the endpoints and returns the Handler port.
func New(collector Collector, clock Clock) Handler {
	return &controller{routes: map[string]Route{
		proto.PathMetrics: &metricsRoute{collector: collector},
		proto.PathHealth:  &healthRoute{clock: clock},
	}}
}

// Handle answers one request: the method, then the path, then the route.
//
// The order matters for what a refusal tells an attacker. The method is
// checked first, so probing paths with POST learns nothing about which
// paths exist; and no refusal ever quotes the request back, so neither the
// console's screen nor the daemon's log is a place a caller can write.
func (c *controller) Handle(req Request) Response {
	if req.Method != MethodGet {
		return faultResponse(StatusMethodNotAllowed, "this API answers GET only")
	}
	route, ok := c.routes[req.Path]
	if !ok {
		return faultResponse(StatusNotFound, "no such endpoint in API v"+versionText())
	}
	return route.Serve()
}

// Paths is every endpoint this controller answers, for a test and for the
// start-up log: a daemon that announces its own routes cannot drift from
// the README without somebody noticing.
func (c *controller) Paths() []string {
	out := make([]string, 0, len(c.routes))
	for path := range c.routes {
		out = append(out, path)
	}
	return out
}

// metricsRoute answers GET /v1/metrics: one pass over every source.
type metricsRoute struct {
	collector Collector
}

// Serve collects and serialises a snapshot.
func (r *metricsRoute) Serve() Response {
	return snapshotResponse(r.collector.Collect())
}

// healthRoute answers GET /v1/health: whether the daemon is up, and how
// long it has been. It deliberately reports no build version (Rule 28.3) —
// every caller is anonymous today, and a version names the defects that
// apply.
type healthRoute struct {
	clock Clock
}

// Serve answers with the daemon's uptime.
func (r *healthRoute) Serve() Response {
	return healthResponse(r.clock.UptimeNanos())
}
