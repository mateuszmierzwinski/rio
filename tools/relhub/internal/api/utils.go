// SPDX-License-Identifier: MIT

package api

import (
	"errors"
	"fmt"
	"net"
	"net/http"
	"strconv"
	"strings"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

// bearerPrefix opens an Authorization header that carries a token.
const bearerPrefix = "Bearer "

// refusals is every refusal a caller may be told the reason of, with its
// status. An error that is not here is the hub's own trouble: it is logged
// and answered with 500 and no detail.
var refusals = []refusal{
	{hub.ErrNotFound, http.StatusNotFound},
	{hub.ErrExists, http.StatusConflict},
	{hub.ErrTooLarge, http.StatusRequestEntityTooLarge},
	{hub.ErrDescription, http.StatusBadRequest},
	{manifest.ErrName, http.StatusBadRequest},
	{manifest.ErrVersion, http.StatusBadRequest},
	{manifest.ErrTarget, http.StatusBadRequest},
	{manifest.ErrDigest, http.StatusBadRequest},
	{manifest.ErrSize, http.StatusBadRequest},
	{manifest.ErrSizeMismatch, http.StatusUnprocessableEntity},
	{manifest.ErrDigestMismatch, http.StatusUnprocessableEntity},
	{trust.ErrUntrustedKey, http.StatusForbidden},
	{trust.ErrBadSignature, http.StatusForbidden},
	{keys.ErrSignatureFormat, http.StatusBadRequest},
	{ErrForm, http.StatusBadRequest},
	{ErrFieldTooLong, http.StatusBadRequest},
	{ErrNoArtifact, http.StatusBadRequest},
	{ErrUpload, http.StatusBadRequest},
	{ErrUnauthorized, http.StatusUnauthorized},
	{ErrPublishDisabled, http.StatusForbidden},
}

// ParseAllowed reads -allow: networks separated by commas
// ("192.168.86.0/24,10.9.0.0/24"). Empty allows everyone the listener can be
// reached by.
func ParseAllowed(spec string) ([]*net.IPNet, error) {
	var nets []*net.IPNet
	for _, part := range strings.Split(spec, ",") {
		if part = strings.TrimSpace(part); part == "" {
			continue
		}
		_, network, err := net.ParseCIDR(part)
		if err != nil {
			return nil, fmt.Errorf("%w: %q", ErrAllow, part)
		}
		nets = append(nets, network)
	}
	return nets, nil
}

// remoteAllowed reports whether a connection's address is this machine or
// lies in one of nets. An address that cannot be read is not allowed.
func remoteAllowed(nets []*net.IPNet, remoteAddr string) bool {
	host, _, err := net.SplitHostPort(remoteAddr)
	ip := net.ParseIP(host)
	if err != nil || ip == nil {
		return false
	}
	if ip.IsLoopback() {
		return true
	}
	for _, network := range nets {
		if network.Contains(ip) {
			return true
		}
	}
	return false
}

// bearer is the token of an Authorization header, or "" when it carries none.
func bearer(header string) string {
	if !strings.HasPrefix(header, bearerPrefix) {
		return ""
	}
	return strings.TrimSpace(header[len(bearerPrefix):])
}

// refusalOf is the status and the words a failed call is answered with.
func refusalOf(err error) (int, error) {
	var tooLarge *http.MaxBytesError
	if errors.As(err, &tooLarge) {
		return http.StatusRequestEntityTooLarge, hub.ErrTooLarge
	}
	for _, known := range refusals {
		if errors.Is(err, known.cause) {
			return known.status, known.cause
		}
	}
	return http.StatusInternalServerError, errInternal
}

// submissionOf reads a submission out of the publish form's text fields.
func submissionOf(fields map[string]string) (hub.Submission, error) {
	size, err := strconv.ParseInt(fields[proto.FieldSize], 10, 64)
	if err != nil {
		return hub.Submission{}, manifest.ErrSize
	}
	signature, err := keys.DecodeSignature(fields[proto.FieldSignature])
	if err != nil {
		return hub.Submission{}, err
	}
	return hub.Submission{
		Manifest: manifest.Manifest{
			Name:    fields[proto.FieldName],
			Version: fields[proto.FieldVersion],
			Target:  fields[proto.FieldTarget],
			SHA256:  fields[proto.FieldSHA256],
			Size:    size,
		},
		Description: fields[proto.FieldDescription],
		Signature:   signature,
		KeyID:       fields[proto.FieldKeyID],
	}, nil
}

// humanSize is a byte count as a person reads it.
func humanSize(n int64) string {
	const unit = 1024
	if n < unit {
		return fmt.Sprintf("%d B", n)
	}
	value, suffix := float64(n)/unit, "KiB"
	for _, next := range []string{"MiB", "GiB", "TiB"} {
		if value < unit {
			break
		}
		value, suffix = value/unit, next
	}
	return fmt.Sprintf("%.1f %s", value, suffix)
}

// day is a unix time as a date, in UTC.
func day(unix int64) string { return time.Unix(unix, 0).UTC().Format("2006-01-02") }

// indexRows is the release page's rows: each program with its newest release.
func indexRows(index proto.Index) []programRow {
	rows := make([]programRow, 0, len(index.Programs))
	for _, program := range index.Programs {
		newest, ok := proto.Newest(program.Releases, "")
		if !ok {
			continue
		}
		rows = append(rows, programRow{
			Name:        program.Name,
			Version:     newest.Version,
			Description: newest.Description,
			Size:        humanSize(newest.Size),
			Date:        day(newest.Published),
		})
	}
	return rows
}

// releaseRows is a program page's rows, in the order the core gave.
func releaseRows(program proto.Program) []releaseRow {
	rows := make([]releaseRow, 0, len(program.Releases))
	for _, release := range program.Releases {
		rows = append(rows, releaseRow{
			Version:     release.Version,
			Target:      release.Target,
			Description: release.Description,
			Size:        humanSize(release.Size),
			Date:        day(release.Published),
			SHA256:      release.SHA256,
			KeyID:       release.KeyID,
			Download:    proto.DownloadPath(release.Manifest),
		})
	}
	return rows
}
