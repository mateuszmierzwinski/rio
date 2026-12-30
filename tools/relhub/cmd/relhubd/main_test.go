// SPDX-License-Identifier: MIT

package main

import (
	"context"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/api"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

type notes struct{ lines []string }

func (n *notes) Printf(format string, arguments ...any) {
	n.lines = append(n.lines, fmt.Sprintf(format, arguments...))
}

func chosenIn(t *testing.T) settings {
	t.Helper()
	root := t.TempDir()
	keys := filepath.Join(root, "keys")
	if err := os.Mkdir(keys, 0o755); err != nil {
		t.Fatal(err)
	}
	return settings{addr: "127.0.0.1:0", data: filepath.Join(root, "data"), keys: keys, maxSize: 1024, limits: api.DefaultLimits()}
}

func TestBuildServesAHealthyEmptyHub(t *testing.T) {
	book := &notes{}
	handler, err := build(chosenIn(t), []byte("a-long-publish-token-0123"), book)
	if err != nil {
		t.Fatal(err)
	}
	for path, want := range map[string]string{proto.PathHealth: "ok\n", proto.PathIndex: `{"programs":[]}` + "\n"} {
		recorder := httptest.NewRecorder()
		handler.ServeHTTP(recorder, httptest.NewRequest(http.MethodGet, path, nil))
		if recorder.Code != http.StatusOK || recorder.Body.String() != want {
			t.Errorf("%s: %d %q", path, recorder.Code, recorder.Body.String())
		}
	}
	if said := strings.Join(book.lines, "\n"); strings.Contains(said, "a-long-publish-token") || !strings.Contains(said, "0 trusted") {
		t.Fatalf("start-up lines: %q", said)
	}
}

func TestBuildRefusesBadSettings(t *testing.T) {
	spoil := map[string]func(*settings){
		"allow": func(s *settings) { s.allow = "not-a-network" },
		"keys":  func(s *settings) { s.keys = filepath.Join(s.keys, "absent") },
		"data":  func(s *settings) { s.data = "/proc/relhub-cannot-be-made" },
	}
	for name, change := range spoil {
		chosen := chosenIn(t)
		change(&chosen)
		if _, err := build(chosen, nil, &notes{}); err == nil {
			t.Errorf("%s: a bad setting was accepted", name)
		}
	}
	if _, err := build(chosenIn(t), []byte("short"), &notes{}); !errors.Is(err, api.ErrWeakToken) {
		t.Errorf("weak token: got %v", err)
	}
}

func TestTakeTokenRemovesItFromTheEnvironment(t *testing.T) {
	t.Setenv(tokenVariable, "a-long-publish-token-0123")
	if got := takeToken(); string(got) != "a-long-publish-token-0123" {
		t.Fatalf("got %q", got)
	}
	if _, still := os.LookupEnv(tokenVariable); still {
		t.Fatal("the token is still in the environment")
	}
}

func TestFromFlags(t *testing.T) {
	if _, err := fromFlags(); !errors.Is(err, errRequired) {
		t.Fatalf("got %v", err)
	}
	*data, *keysDir = "/d", "/k"
	defer func() { *data, *keysDir = "", "" }()
	chosen, err := fromFlags()
	if err != nil || chosen.addr != "127.0.0.1:8140" || chosen.maxSize != 64<<20 || chosen.limits.Read != 5*time.Minute {
		t.Fatalf("got %+v, %v", chosen, err)
	}
}

func TestServeAnswersUntilItIsStopped(t *testing.T) {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	ctx, stop := context.WithCancel(context.Background())
	done := make(chan error, 1)
	handler := http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { _, _ = io.WriteString(w, "ok") })
	go func() { done <- serve(ctx, listener, handler, api.DefaultLimits()) }()
	response, err := http.Get("http://" + listener.Addr().String() + "/")
	if err != nil {
		t.Fatal(err)
	}
	if err := response.Body.Close(); err != nil {
		t.Fatal(err)
	}
	stop()
	if err := <-done; err != nil {
		t.Fatalf("a clean stop reported %v", err)
	}
}

func TestRunFailsOnAnAddressItCannotListenOn(t *testing.T) {
	chosen := chosenIn(t)
	chosen.addr = "256.0.0.1:1"
	if err := run(context.Background(), chosen, nil2log()); err == nil {
		t.Fatal("listening on an impossible address succeeded")
	}
	chosen.keys = filepath.Join(chosen.keys, "absent")
	if err := run(context.Background(), chosen, nil2log()); err == nil {
		t.Fatal("a missing key directory was accepted")
	}
}

// nil2log is a logger that writes nowhere.
func nil2log() *log.Logger { return log.New(io.Discard, "", 0) }
