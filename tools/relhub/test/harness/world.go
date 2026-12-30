// SPDX-License-Identifier: MIT

// Package harness stands the whole release hub up for the black-box suites.
package harness

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/hex"
	"fmt"
	"io"
	"mime/multipart"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/diskstore"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/hubhttp"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/installfs"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/keydir"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/localfiles"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/sysclock"
	"mattmierzwinski.com/rio/tools/relhub/internal/api"
	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/publisher"
)

// Target is the board's architecture in every world.
const Target = "riscv64"

// Options change a world from its defaults.
type Options struct {
	MaxArtifact int64
	Limits      api.Limits
	Timeout     time.Duration
}

// Log keeps what the hub logged.
type Log struct {
	mu    sync.Mutex
	lines []string
}

// Printf implements api.Logger.
func (l *Log) Printf(format string, arguments ...any) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.lines = append(l.lines, fmt.Sprintf(format, arguments...))
}

// Text is everything logged so far.
func (l *Log) Text() string {
	l.mu.Lock()
	defer l.mu.Unlock()
	return strings.Join(l.lines, "\n")
}

// World is a hub, a publisher and a board.
type World struct {
	T          *testing.T
	Options    Options
	HubURL     string
	HubData    string
	HubLog     *Log
	Private    ed25519.PrivateKey
	KeyPath    string
	TokenPath  string
	Token      string
	Publisher  publisher.Service
	BoardKeys  string
	BoardRoot  string
	BoardState string
	Board      client.Service
}

// New is a world whose hub and board both trust the publisher's key.
func New(t *testing.T, options Options) *World {
	t.Helper()
	options = withDefaults(options)
	w := &World{T: t, Options: options, HubLog: &Log{}}
	w.makePublisher()
	w.startHub()
	w.BoardKeys, w.BoardRoot, w.BoardState = w.dir("board-keys"), w.dir("board-bin"), filepath.Join(t.TempDir(), "board-state")
	w.Trust(w.BoardKeys, w.Private.Public().(ed25519.PublicKey))
	w.Board = w.BoardFor(w.HubURL)
	uploader, err := hubhttp.NewUploader(w.HubURL, hubhttp.Options{Timeout: options.Timeout, MaxIndex: 1 << 20})
	w.must(err)
	w.Publisher = publisher.New(publisher.Ports{
		Secrets: localfiles.Secrets(), KeyWriter: localfiles.KeyWriter(), Artifacts: localfiles.Artifacts(), Uploader: uploader,
	})
	return w
}

// withDefaults fills the options a test did not set.
func withDefaults(options Options) Options {
	if options.MaxArtifact == 0 {
		options.MaxArtifact = 1 << 20
	}
	if options.Limits == (api.Limits{}) {
		options.Limits = api.DefaultLimits()
	}
	if options.Timeout == 0 {
		options.Timeout = 10 * time.Second
	}
	return options
}

func (w *World) must(err error) {
	w.T.Helper()
	if err != nil {
		w.T.Fatal(err)
	}
}

// dir is a new directory of the world's.
func (w *World) dir(name string) string {
	path := filepath.Join(w.T.TempDir(), name)
	w.must(os.MkdirAll(path, 0o750))
	return path
}

// newToken is a publish token made for one world, so that none is written in
// the tree. Its prefix keeps it in lower-case letters, which the suites that
// try the token in another case rely on.
func (w *World) newToken() string {
	random := make([]byte, 16)
	_, err := rand.Read(random)
	w.must(err)
	return "world-publish-token-" + hex.EncodeToString(random)
}

// makePublisher makes the publisher's key and token files.
func (w *World) makePublisher() {
	w.Token = w.newToken()
	_, private, err := ed25519.GenerateKey(nil)
	w.must(err)
	home := w.dir("publisher")
	w.Private, w.KeyPath, w.TokenPath = private, filepath.Join(home, "release.key"), filepath.Join(home, "token")
	w.must(os.WriteFile(w.KeyPath, keys.FormatPrivate(private), 0o600))
	w.must(os.WriteFile(w.TokenPath, []byte(w.Token+"\n"), 0o600))
}

// PrivateKeyText is the private key as its file holds it: what must never
// appear in a log, an error or an answer.
func (w *World) PrivateKeyText() string {
	return strings.TrimSpace(string(keys.FormatPrivate(w.Private)))
}

// Trust installs a public key into a key directory.
func (w *World) Trust(dir string, public ed25519.PublicKey) {
	w.must(os.WriteFile(filepath.Join(dir, keys.ID(public)+".pub"), keys.FormatPublic(public), 0o600))
}

// startHub starts the real hub on a loopback socket.
func (w *World) startHub() {
	hubKeys := w.dir("hub-keys")
	w.Trust(hubKeys, w.Private.Public().(ed25519.PublicKey))
	w.HubData = w.dir("hub-data")
	ring, err := keydir.Load(hubKeys)
	w.must(err)
	store, err := diskstore.New(w.HubData)
	w.must(err)
	gate, err := api.NewTokenGate([]byte(w.Token))
	w.must(err)
	service := hub.New(store, ring, sysclock.New(), w.Options.MaxArtifact)
	handler := api.New(service, gate, w.HubLog, api.Config{MaxArtifact: w.Options.MaxArtifact})
	server := httptest.NewUnstartedServer(nil)
	server.Config = api.Server(handler, w.Options.Limits)
	server.Start()
	w.T.Cleanup(server.Close)
	w.HubURL = server.URL
}

// BoardFor is the board's client pointed at a hub, the real one or a liar.
func (w *World) BoardFor(hubURL string) client.Service {
	reader, err := hubhttp.NewHub(hubURL, hubhttp.Options{Timeout: w.Options.Timeout, MaxIndex: 1 << 20})
	w.must(err)
	ring, err := keydir.Load(w.BoardKeys)
	w.must(err)
	ports := client.Ports{Hub: reader, Ring: ring, Files: installfs.Programs(w.BoardRoot), State: installfs.State(w.BoardState), Clock: sysclock.New()}
	return client.New(ports, Target)
}

// Publish releases body as name/version through relsign's own core.
func (w *World) Publish(name, version, description string, body []byte) (proto.Release, error) {
	artifact := filepath.Join(w.T.TempDir(), "artifact")
	w.must(os.WriteFile(artifact, body, 0o600))
	request := publisher.Request{Name: name, Version: version, Target: Target, File: artifact, Description: description}
	return w.Publisher.Publish(context.Background(), w.KeyPath, w.TokenPath, request)
}

// MustPublish is Publish that may not fail.
func (w *World) MustPublish(name, version, description string, body []byte) proto.Release {
	w.T.Helper()
	release, err := w.Publish(name, version, description, body)
	w.must(err)
	return release
}

// Installed is the content of an installed program, "" when there is none.
func (w *World) Installed(name string) string {
	content, err := os.ReadFile(filepath.Join(w.BoardRoot, name)) // #nosec G304 -- a program under the world's own temporary directory, by the name the test gave
	if err != nil {
		return ""
	}
	return string(content)
}

// Get fetches a path of the hub and returns the status and the body.
func (w *World) Get(path string) (int, string, http.Header) {
	w.T.Helper()
	response, err := http.Get(w.HubURL + path)
	w.must(err)
	defer func() { _ = response.Body.Close() }()
	body, _ := io.ReadAll(response.Body)
	return response.StatusCode, string(body), response.Header
}

// Field is one text field of a hand-made publish form.
type Field struct{ Name, Value string }

// FieldsOf is the form fields of a release, in the order relsign sends them.
func FieldsOf(release proto.Release) []Field {
	return []Field{
		{proto.FieldName, release.Name}, {proto.FieldVersion, release.Version}, {proto.FieldTarget, release.Target},
		{proto.FieldSHA256, release.SHA256}, {proto.FieldSize, fmt.Sprint(release.Size)},
		{proto.FieldDescription, release.Description}, {proto.FieldSignature, release.Signature}, {proto.FieldKeyID, release.KeyID},
	}
}

// PostForm sends a hand-made publish form, as an attacker with (or without)
// the token would, and returns the status and the hub's answer.
func (w *World) PostForm(token string, fields []Field, artifact []byte) (int, string) {
	w.T.Helper()
	var body bytes.Buffer
	form := multipart.NewWriter(&body)
	for _, field := range fields {
		w.must(form.WriteField(field.Name, field.Value))
	}
	part, err := form.CreateFormFile(proto.FieldArtifact, "artifact")
	w.must(err)
	_, _ = part.Write(artifact)
	w.must(form.Close())
	request, err := http.NewRequest(http.MethodPost, w.HubURL+proto.PathPublish, &body)
	w.must(err)
	request.Header.Set("Content-Type", form.FormDataContentType())
	if token != "" {
		request.Header.Set("Authorization", "Bearer "+token)
	}
	response, err := http.DefaultClient.Do(request)
	w.must(err)
	defer func() { _ = response.Body.Close() }()
	answer, _ := io.ReadAll(response.Body)
	return response.StatusCode, string(answer)
}
