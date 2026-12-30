// SPDX-License-Identifier: MIT

package api

import (
	"embed"
	"html/template"
	"net"
	"net/http"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

//go:embed web/*.html web/style.css
var web embed.FS

// contentPolicy lets the pages load their own stylesheet and nothing else:
// no script, no frame, no form, no request to anywhere.
const contentPolicy = "default-src 'none'; style-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'"

// New is the hub's whole HTTP surface. Each route is a handler of its own,
// plugged into the mux here (Rule 1.5); anything else is a 404, and a method
// a route does not name is a 405.
func New(service hub.Service, gate Gate, logger Logger, config Config) http.Handler {
	pages := template.Must(template.ParseFS(web, "web/*.html"))
	css, _ := web.ReadFile("web/style.css")
	mux := http.NewServeMux()
	mux.Handle("GET /{$}", &indexPageHandler{service: service, logger: logger, pages: pages})
	mux.Handle("GET /p/{name}", &programPageHandler{service: service, logger: logger, pages: pages})
	mux.Handle("GET "+proto.PathIndex, &indexHandler{service: service, logger: logger})
	mux.Handle("GET "+proto.PathDownload+"{name}/{version}/{target}", &downloadHandler{service: service, logger: logger})
	mux.Handle("POST "+proto.PathPublish, &publishHandler{service: service, gate: gate, logger: logger, maxArtifact: config.MaxArtifact})
	mux.Handle("GET "+proto.PathHealth, healthHandler{})
	mux.Handle("GET /style.css", &styleHandler{css: css})
	return &hardened{next: &onlyFrom{nets: config.Allowed, next: mux}}
}

// hardened sets the headers every answer carries.
type hardened struct {
	next http.Handler
}

// ServeHTTP implements http.Handler.
func (h *hardened) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	header := w.Header()
	header.Set("X-Content-Type-Options", "nosniff")
	header.Set("X-Frame-Options", "DENY")
	header.Set("Referrer-Policy", "no-referrer")
	header.Set("Content-Security-Policy", contentPolicy)
	h.next.ServeHTTP(w, r)
}

// onlyFrom answers only callers on one of nets, and this machine itself (the
// shared nginx in front of it is a local caller). With no networks named it
// answers everyone the listener can be reached by; the default listener is
// loopback.
type onlyFrom struct {
	nets []*net.IPNet
	next http.Handler
}

// ServeHTTP implements http.Handler.
func (o *onlyFrom) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if len(o.nets) > 0 && !remoteAllowed(o.nets, r.RemoteAddr) {
		http.Error(w, "this hub is not served to your network", http.StatusForbidden)
		return
	}
	o.next.ServeHTTP(w, r)
}
