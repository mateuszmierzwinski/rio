// SPDX-License-Identifier: MIT

package api

import (
	"html/template"
	"io"
	"net/http"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

// indexPageHandler is GET /: the release page.
type indexPageHandler struct {
	service hub.Service
	logger  Logger
	pages   *template.Template
}

// ServeHTTP implements http.Handler.
func (h *indexPageHandler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	index, err := h.service.Index(r.Context())
	if err != nil {
		writeRefusal(w, h.logger, err)
		return
	}
	writePage(w, h.logger, h.pages, pageIndex, indexPage{Programs: indexRows(index)})
}

// programPageHandler is GET /p/<name>: one program's versions.
type programPageHandler struct {
	service hub.Service
	logger  Logger
	pages   *template.Template
}

// ServeHTTP implements http.Handler.
func (h *programPageHandler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	program, err := h.service.Program(r.Context(), r.PathValue("name"))
	if err != nil {
		writeRefusal(w, h.logger, err)
		return
	}
	writePage(w, h.logger, h.pages, pageProgram, programPage{Name: program.Name, Releases: releaseRows(program)})
}

// indexHandler is GET /api/index.json: the machine index.
type indexHandler struct {
	service hub.Service
	logger  Logger
}

// ServeHTTP implements http.Handler.
func (h *indexHandler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	index, err := h.service.Index(r.Context())
	if err != nil {
		writeRefusal(w, h.logger, err)
		return
	}
	writeJSON(w, http.StatusOK, index)
}

// downloadHandler is GET /dl/<name>/<version>/<target>: one artifact.
type downloadHandler struct {
	service hub.Service
	logger  Logger
}

// ServeHTTP implements http.Handler. The three path values go to the core as
// they are; the core refuses any that is outside its grammar.
func (h *downloadHandler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	wanted := manifest.Manifest{Name: r.PathValue("name"), Version: r.PathValue("version"), Target: r.PathValue("target")}
	body, release, err := h.service.Open(r.Context(), wanted)
	if err != nil {
		writeRefusal(w, h.logger, err)
		return
	}
	defer func() { _ = body.Close() }()
	writeArtifact(w, release, body)
}

// healthHandler is GET /healthz. It says the hub is up and nothing else: no
// version, no counts (Rule 28.3).
type healthHandler struct{}

// ServeHTTP implements http.Handler.
func (healthHandler) ServeHTTP(w http.ResponseWriter, _ *http.Request) {
	w.Header().Set(headerContentType, "text/plain; charset=utf-8")
	_, _ = io.WriteString(w, "ok\n")
}

// styleHandler is GET /style.css: the pages' one stylesheet.
type styleHandler struct {
	css []byte
}

// ServeHTTP implements http.Handler.
func (h *styleHandler) ServeHTTP(w http.ResponseWriter, _ *http.Request) {
	w.Header().Set(headerContentType, "text/css; charset=utf-8")
	w.Header().Set("Cache-Control", "max-age=3600")
	_, _ = w.Write(h.css)
}
