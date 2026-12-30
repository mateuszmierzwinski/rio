// SPDX-License-Identifier: MIT

package harness

import (
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// Sign is a release of body, correctly signed by private: what a publisher
// (or a thief of a key) can make.
func Sign(private ed25519.PrivateKey, name, version, target string, body []byte) proto.Release {
	sum := sha256.Sum256(body)
	m := manifest.Manifest{Name: name, Version: version, Target: target, SHA256: hex.EncodeToString(sum[:]), Size: int64(len(body))}
	return proto.Release{
		Manifest:    m,
		Description: "a program",
		Published:   1798000000,
		Signature:   keys.EncodeSignature(manifest.Sign(private, m)),
		KeyID:       keys.ID(private.Public().(ed25519.PublicKey)),
	}
}

// Liar is a hub under an attacker's control: it serves whatever index and
// whatever bodies it was given, by exact path.
type Liar struct {
	Index  proto.Index
	Bodies map[string]http.HandlerFunc
	Asked  []string
}

// Offer lists a release under a program name of the liar's choosing and
// serves body at the path the client will ask for it.
func (l *Liar) Offer(under string, release proto.Release, body []byte) {
	l.Index.Programs = append(l.Index.Programs, proto.Program{Name: under, Releases: []proto.Release{release}})
	l.Bodies[proto.DownloadPath(release.Manifest)] = func(w http.ResponseWriter, _ *http.Request) { _, _ = w.Write(body) }
}

// ServeHTTP implements http.Handler.
func (l *Liar) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	l.Asked = append(l.Asked, r.URL.Path)
	if serve, ok := l.Bodies[r.URL.Path]; ok {
		serve(w, r)
		return
	}
	if r.URL.Path == proto.PathIndex {
		_ = json.NewEncoder(w).Encode(l.Index)
		return
	}
	http.NotFound(w, r)
}

// NewLiar starts a hostile hub and returns it with its address.
func NewLiar(t *testing.T) (*Liar, string) {
	t.Helper()
	liar := &Liar{Bodies: map[string]http.HandlerFunc{}}
	server := httptest.NewServer(liar)
	t.Cleanup(server.Close)
	return liar, server.URL
}
