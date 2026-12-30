// SPDX-License-Identifier: MIT

package cve

import (
	"bytes"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/test/harness"
)

// transcript is everything anybody was told during an attack.
type transcript struct{ said []string }

// note records an answer and, when there is one, an error's text.
func (r *transcript) note(text string, err error) {
	r.said = append(r.said, text)
	if err != nil {
		r.said = append(r.said, err.Error())
	}
}

// publisherSays records what relsign's core reports for a success and for
// each kind of refusal.
func publisherSays(w *harness.World, record *transcript, body []byte) {
	_, err := w.Publish("editor", "1.1.5", "An editor", body)
	record.note("", err)
	_, err = w.Publish("editor", "1.1.5", "An editor", body)
	record.note("", err)
	_, err = w.Publish("Bad Name", "1.1", "x", body)
	record.note("", err)
	_, err = w.Publish("editor", "1.1.6", "too large", bytes.Repeat([]byte("L"), 8192))
	record.note("", err)
}

// hubSays records the hub's answers, headers included, to refused uploads
// and to every page asked for with the token in the URL.
func hubSays(w *harness.World, record *transcript, release proto.Release) {
	for _, token := range []string{"", "wrong", w.Token} {
		_, answer := w.PostForm(token, harness.FieldsOf(release), []byte("not the signed bytes"))
		record.note(answer, nil)
	}
	for _, path := range []string{"/", "/p/editor", proto.PathIndex, proto.PathHealth, "/nowhere", "/dl/editor/9.9.9/riscv64"} {
		_, answer, header := w.Get(path + "?token=" + w.Token)
		record.note(answer, nil)
		for name, values := range header {
			record.note(name+": "+strings.Join(values, ","), nil)
		}
	}
}

// hubKeeps records the hub's log and every file in its data directory.
func hubKeeps(t *testing.T, w *harness.World, record *transcript) {
	record.note(w.HubLog.Text(), nil)
	for _, file := range filesUnder(t, w.HubData) {
		content, _ := os.ReadFile(filepath.Join(w.HubData, file))
		record.note(string(content), nil)
	}
}

// The token and the private key appear in no log line, no error string, no
// answer and no file of the hub, across successes and every kind of refusal.
func TestTokensAndKeysNeverLeak(t *testing.T) {
	w := harness.New(t, harness.Options{MaxArtifact: 4096})
	record := &transcript{}
	release, body := goodRelease(w, "editor", "1.1.5")
	publisherSays(w, record, body)
	hubSays(w, record, release)
	_, err := w.Board.Install(ctx, "nothing", false)
	record.note("", err)
	_, err = w.Board.Verify(ctx, "nothing")
	record.note("", err)
	hubKeeps(t, w, record)
	everything := strings.Join(record.said, "\n")
	if strings.Contains(everything, w.Token) {
		t.Error("the publish token leaked")
	}
	if strings.Contains(everything, w.PrivateKeyText()) {
		t.Error("the private key leaked")
	}
	if !strings.Contains(w.HubLog.Text(), "published editor 1.1.5") || !strings.Contains(w.HubLog.Text(), "refused") {
		t.Fatalf("the hub's log is not the one this test means to read:\n%s", w.HubLog.Text())
	}
}

// A publisher's errors do not quote the secrets they were made with: a bad
// key file, a key others can read, a hub that is not there.
func TestPublisherErrorsDoNotQuoteSecrets(t *testing.T) {
	w := harness.New(t, harness.Options{})
	secret := w.PrivateKeyText()
	if err := os.WriteFile(w.KeyPath, []byte(secret[:30]+"\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	_, err := w.Publish("editor", "1.1.5", "An editor", []byte("x"))
	if err == nil || strings.Contains(err.Error(), secret[:30]) {
		t.Errorf("a damaged key file: %v", err)
	}
	if err := os.WriteFile(w.KeyPath, []byte(secret+"\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Chmod(w.TokenPath, 0o644); err != nil {
		t.Fatal(err)
	}
	_, err = w.Publish("editor", "1.1.5", "An editor", []byte("x"))
	if err == nil || strings.Contains(err.Error(), w.Token) {
		t.Errorf("a token file others can read: %v", err)
	}
	if status, _, _ := w.Get("/api/index.json"); status != http.StatusOK {
		t.Fatal("the hub stopped answering")
	}
}
