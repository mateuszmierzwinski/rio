// SPDX-License-Identifier: MIT

package main

import (
	"bytes"
	"context"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/client"
)

var ctx = context.Background()

// fakeService remembers what it was asked.
type fakeService struct {
	asked string
	err   error
}

func (f *fakeService) List(context.Context) ([]client.Row, error) {
	f.asked = "list"
	return []client.Row{{Name: "editor", Available: "1.1.5"}}, f.err
}

func (f *fakeService) Install(_ context.Context, name string, force bool) (client.Result, error) {
	f.asked = "install " + name
	if force {
		f.asked += " forced"
	}
	return client.Result{Name: name, Version: "1.1.5", Outcome: client.OutcomeInstalled}, f.err
}

func (f *fakeService) Update(_ context.Context, names []string, _ bool) ([]client.Result, error) {
	f.asked = "update " + strings.Join(names, ",")
	return []client.Result{{Name: "editor", Version: "1.1.5", Outcome: client.OutcomeCurrent}}, f.err
}

func (f *fakeService) Verify(_ context.Context, name string) (client.Result, error) {
	f.asked = "verify " + name
	return client.Result{Name: name, Version: "1.1.5", Outcome: client.OutcomeVerified}, f.err
}

func TestDispatch(t *testing.T) {
	cases := []struct {
		arguments []string
		force     bool
		asked     string
		printed   string
	}{
		{[]string{"list"}, false, "list", "editor"},
		{[]string{"install", "editor"}, true, "install editor forced", "editor: installed 1.1.5"},
		{[]string{"update"}, false, "update ", "editor: up to date 1.1.5"},
		{[]string{"update", "a", "b"}, false, "update a,b", "up to date"},
		{[]string{"verify", "editor"}, false, "verify editor", "editor: verified 1.1.5"},
	}
	for _, c := range cases {
		service, out := &fakeService{}, &bytes.Buffer{}
		if err := dispatch(ctx, service, c.arguments, c.force, out); err != nil {
			t.Errorf("%v: %v", c.arguments, err)
		}
		if service.asked != c.asked || !strings.Contains(out.String(), c.printed) {
			t.Errorf("%v: asked %q, printed %q", c.arguments, service.asked, out.String())
		}
	}
}

func TestDispatchPassesFailuresOn(t *testing.T) {
	for _, arguments := range [][]string{{"list"}, {"install", "editor"}, {"update"}, {"verify", "editor"}} {
		service := &fakeService{err: errors.New("refused")}
		if err := dispatch(ctx, service, arguments, false, &bytes.Buffer{}); err == nil {
			t.Errorf("%v: the failure was lost", arguments)
		}
	}
}

func TestCheckArguments(t *testing.T) {
	for _, good := range [][]string{{"list"}, {"install", "editor"}, {"verify", "editor"}, {"update"}, {"update", "a", "b"}} {
		if err := checkArguments(good); err != nil {
			t.Errorf("%v: %v", good, err)
		}
	}
	for _, bad := range [][]string{nil, {"remove", "editor"}, {"list", "x"}, {"install"}, {"install", "a", "b"}, {"verify"}} {
		if err := checkArguments(bad); !errors.Is(err, errUsage) {
			t.Errorf("%v: got %v", bad, err)
		}
	}
}

func writeConf(t *testing.T, text string) string {
	t.Helper()
	path := filepath.Join(t.TempDir(), "hub.conf")
	if err := os.WriteFile(path, []byte(text), 0o644); err != nil {
		t.Fatal(err)
	}
	return path
}

func TestWire(t *testing.T) {
	dir := t.TempDir()
	conf := writeConf(t, "hub = http://127.0.0.1:1\nkeys = "+dir+"\nroot = "+dir+"\nstate = "+dir+"\n")
	service, err := wire(conf, time.Second)
	if err != nil || service == nil {
		t.Fatalf("got %v, %v", service, err)
	}
	if _, err := service.List(ctx); err == nil {
		t.Fatal("a hub nobody listens on answered")
	}
}

func TestWireRefuses(t *testing.T) {
	dir := t.TempDir()
	cases := map[string]string{
		"no hub":   "root = " + dir + "\n",
		"no keys":  "hub = http://127.0.0.1:1\nkeys = " + filepath.Join(dir, "absent") + "\n",
		"bad hub":  "hub = ftp://hub\nkeys = " + dir + "\n",
		"bad line": "hub\n",
	}
	for name, text := range cases {
		if _, err := wire(writeConf(t, text), time.Second); err == nil {
			t.Errorf("%s: accepted", name)
		}
	}
	if _, err := wire(filepath.Join(dir, "absent.conf"), time.Second); err == nil {
		t.Error("a missing configuration file was accepted")
	}
}

func TestRunChecksTheCommandLineFirst(t *testing.T) {
	if err := run(ctx, []string{"frobnicate"}, &bytes.Buffer{}); !errors.Is(err, errUsage) {
		t.Fatalf("got %v", err)
	}
}
