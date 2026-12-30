// SPDX-License-Identifier: MIT

package api

import (
	"errors"
	"io"
	"net/http"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

const (
	maxFields    = 16      // the form has eight text fields
	maxField     = 4096    // the longest valid value is a 200-byte description
	formOverhead = 1 << 20 // part headers, boundaries and the text fields
)

// publishHandler is POST /api/publish: a multipart form whose text fields
// describe the release and whose last part, "artifact", is its bytes.
type publishHandler struct {
	service     hub.Service
	gate        Gate
	logger      Logger
	maxArtifact int64
}

// ServeHTTP implements http.Handler. The token is asked for before a byte of
// the body is read, and the whole request is bounded before it is parsed.
func (h *publishHandler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if err := h.authorise(r); err != nil {
		writeRefusal(w, h.logger, err)
		return
	}
	r.Body = http.MaxBytesReader(w, r.Body, h.maxArtifact+formOverhead)
	release, err := h.receive(r)
	if err != nil {
		h.logger.Printf("relhubd: publish from %s refused: %v", r.RemoteAddr, err)
		writeRefusal(w, h.logger, err)
		return
	}
	h.logger.Printf("relhubd: published %s %s for %s, signed by key %s", release.Name, release.Version, release.Target, release.KeyID)
	writeJSON(w, http.StatusCreated, release)
}

// authorise refuses a caller who may not publish.
func (h *publishHandler) authorise(r *http.Request) error {
	if !h.gate.Enabled() {
		return ErrPublishDisabled
	}
	if !h.gate.Allows(bearer(r.Header.Get("Authorization"))) {
		return ErrUnauthorized
	}
	return nil
}

// receive reads the form and hands the release to the core.
func (h *publishHandler) receive(r *http.Request) (proto.Release, error) {
	fields, artifact, err := readForm(r)
	if err != nil {
		return proto.Release{}, err
	}
	submission, err := submissionOf(fields)
	if err != nil {
		return proto.Release{}, err
	}
	return h.service.Publish(r.Context(), submission, upload{artifact})
}

// readForm reads the text fields that come before the artifact and returns
// them with the artifact's part, unread. A form that ends, or goes on for
// too many fields, without an artifact is refused.
func readForm(r *http.Request) (map[string]string, io.Reader, error) {
	reader, err := r.MultipartReader()
	if err != nil {
		return nil, nil, ErrForm
	}
	fields := map[string]string{}
	for len(fields) <= maxFields {
		part, err := reader.NextPart()
		if err != nil {
			return nil, nil, errors.Join(ErrNoArtifact, err)
		}
		if part.FormName() == proto.FieldArtifact {
			return fields, part, nil
		}
		value, err := readField(part)
		if err != nil {
			return nil, nil, err
		}
		fields[part.FormName()] = value
	}
	return nil, nil, ErrForm
}

// readField reads one text field, refusing one longer than any valid value.
func readField(part io.Reader) (string, error) {
	text, err := io.ReadAll(io.LimitReader(part, maxField+1))
	if err != nil {
		return "", errors.Join(ErrUpload, err)
	}
	if len(text) > maxField {
		return "", ErrFieldTooLong
	}
	return string(text), nil
}

// upload marks a failure to read the artifact as the caller's (a broken or
// over-long upload), so that it is not answered as the hub's own fault.
type upload struct {
	part io.Reader
}

// Read implements io.Reader.
func (u upload) Read(p []byte) (int, error) {
	n, err := u.part.Read(p)
	if err != nil && err != io.EOF {
		return n, errors.Join(ErrUpload, err)
	}
	return n, err
}
