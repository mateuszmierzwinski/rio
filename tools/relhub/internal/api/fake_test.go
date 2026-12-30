// SPDX-License-Identifier: MIT

package api

import (
	"bytes"
	"context"
	"fmt"
	"io"
	"mime/multipart"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

const goodToken = "a-long-publish-token-0123456789"

// fakeService is a hub.Service that holds one index and remembers what was
// published to it.
type fakeService struct {
	index     proto.Index
	artifact  []byte
	err       error
	submitted []hub.Submission
	received  []byte
}

func (f *fakeService) Publish(_ context.Context, submission hub.Submission, body io.Reader) (proto.Release, error) {
	received, err := io.ReadAll(body)
	if err != nil {
		return proto.Release{}, err
	}
	f.submitted, f.received = append(f.submitted, submission), received
	return proto.Release{Manifest: submission.Manifest, KeyID: submission.KeyID}, f.err
}

func (f *fakeService) Index(context.Context) (proto.Index, error) { return f.index, f.err }

func (f *fakeService) Program(_ context.Context, name string) (proto.Program, error) {
	for _, program := range f.index.Programs {
		if program.Name == name {
			return program, f.err
		}
	}
	return proto.Program{}, hub.ErrNotFound
}

func (f *fakeService) Open(_ context.Context, wanted manifest.Manifest) (io.ReadCloser, proto.Release, error) {
	if wanted.Name != "editor" || f.err != nil {
		return nil, proto.Release{}, hub.ErrNotFound
	}
	release := f.index.Programs[0].Releases[0]
	return io.NopCloser(bytes.NewReader(f.artifact)), release, nil
}

// logBook is a Logger that keeps what it was told.
type logBook struct {
	mu    sync.Mutex
	lines []string
}

func (l *logBook) Printf(format string, arguments ...any) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.lines = append(l.lines, fmt.Sprintf(format, arguments...))
}

func (l *logBook) text() string {
	l.mu.Lock()
	defer l.mu.Unlock()
	return strings.Join(l.lines, "\n")
}

func sampleService() *fakeService {
	artifact := []byte("the editor's bytes")
	release := proto.Release{
		Manifest:    manifest.Manifest{Name: "editor", Version: "1.1.5", Target: "riscv64", SHA256: strings.Repeat("ab", 32), Size: int64(len(artifact))},
		Description: `A <script>alert(1)</script> editor & "more"`,
		Published:   1798000000,
		Signature:   "c2ln",
		KeyID:       "0123456789abcdef",
	}
	return &fakeService{artifact: artifact, index: proto.Index{Programs: []proto.Program{{Name: "editor", Releases: []proto.Release{release}}}}}
}

type rig struct {
	service *fakeService
	log     *logBook
	handler http.Handler
}

func newRig(t *testing.T, token string, config Config) rig {
	t.Helper()
	gate, err := NewTokenGate([]byte(token))
	if err != nil {
		t.Fatal(err)
	}
	if config.MaxArtifact == 0 {
		config.MaxArtifact = 1 << 20
	}
	service, book := sampleService(), &logBook{}
	return rig{service: service, log: book, handler: New(service, gate, book, config)}
}

// get asks the handler as this machine would.
func (r rig) get(path string) *httptest.ResponseRecorder {
	return r.do(httptest.NewRequest(http.MethodGet, path, nil))
}

func (r rig) do(request *http.Request) *httptest.ResponseRecorder {
	if request.RemoteAddr == "192.0.2.1:1234" {
		request.RemoteAddr = "127.0.0.1:40000"
	}
	recorder := httptest.NewRecorder()
	r.handler.ServeHTTP(recorder, request)
	return recorder
}

// field is one text field of a publish form.
type field struct{ name, value string }

func goodFields() []field {
	return []field{
		{proto.FieldName, "editor"}, {proto.FieldVersion, "1.1.6"}, {proto.FieldTarget, "riscv64"},
		{proto.FieldSHA256, strings.Repeat("cd", 32)}, {proto.FieldSize, "5"}, {proto.FieldDescription, "An editor"},
		{proto.FieldSignature, keys.EncodeSignature(make([]byte, 64))}, {proto.FieldKeyID, "0123456789abcdef"},
	}
}

// publishRequest is a publish form with those fields and, unless artifact is
// nil, the artifact after them.
func publishRequest(token string, fields []field, artifact []byte) *http.Request {
	var body bytes.Buffer
	form := multipart.NewWriter(&body)
	for _, f := range fields {
		_ = form.WriteField(f.name, f.value)
	}
	if artifact != nil {
		part, _ := form.CreateFormFile(proto.FieldArtifact, "artifact")
		_, _ = part.Write(artifact)
	}
	_ = form.Close()
	request := httptest.NewRequest(http.MethodPost, proto.PathPublish, &body)
	request.Header.Set("Content-Type", form.FormDataContentType())
	if token != "" {
		request.Header.Set("Authorization", "Bearer "+token)
	}
	return request
}
