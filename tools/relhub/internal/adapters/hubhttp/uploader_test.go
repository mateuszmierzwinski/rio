// SPDX-License-Identifier: MIT

package hubhttp

import (
	"errors"
	"io"
	"net/http"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// formOf reads every part of a publish form.
func formOf(r *http.Request) map[string]string {
	seen := map[string]string{}
	reader, err := r.MultipartReader()
	if err != nil {
		return seen
	}
	for {
		part, err := reader.NextPart()
		if err != nil {
			return seen
		}
		value, _ := io.ReadAll(part)
		seen[part.FormName()] = string(value)
	}
}

func TestPublishSendsTheFormAndTheToken(t *testing.T) {
	var authorization string
	var length int64
	var seen map[string]string
	base := serve(t, func(w http.ResponseWriter, r *http.Request) {
		authorization, length, seen = r.Header.Get("Authorization"), r.ContentLength, formOf(r)
		w.WriteHeader(http.StatusCreated)
	})
	uploader, err := NewUploader(base, options())
	if err != nil {
		t.Fatal(err)
	}
	if err := uploader.Publish(ctx, []byte("the-token"), sample, strings.NewReader("hello")); err != nil {
		t.Fatal(err)
	}
	if authorization != "Bearer the-token" || seen[proto.FieldName] != "editor" || seen[proto.FieldArtifact] != "hello" || length <= 5 {
		t.Fatalf("the hub received %q, %v, %d bytes", authorization, seen, length)
	}
}

func TestPublishReportsTheHubsReasonAndNeverTheToken(t *testing.T) {
	base := serve(t, func(w http.ResponseWriter, _ *http.Request) {
		w.WriteHeader(http.StatusConflict)
		_, _ = io.WriteString(w, `{"error":"hub: this version is already published"}`)
	})
	uploader, _ := NewUploader(base, options())
	err := uploader.Publish(ctx, []byte("the-secret-token"), sample, strings.NewReader("hello"))
	if !errors.Is(err, ErrStatus) || !strings.Contains(err.Error(), "409") || !strings.Contains(err.Error(), "already published") {
		t.Fatalf("got %v", err)
	}
	if strings.Contains(err.Error(), "the-secret-token") {
		t.Fatal("the token is in the error")
	}
}

func TestPublishToAnUnreachableHubDoesNotLeakTheToken(t *testing.T) {
	uploader, _ := NewUploader("http://127.0.0.1:1", options())
	err := uploader.Publish(ctx, []byte("the-secret-token"), sample, strings.NewReader("hello"))
	if err == nil || strings.Contains(err.Error(), "the-secret-token") {
		t.Fatalf("got %v", err)
	}
}
