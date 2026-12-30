// SPDX-License-Identifier: MIT

package hubhttp

import (
	"bytes"
	"encoding/json"
	"mime/multipart"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"unicode"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

const (
	maxRedirects = 3
	maxMessage   = 200
)

// parseBase reads the configured hub URL and refuses anything but a plain
// http or https address: no user or password (they would be logged with
// every error), no query, no fragment.
func parseBase(text string) (*url.URL, error) {
	base, err := url.Parse(strings.TrimSpace(text))
	if err != nil || (base.Scheme != "http" && base.Scheme != "https") || base.Host == "" {
		return nil, ErrHubURL
	}
	if base.User != nil || base.RawQuery != "" || base.Fragment != "" {
		return nil, ErrHubURL
	}
	return base, nil
}

// sameHub is the redirect policy: a redirect is followed only to the same
// scheme and host as the first request, and only a few times.
func sameHub(next *http.Request, via []*http.Request) error {
	first := via[0].URL
	if len(via) > maxRedirects || next.URL.Scheme != first.Scheme || next.URL.Host != first.Host {
		return ErrRedirect
	}
	return nil
}

// formAround builds the publish form for a release, split where the
// artifact's bytes go, so the artifact is streamed and never held in memory.
func formAround(release proto.Release) (form, error) {
	var buffer bytes.Buffer
	writer := multipart.NewWriter(&buffer)
	fields := [][2]string{
		{proto.FieldName, release.Name}, {proto.FieldVersion, release.Version}, {proto.FieldTarget, release.Target},
		{proto.FieldSHA256, release.SHA256}, {proto.FieldSize, strconv.FormatInt(release.Size, 10)},
		{proto.FieldDescription, release.Description}, {proto.FieldSignature, release.Signature}, {proto.FieldKeyID, release.KeyID},
	}
	for _, field := range fields {
		if err := writer.WriteField(field[0], field[1]); err != nil {
			return form{}, err
		}
	}
	if _, err := writer.CreateFormFile(proto.FieldArtifact, "artifact"); err != nil {
		return form{}, err
	}
	before := bytes.Clone(buffer.Bytes())
	buffer.Reset()
	if err := writer.Close(); err != nil {
		return form{}, err
	}
	return form{before: before, after: bytes.Clone(buffer.Bytes()), contentType: writer.FormDataContentType()}, nil
}

// hubMessage is the reason in a hub's refusal, made safe to print: the hub
// is not trusted to write to the publisher's terminal either.
func hubMessage(body []byte) string {
	var refusal hubError
	if json.Unmarshal(body, &refusal) != nil {
		return ""
	}
	clean := strings.Map(func(r rune) rune {
		if unicode.IsPrint(r) {
			return r
		}
		return '?'
	}, refusal.Error)
	if len(clean) > maxMessage {
		return clean[:maxMessage]
	}
	return clean
}
