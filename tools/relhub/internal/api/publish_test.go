// SPDX-License-Identifier: MIT

package api

import (
	"bytes"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

func TestPublishHandsTheFormToTheCore(t *testing.T) {
	r := newRig(t, goodToken, Config{})
	answer := r.do(publishRequest(goodToken, goodFields(), []byte("hello")))
	if answer.Code != http.StatusCreated {
		t.Fatalf("got %d %s", answer.Code, answer.Body.String())
	}
	got := r.service.submitted[0]
	if got.Manifest.Name != "editor" || got.Manifest.Version != "1.1.6" || got.Manifest.Size != 5 || got.Description != "An editor" ||
		got.KeyID != "0123456789abcdef" || len(got.Signature) != 64 || string(r.service.received) != "hello" {
		t.Fatalf("submission: %+v, body %q", got, r.service.received)
	}
	if !strings.Contains(r.log.text(), "published editor 1.1.6") {
		t.Fatal("the publish was not logged")
	}
}

func TestPublishNeedsTheToken(t *testing.T) {
	r := newRig(t, goodToken, Config{})
	for _, token := range []string{"", "wrong-token-wrong-token", goodToken + "x", goodToken[:len(goodToken)-1]} {
		answer := r.do(publishRequest(token, goodFields(), []byte("hello")))
		if answer.Code != http.StatusUnauthorized || answer.Header().Get("WWW-Authenticate") != "Bearer" {
			t.Errorf("token %q: got %d", token, answer.Code)
		}
	}
	basic := publishRequest("", goodFields(), []byte("hello"))
	basic.Header.Set("Authorization", "Basic "+goodToken)
	if code := r.do(basic).Code; code != http.StatusUnauthorized {
		t.Errorf("Basic: got %d", code)
	}
	if len(r.service.submitted) != 0 {
		t.Fatal("an unauthorised publish reached the core")
	}
}

func TestPublishIsOffWithoutAToken(t *testing.T) {
	r := newRig(t, "", Config{})
	for _, token := range []string{"", goodToken} {
		if code := r.do(publishRequest(token, goodFields(), []byte("hello"))).Code; code != http.StatusForbidden {
			t.Errorf("token %q: got %d", token, code)
		}
	}
}

// changed is the good form with one field's value replaced.
func changed(name, value string) []field {
	fields := goodFields()
	for i := range fields {
		if fields[i].name == name {
			fields[i].value = value
		}
	}
	return fields
}

func TestPublishRefusesMalformedForms(t *testing.T) {
	r := newRig(t, goodToken, Config{})
	var many []field
	for i := range maxFields + 2 {
		many = append(many, field{"f" + string(rune('a'+i)), "v"})
	}
	plain := httptest.NewRequest(http.MethodPost, proto.PathPublish, strings.NewReader("name=editor"))
	plain.Header.Set("Authorization", "Bearer "+goodToken)
	requests := map[string]*http.Request{
		"no artifact":   publishRequest(goodToken, goodFields(), nil),
		"long field":    publishRequest(goodToken, changed(proto.FieldDescription, strings.Repeat("x", maxField+1)), []byte("hello")),
		"many fields":   publishRequest(goodToken, many, []byte("hello")),
		"bad size":      publishRequest(goodToken, changed(proto.FieldSize, "five"), []byte("hello")),
		"bad signature": publishRequest(goodToken, changed(proto.FieldSignature, "!!"), []byte("hello")),
		"not multipart": plain,
	}
	for name, request := range requests {
		if code := r.do(request).Code; code != http.StatusBadRequest {
			t.Errorf("%s: got %d", name, code)
		}
	}
	if len(r.service.submitted) != 0 {
		t.Fatal("a malformed form reached the core")
	}
}

func TestPublishBoundsTheWholeRequest(t *testing.T) {
	r := newRig(t, goodToken, Config{MaxArtifact: 1024})
	answer := r.do(publishRequest(goodToken, goodFields(), bytes.Repeat([]byte{1}, 1024+formOverhead+4096)))
	if answer.Code != http.StatusRequestEntityTooLarge {
		t.Fatalf("got %d %s", answer.Code, answer.Body.String())
	}
}

func TestPublishTellsTheCoresRefusal(t *testing.T) {
	r := newRig(t, goodToken, Config{})
	r.service.err = hub.ErrExists
	answer := r.do(publishRequest(goodToken, goodFields(), []byte("hello")))
	if answer.Code != http.StatusConflict || !strings.Contains(answer.Body.String(), "already published") {
		t.Fatalf("got %d %s", answer.Code, answer.Body.String())
	}
	if strings.Contains(r.log.text(), goodToken) {
		t.Fatal("the token is in the log")
	}
}

func TestATruncatedUploadIsTheCallersFault(t *testing.T) {
	r := newRig(t, goodToken, Config{})
	whole := publishRequest(goodToken, goodFields(), bytes.Repeat([]byte{1}, 4096))
	sent, _ := io.ReadAll(whole.Body)
	cut := httptest.NewRequest(http.MethodPost, proto.PathPublish, bytes.NewReader(sent[:2000]))
	cut.Header = whole.Header
	if code := r.do(cut).Code; code != http.StatusBadRequest {
		t.Fatalf("got %d", code)
	}
}
