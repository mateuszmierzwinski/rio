// SPDX-License-Identifier: MIT

package hubhttp

import (
	"bytes"
	"errors"
	"io"
	"mime"
	"mime/multipart"
	"net/http"
	"net/url"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

var sample = proto.Release{
	Manifest:    manifest.Manifest{Name: "editor", Version: "1.1.5", Target: "riscv64", SHA256: strings.Repeat("ab", 32), Size: 5},
	Description: "An editor",
	Signature:   "c2ln",
	KeyID:       "0123456789abcdef",
}

func TestParseBase(t *testing.T) {
	for _, good := range []string{"http://192.168.86.119:8140", " https://hub.rio.lan/ ", "http://hub.rio.lan/releases"} {
		if _, err := parseBase(good); err != nil {
			t.Errorf("%q: %v", good, err)
		}
	}
}

func TestParseBaseRefuses(t *testing.T) {
	bad := []string{"", "hub.rio.lan", "ftp://hub", "file:///etc/passwd", "http://", "http://user:secret@hub", "http://hub/?a=b", "http://hub/#x", "http://hu b"}
	for _, text := range bad {
		if _, err := parseBase(text); !errors.Is(err, ErrHubURL) {
			t.Errorf("%q: got %v", text, err)
		}
	}
}

func requestTo(address string) *http.Request {
	parsed, _ := url.Parse(address)
	return &http.Request{URL: parsed}
}

func TestSameHub(t *testing.T) {
	via := []*http.Request{requestTo("http://hub:8140/api/index.json")}
	if err := sameHub(requestTo("http://hub:8140/elsewhere"), via); err != nil {
		t.Fatal(err)
	}
}

func TestSameHubRefuses(t *testing.T) {
	first := requestTo("http://hub:8140/api/index.json")
	for _, next := range []string{"http://evil:8140/x", "http://hub:9999/x", "https://hub:8140/x", "http://hub.evil.example/x"} {
		if err := sameHub(requestTo(next), []*http.Request{first}); !errors.Is(err, ErrRedirect) {
			t.Errorf("%s: got %v", next, err)
		}
	}
	if err := sameHub(requestTo("http://hub:8140/x"), []*http.Request{first, first, first, first}); !errors.Is(err, ErrRedirect) {
		t.Errorf("a redirect loop: got %v", err)
	}
}

func TestFormAround(t *testing.T) {
	parts, err := formAround(sample)
	if err != nil {
		t.Fatal(err)
	}
	_, parameters, _ := mime.ParseMediaType(parts.contentType)
	whole := bytes.Join([][]byte{parts.before, []byte("hello"), parts.after}, nil)
	reader := multipart.NewReader(bytes.NewReader(whole), parameters["boundary"])
	seen := map[string]string{}
	for {
		part, err := reader.NextPart()
		if err != nil {
			break
		}
		value, _ := io.ReadAll(part)
		seen[part.FormName()] = string(value)
	}
	if seen[proto.FieldName] != "editor" || seen[proto.FieldSize] != "5" || seen[proto.FieldArtifact] != "hello" || len(seen) != 9 {
		t.Fatalf("the form reads back as %v", seen)
	}
}

func TestFormAroundKeepsOddDescriptionsInsideTheirField(t *testing.T) {
	odd := sample
	odd.Description = "line\r\n--boundary\r\nContent-Disposition: form-data; name=\"name\"\r\n\r\nshell"
	parts, err := formAround(odd)
	if err != nil {
		t.Fatal(err)
	}
	_, parameters, _ := mime.ParseMediaType(parts.contentType)
	reader := multipart.NewReader(bytes.NewReader(append(parts.before, parts.after...)), parameters["boundary"])
	first, _ := reader.NextPart()
	value, _ := io.ReadAll(first)
	if first.FormName() != proto.FieldName || string(value) != "editor" {
		t.Fatalf("the name field became %q", value)
	}
}

func TestHubMessage(t *testing.T) {
	if got := hubMessage([]byte(`{"error":"hub: this version is already published"}`)); got != "hub: this version is already published" {
		t.Fatalf("got %q", got)
	}
}

func TestHubMessageIsMadeSafe(t *testing.T) {
	if got := hubMessage([]byte("<html>502</html>")); got != "" {
		t.Errorf("not JSON: got %q", got)
	}
	if got := hubMessage([]byte(`{"error":"a\u001b[2Jb"}`)); got != "a?[2Jb" {
		t.Errorf("escape: got %q", got)
	}
	if got := hubMessage([]byte(`{"error":"` + strings.Repeat("x", 500) + `"}`)); len(got) != maxMessage {
		t.Errorf("long: got %d bytes", len(got))
	}
}

func BenchmarkParseBase(b *testing.B) {
	for b.Loop() {
		_, _ = parseBase("http://192.168.86.119:8140")
	}
}

func BenchmarkSameHub(b *testing.B) {
	next, via := requestTo("http://hub:8140/x"), []*http.Request{requestTo("http://hub:8140/y")}
	for b.Loop() {
		_ = sameHub(next, via)
	}
}

func BenchmarkFormAround(b *testing.B) {
	for b.Loop() {
		_, _ = formAround(sample)
	}
}

func BenchmarkHubMessage(b *testing.B) {
	body := []byte(`{"error":"hub: this version is already published"}`)
	for b.Loop() {
		hubMessage(body)
	}
}
