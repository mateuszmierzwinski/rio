// SPDX-License-Identifier: MIT

package api

import (
	"bytes"
	"encoding/json"
	"html/template"
	"io"
	"net/http"
	"strconv"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// headerContentType is the header every answer names its kind in.
const headerContentType = "Content-Type"

// The pages, by the names of their files in web/: each is a whole HTML
// document that takes the rest of its head and its footer from head.html and foot.html.
const (
	pageIndex   = "index.html"
	pageProgram = "program.html"
)

// writeJSON answers with a JSON document.
func writeJSON(w http.ResponseWriter, status int, document any) {
	body, err := json.Marshal(document)
	if err != nil {
		http.Error(w, errInternal.Error(), http.StatusInternalServerError)
		return
	}
	w.Header().Set(headerContentType, "application/json; charset=utf-8")
	w.WriteHeader(status)
	_, _ = w.Write(append(body, '\n'))
}

// writeRefusal answers a failed call: the reason when it is the caller's to
// know, and otherwise a line in the log and a bare 500.
func writeRefusal(w http.ResponseWriter, logger Logger, err error) {
	status, told := refusalOf(err)
	if status == http.StatusInternalServerError {
		logger.Printf("relhubd: internal error: %v", err)
	}
	if status == http.StatusUnauthorized {
		w.Header().Set("WWW-Authenticate", "Bearer")
	}
	writeJSON(w, status, errorResponse{Error: told.Error()})
}

// writePage renders one of the embedded pages. It is rendered into memory
// first, so a failing template never sends half a page with a 200.
func writePage(w http.ResponseWriter, logger Logger, pages *template.Template, name string, page any) {
	var body bytes.Buffer
	if err := pages.ExecuteTemplate(&body, name, page); err != nil {
		writeRefusal(w, logger, err)
		return
	}
	w.Header().Set(headerContentType, "text/html; charset=utf-8")
	_, _ = w.Write(body.Bytes())
}

// writeArtifact sends a stored artifact with its length and its digest.
func writeArtifact(w http.ResponseWriter, release proto.Release, body io.Reader) {
	header := w.Header()
	header.Set(headerContentType, "application/octet-stream")
	header.Set("Content-Length", strconv.FormatInt(release.Size, 10))
	header.Set("Content-Disposition", `attachment; filename="`+release.Name+`"`)
	header.Set(proto.HeaderDigest, release.SHA256)
	_, _ = io.Copy(w, io.LimitReader(body, release.Size))
}
