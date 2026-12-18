package s3

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/xml"
	"errors"
	"io"
	"log/slog"
	"net"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// The test users' keys. The secrets are what the fake Authenticator hands
// out; tests assert they never appear in responses or logs.
const (
	aliceKey    = "AKIAALICE0000000"
	aliceSecret = "alice-secret-wJalrXUtnFEMIK7MDENG"
	bobKey      = "AKIABOB000000000"
	bobSecret   = "bob-secret-bPxRfiCYEXAMPLEKEY"
	testRegion  = "us-east-1"
)

// fakeShare is one share: a directory and each user's permission.
type fakeShare struct {
	dir   string
	perms map[string]fsys.Perm
}

// fakeDirectory is shares.Directory over temporary directories.
type fakeDirectory struct {
	mu     sync.Mutex // protects shares' permissions
	shares map[string]fakeShare
}

// setPerm changes a user's permission on a share while the server runs.
func (d *fakeDirectory) setPerm(share, user string, p fsys.Perm) {
	d.mu.Lock()
	defer d.mu.Unlock()
	d.shares[share].perms[user] = p
}

func (d *fakeDirectory) Shares(_ context.Context, who auth.Principal, _ shares.Protocol) ([]shares.View, error) {
	d.mu.Lock()
	defer d.mu.Unlock()
	var out []shares.View
	for name, s := range d.shares {
		if p := s.perms[who.User]; p > fsys.PermNone {
			out = append(out, shares.View{Name: name, Perm: p})
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out, nil
}

func (d *fakeDirectory) Open(_ context.Context, who auth.Principal, _ shares.Protocol, name string) (fsys.Tree, error) {
	d.mu.Lock()
	defer d.mu.Unlock()
	s, ok := d.shares[name]
	if !ok || s.perms[who.User] == fsys.PermNone {
		return nil, shares.ErrNoShare
	}
	return localfs.New(s.dir, s.perms[who.User])
}

func (d *fakeDirectory) Boot(context.Context) (fsys.Tree, error) { return nil, shares.ErrNoShare }

// fakeKey is one access key's owner and secret.
type fakeKey struct {
	user   string
	secret string
}

// fakeAuth is an Authenticator that remembers every secret it handed out
// (to check they were zeroed) and every failure reported.
type fakeAuth struct {
	mu       sync.Mutex
	keys     map[string]fakeKey
	handed   []auth.Secret
	failures []string
	locked   map[string]bool
}

func (a *fakeAuth) Password(context.Context, string, string, string) (auth.Principal, error) {
	return auth.Principal{}, auth.ErrDenied
}

func (a *fakeAuth) S3Key(_ context.Context, key, _ string) (auth.Principal, auth.Secret, error) {
	a.mu.Lock()
	defer a.mu.Unlock()
	if a.locked[key] {
		return auth.Principal{}, nil, auth.ErrLocked
	}
	k, ok := a.keys[key]
	if !ok {
		return auth.Principal{}, nil, auth.ErrDenied
	}
	s := auth.Secret(append([]byte(nil), k.secret...))
	a.handed = append(a.handed, s)
	return auth.Principal{User: k.user}, s, nil
}

func (a *fakeAuth) S3Failed(_ context.Context, key, _ string) {
	a.mu.Lock()
	defer a.mu.Unlock()
	a.failures = append(a.failures, key)
}

// allZeroed reports whether every secret handed out has been zeroed.
func (a *fakeAuth) allZeroed() bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, s := range a.handed {
		for _, b := range s {
			if b != 0 {
				return false
			}
		}
	}
	return true
}

func (a *fakeAuth) failureCount() int {
	a.mu.Lock()
	defer a.mu.Unlock()
	return len(a.failures)
}

// syncBuffer is a log sink safe for the server's goroutines.
type syncBuffer struct {
	mu  sync.Mutex
	buf bytes.Buffer
}

func (b *syncBuffer) Write(p []byte) (int, error) {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.buf.Write(p)
}

func (b *syncBuffer) String() string {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.buf.String()
}

// harness is a real S3 server on 127.0.0.1:0 over localfs shares:
// "photos" (alice rw), "docs" (alice r, bob rw), "bobs" (bob rw).
type harness struct {
	t     testing.TB
	base  string
	host  string
	dir   *fakeDirectory
	auth  *fakeAuth
	logs  *syncBuffer
	roots map[string]string
}

// newHarness starts a server; cfg tweaks the Config first.
func newHarness(t testing.TB, cfg func(*Config)) *harness {
	t.Helper()
	h := &harness{t: t, logs: &syncBuffer{}, roots: map[string]string{}}
	h.dir = &fakeDirectory{shares: map[string]fakeShare{
		"photos": h.share("photos", map[string]fsys.Perm{"alice": fsys.PermWrite}),
		"docs":   h.share("docs", map[string]fsys.Perm{"alice": fsys.PermRead, "bob": fsys.PermWrite}),
		"bobs":   h.share("bobs", map[string]fsys.Perm{"bob": fsys.PermWrite}),
	}}
	h.auth = &fakeAuth{keys: map[string]fakeKey{
		aliceKey: {user: "alice", secret: aliceSecret},
		bobKey:   {user: "bob", secret: bobSecret},
	}, locked: map[string]bool{}}
	c := Config{MinPartSize: 5, MaxObjectSize: 1 << 20, MaxPartSize: 1 << 20}
	if cfg != nil {
		cfg(&c)
	}
	h.start(c)
	return h
}

func (h *harness) share(name string, perms map[string]fsys.Perm) fakeShare {
	dir := filepath.Join(h.t.TempDir(), name)
	if err := os.Mkdir(dir, 0o755); err != nil {
		h.t.Fatal(err)
	}
	h.roots[name] = dir
	return fakeShare{dir: dir, perms: perms}
}

// start serves until the test ends, then checks Serve returned cleanly.
func (h *harness) start(cfg Config) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		h.t.Fatal(err)
	}
	log := slog.New(slog.NewTextHandler(h.logs, &slog.HandlerOptions{Level: slog.LevelDebug}))
	srv := New(cfg, Deps{Directory: h.dir, Auth: h.auth, Log: log})
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1)
	go func() { done <- srv.Serve(ctx, ln) }()
	h.host = ln.Addr().String()
	h.base = "http://" + h.host
	h.t.Cleanup(func() {
		cancel()
		if err := <-done; err != nil {
			h.t.Errorf("Serve: %v", err)
		}
	})
}

// file is a share file's content on disk ("" and false when missing).
func (h *harness) file(share, name string) (string, bool) {
	b, err := os.ReadFile(filepath.Join(h.roots[share], name))
	return string(b), err == nil
}

// writeFile puts a file into a share directly (as another protocol would).
func (h *harness) writeFile(share, name, content string) {
	p := filepath.Join(h.roots[share], name)
	if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
		h.t.Fatal(err)
	}
	if err := os.WriteFile(p, []byte(content), 0o644); err != nil {
		h.t.Fatal(err)
	}
}

// signOpts varies how a test request is signed.
type signOpts struct {
	payload  string      // x-amz-content-sha256; "" = SHA-256 of the body
	when     time.Time   // signing time; zero = now
	region   string      // "" = testRegion
	service  string      // "" = "s3"
	host     string      // the host signed; "" = the server's
	key      string      // access key; "" = alice
	secret   string      // secret; "" = alice's
	extra    []string    // further headers to sign (lower case)
	unsigned http.Header // headers added after signing
	mutate   func(*http.Request)
	noSign   bool
}

func (o signOpts) keyPair() (string, string) {
	if o.key == "" {
		return aliceKey, aliceSecret
	}
	return o.key, o.secret
}

func (o signOpts) scope(t time.Time) authScope {
	key, _ := o.keyPair()
	return authScope{AccessKey: key, Date: t.Format("20060102"), Region: orDefault(o.region, testRegion), Service: orDefault(o.service, "s3")}
}

// rawPath is a key path as a client puts it on the wire.
func rawPath(path string) string { return uriEncode(path, false) }

// newSigned builds a request header-signed with SigV4 the way the AWS SDKs
// do, and answers it with its signature (the seed of a chunked body).
func (h *harness) newSigned(method, path string, q url.Values, body []byte, hdr http.Header, o signOpts) (*http.Request, string) {
	h.t.Helper()
	u := h.base + rawPath(path)
	if len(q) > 0 {
		u += "?" + canonicalQuery(q, "")
	}
	req, err := http.NewRequest(method, u, bytes.NewReader(body))
	if err != nil {
		h.t.Fatal(err)
	}
	for k, vs := range hdr {
		req.Header[k] = vs
	}
	if o.noSign {
		return req, ""
	}
	sig := h.sign(req, path, q, body, o)
	for k, vs := range o.unsigned {
		req.Header[http.CanonicalHeaderKey(k)] = vs
	}
	if o.mutate != nil {
		o.mutate(req)
	}
	return req, sig
}

// sign adds x-amz-date, x-amz-content-sha256 and Authorization.
func (h *harness) sign(req *http.Request, path string, q url.Values, body []byte, o signOpts) string {
	when := o.when
	if when.IsZero() {
		when = time.Now().UTC()
	}
	payload := o.payload
	if payload == "" {
		sum := sha256.Sum256(body)
		payload = hex.EncodeToString(sum[:])
	}
	amzDate := when.UTC().Format(amzDateLayout)
	req.Header.Set("X-Amz-Date", amzDate)
	req.Header.Set("X-Amz-Content-Sha256", payload)
	host := orDefault(o.host, h.host)
	req.Host = host
	signed := h.signedNames(req, o)
	creq := strings.Join([]string{req.Method, uriEncode(path, false), canonicalQuery(q, ""),
		clientCanonicalHeaders(req, host, signed), strings.Join(signed, ";"), payload}, "\n")
	scope := o.scope(when.UTC())
	_, secret := o.keyPair()
	key := deriveSigningKey([]byte(secret), scope)
	sig := hex.EncodeToString(hmacSHA256(key, stringToSign(amzDate, scopeString(scope), creq)))
	req.Header.Set("Authorization", authAlgorithm+" Credential="+scope.AccessKey+"/"+scopeString(scope)+
		", SignedHeaders="+strings.Join(signed, ";")+", Signature="+sig)
	return sig
}

// signedNames is host, every x-amz-* header and the extras, sorted.
func (h *harness) signedNames(req *http.Request, o signOpts) []string {
	set := map[string]bool{"host": true}
	for k := range req.Header {
		if lk := strings.ToLower(k); strings.HasPrefix(lk, "x-amz-") {
			set[lk] = true
		}
	}
	for _, e := range o.extra {
		set[e] = true
	}
	names := make([]string, 0, len(set))
	for n := range set {
		names = append(names, n)
	}
	sort.Strings(names)
	return names
}

// clientCanonicalHeaders is the canonical header block as a client builds
// it from the request it is about to send.
func clientCanonicalHeaders(req *http.Request, host string, names []string) string {
	var b strings.Builder
	for _, n := range names {
		v := host
		switch n {
		case "host":
		case "content-length":
			v = strconv.FormatInt(req.ContentLength, 10)
		default:
			v = trimHeaderValue(strings.Join(req.Header.Values(n), ","))
		}
		b.WriteString(n + ":" + v + "\n")
	}
	return b.String()
}

// do sends a signed request and answers status, body and headers.
func (h *harness) do(method, path string, q url.Values, body []byte, hdr http.Header, o signOpts) (int, []byte, http.Header) {
	h.t.Helper()
	req, _ := h.newSigned(method, path, q, body, hdr, o)
	return h.send(req)
}

func (h *harness) send(req *http.Request) (int, []byte, http.Header) {
	h.t.Helper()
	resp, err := http.DefaultTransport.RoundTrip(req)
	if err != nil {
		h.t.Fatalf("%s %s: %v", req.Method, req.URL, err)
	}
	defer closeQuietly(resp.Body)
	b, _ := io.ReadAll(resp.Body)
	return resp.StatusCode, b, resp.Header
}

// presign is a presigned URL for path, valid expires seconds from when.
func (h *harness) presign(method, path string, q url.Values, expires string, o signOpts) string {
	when := o.when
	if when.IsZero() {
		when = time.Now().UTC()
	}
	scope := o.scope(when.UTC())
	amzDate := when.UTC().Format(amzDateLayout)
	pq := url.Values{}
	for k, v := range q {
		pq[k] = v
	}
	pq.Set("X-Amz-Algorithm", authAlgorithm)
	pq.Set("X-Amz-Credential", scope.AccessKey+"/"+scopeString(scope))
	pq.Set("X-Amz-Date", amzDate)
	pq.Set("X-Amz-Expires", expires)
	pq.Set("X-Amz-SignedHeaders", "host")
	creq := strings.Join([]string{method, uriEncode(path, false), canonicalQuery(pq, ""),
		"host:" + orDefault(o.host, h.host) + "\n", "host", unsignedPayload}, "\n")
	_, secret := o.keyPair()
	key := deriveSigningKey([]byte(secret), scope)
	pq.Set(presignSignatureParam, hex.EncodeToString(hmacSHA256(key, stringToSign(amzDate, scopeString(scope), creq))))
	return h.base + rawPath(path) + "?" + canonicalQuery(pq, "")
}

// get fetches a presigned (or any unsigned) URL.
func (h *harness) get(method, u string, hdr http.Header) (int, []byte, http.Header) {
	h.t.Helper()
	req, err := http.NewRequest(method, u, nil)
	if err != nil {
		h.t.Fatal(err)
	}
	for k, vs := range hdr {
		req.Header[k] = vs
	}
	return h.send(req)
}

// errorCode is an S3 error body's Code ("" when it is not one).
func errorCode(body []byte) string {
	var e ErrorResponse
	if xml.Unmarshal(body, &e) != nil {
		return ""
	}
	return e.Code
}

// mustStatus fails the test unless the status (and S3 code) match.
func mustStatus(t *testing.T, what string, status int, body []byte, want int, code string) {
	t.Helper()
	if status != want || (code != "" && errorCode(body) != code) {
		t.Fatalf("%s: status %d code %q body %s; want %d %s", what, status, errorCode(body), body, want, code)
	}
}

// chunkedBody encodes data as aws-chunked with chunk signatures chained
// from seed, as the SDKs stream an upload.
func chunkedBody(data []byte, chunk int, seed string, key []byte, amzDate, scope string) []byte {
	st := &signingState{key: key, amzDate: amzDate, scope: scope, prevSig: seed}
	var out bytes.Buffer
	for off := 0; ; off += chunk {
		start := min(off, len(data))
		part := data[start:min(start+chunk, len(data))]
		sum := sha256.Sum256(part)
		sig := hex.EncodeToString(hmacSHA256(st.key, chunkStringToSign(st, hex.EncodeToString(sum[:]))))
		st.prevSig = sig
		out.WriteString(strconv.FormatInt(int64(len(part)), 16) + ";chunk-signature=" + sig + "\r\n")
		out.Write(part)
		out.WriteString("\r\n")
		if len(part) == 0 {
			return out.Bytes()
		}
	}
}

// errIsS3 reports whether err is (or wraps) the S3 error want.
func errIsS3(err error, want *s3Error) bool {
	var se *s3Error
	return errors.As(err, &se) && se.Code == want.Code
}

// aliceWho is alice as the Directory sees her.
func aliceWho() auth.Principal { return auth.Principal{User: "alice"} }
