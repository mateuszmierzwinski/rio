package adb

import (
	"bytes"
	"crypto"
	"crypto/rand"
	"crypto/rsa"
	"encoding/base64"
	"encoding/binary"
	"errors"
	"math/big"
	"strings"
	"testing"
)

// fakePhone is the device's side of the protocol.
type fakePhone struct {
	t        *testing.T
	trusted  *rsa.PublicKey // the key its owner allowed
	allows   bool           // whether its owner allows a new key
	out      []byte         // bytes waiting to be taken
	pending  *message       // a header received, its payload awaited
	token    []byte
	commands []string
	output   string
}

type quiet struct{}

func (quiet) Error() string { return "no answer" }
func (quiet) Silent() bool  { return true }

func (p *fakePhone) say(m message) {
	p.out = append(p.out, encodeHeader(m)...)
	p.out = append(p.out, m.Data...)
}

func decodeKey(text []byte) *rsa.PublicKey {
	raw, err := base64.StdEncoding.DecodeString(strings.SplitN(string(text), " ", 2)[0])
	if err != nil || len(raw) != 524 {
		return nil
	}
	be := make([]byte, 256)
	for i := range be {
		be[i] = raw[8+255-i]
	}
	return &rsa.PublicKey{N: new(big.Int).SetBytes(be), E: int(binary.LittleEndian.Uint32(raw[520:]))}
}

func (p *fakePhone) Send(b []byte) error {
	if p.pending != nil {
		m := *p.pending
		m.Data, p.pending = b, nil
		p.handle(m)
		return nil
	}
	m, length, err := decodeHeader(b)
	if err != nil {
		p.t.Fatalf("the host sent a bad header: %v", err)
	}
	if length != 0 {
		p.pending = &m
		return nil
	}
	p.handle(m)
	return nil
}

func (p *fakePhone) handle(m message) {
	switch {
	case m.Command == cmdCNXN:
		p.token = bytes.Repeat([]byte{7}, tokenBytes)
		p.say(message{Command: cmdAUTH, Arg0: authToken, Data: p.token})
	case m.Command == cmdAUTH && m.Arg0 == authSignature:
		if p.trusted != nil && rsa.VerifyPKCS1v15(p.trusted, crypto.SHA1, p.token, m.Data) == nil {
			p.say(message{Command: cmdCNXN, Arg0: version, Arg1: maxData, Data: []byte("device::ro.product.name=one\x00")})
			return
		}
		p.say(message{Command: cmdAUTH, Arg0: authToken, Data: p.token})
	case m.Command == cmdAUTH && m.Arg0 == authPublicKey:
		if key := decodeKey(m.Data); key != nil && p.allows {
			p.trusted = key
			p.say(message{Command: cmdCNXN, Arg0: version, Arg1: maxData, Data: []byte("device::ro.product.name=one\x00")})
		}
	case m.Command == cmdOPEN:
		p.open(m)
	}
}

func (p *fakePhone) open(m message) {
	command := strings.TrimSuffix(string(m.Data), "\x00")
	p.commands = append(p.commands, command)
	if !strings.HasPrefix(command, "shell:") || p.output == "" {
		p.say(message{Command: cmdCLSE, Arg0: 0, Arg1: m.Arg0})
		return
	}
	p.say(message{Command: cmdOKAY, Arg0: 55, Arg1: m.Arg0})
	p.say(message{Command: cmdWRTE, Arg0: 99, Arg1: 77, Data: []byte("of another stream")})
	for at := 0; at < len(p.output); at += 5 {
		p.say(message{Command: cmdWRTE, Arg0: 55, Arg1: m.Arg0, Data: []byte(p.output[at:min(at+5, len(p.output))])})
	}
	p.say(message{Command: cmdCLSE, Arg0: 55, Arg1: m.Arg0})
}

func (p *fakePhone) Take(max int) ([]byte, error) {
	if len(p.out) == 0 {
		return nil, quiet{}
	}
	n := min(max, len(p.out), 7) // in small pieces, to prove the reassembly
	b := p.out[:n]
	p.out = p.out[n:]
	return b, nil
}

// memSigner is a Signer with its key in memory: a test's.
type memSigner struct{ key *rsa.PrivateKey }

func (s memSigner) Sign(token []byte) ([]byte, error) {
	return rsa.SignPKCS1v15(nil, s.key, crypto.SHA1, token)
}

func (s memSigner) PublicKey() ([]byte, error) {
	return EncodePublicKey(&s.key.PublicKey, "root@rio")
}

func aSigner(t *testing.T) Signer {
	key, err := rsa.GenerateKey(rand.Reader, KeyBits)
	if err != nil {
		t.Fatal(err)
	}
	return memSigner{key}
}

func TestANewComputerIsAllowedOnceAndKnownAfter(t *testing.T) {
	signer := aSigner(t)
	phone := &fakePhone{t: t, allows: true, output: "hello from the phone\n"}
	var notice, out bytes.Buffer
	c := NewClient(phone, signer, &notice)
	banner, err := c.Connect()
	if err != nil || banner != "device::ro.product.name=one" || !strings.Contains(notice.String(), "allow USB debugging") {
		t.Fatalf("the first connection: %q, %v, notice %q", banner, err, notice.String())
	}
	if err := c.Shell("echo hello", &out); err != nil || out.String() != "hello from the phone\n" {
		t.Fatalf("shell: %q, %v", out.String(), err)
	}
	if phone.commands[0] != "shell:echo hello" {
		t.Fatalf("the command sent: %q", phone.commands)
	}
	notice.Reset()
	if _, err := NewClient(phone, signer, &notice).Connect(); err != nil || notice.Len() != 0 {
		t.Fatalf("the second connection asked again: %v, %q", err, notice.String())
	}
}

func TestADeviceThatDoesNotLetUsIn(t *testing.T) {
	phone := &fakePhone{t: t}
	if _, err := NewClient(phone, aSigner(t), &bytes.Buffer{}).Connect(); err == nil {
		t.Fatal("let in without the owner's word")
	}
	phone = &fakePhone{t: t, allows: true}
	c := NewClient(phone, aSigner(t), &bytes.Buffer{})
	if _, err := c.Connect(); err != nil {
		t.Fatal(err)
	}
	if err := c.Shell("anything", &bytes.Buffer{}); !errors.Is(err, ErrClosed) {
		t.Fatalf("a command the device refuses: %v", err)
	}
}

func TestTheKeyAsADeviceStoresIt(t *testing.T) {
	signer := aSigner(t)
	text, err := signer.PublicKey()
	if err != nil || !bytes.HasSuffix(text, []byte(" root@rio\x00")) {
		t.Fatalf("the key: %v, %q", err, text[len(text)-12:])
	}
	raw, _ := base64.StdEncoding.DecodeString(strings.SplitN(string(text), " ", 2)[0])
	key := decodeKey(text)
	if len(raw) != 524 || binary.LittleEndian.Uint32(raw) != 64 || key.E != 65537 {
		t.Fatalf("its shape: %d bytes", len(raw))
	}
	n0 := binary.LittleEndian.Uint32(raw[8:])
	if n0*binary.LittleEndian.Uint32(raw[4:]) != 0xffffffff {
		t.Fatalf("n0inv is not -1/n mod 2^32")
	}
	be := make([]byte, 256)
	for i := range be {
		be[i] = raw[264+255-i]
	}
	want := new(big.Int).Lsh(big.NewInt(1), 4096)
	if want.Mod(want, key.N).Cmp(new(big.Int).SetBytes(be)) != 0 {
		t.Fatalf("rr is not 2^4096 mod n")
	}
	signature, err := signer.Sign(bytes.Repeat([]byte{9}, tokenBytes))
	if err != nil || rsa.VerifyPKCS1v15(key, crypto.SHA1, bytes.Repeat([]byte{9}, tokenBytes), signature) != nil {
		t.Fatalf("a signature the stored key does not verify: %v", err)
	}
}

func TestCVEHeadersThatLie(t *testing.T) {
	good := encodeHeader(message{Command: cmdWRTE, Arg0: 1, Arg1: 1, Data: []byte("abc")})
	if _, n, err := decodeHeader(good); err != nil || n != 3 {
		t.Fatalf("a good header: %v", err)
	}
	wrongMagic := append([]byte(nil), good...)
	wrongMagic[20] ^= 1
	if _, _, err := decodeHeader(wrongMagic); !errors.Is(err, ErrMessage) {
		t.Fatalf("a wrong magic: %v", err)
	}
	huge := append([]byte(nil), good...)
	binary.LittleEndian.PutUint32(huge[12:], 0x7fffffff)
	if _, _, err := decodeHeader(huge); !errors.Is(err, ErrTooLong) {
		t.Fatalf("a payload of two gigabytes: %v", err)
	}
	if _, _, err := decodeHeader(good[:23]); !errors.Is(err, ErrMessage) {
		t.Fatalf("a short header: %v", err)
	}
	if got := printable([]byte("a\x1b[2Jb\x00hidden")); got != "a?[2Jb" {
		t.Fatalf("a banner with control bytes: %q", got)
	}
}

func BenchmarkEncodeHeader(b *testing.B) {
	m := message{Command: cmdWRTE, Arg0: 1, Arg1: 2, Data: make([]byte, 512)}
	for b.Loop() {
		_ = encodeHeader(m)
	}
}

func BenchmarkDecodeHeader(b *testing.B) {
	raw := encodeHeader(message{Command: cmdOKAY, Arg0: 1, Arg1: 2})
	for b.Loop() {
		_, _, _ = decodeHeader(raw)
	}
}

func BenchmarkChecksum(b *testing.B) {
	data := make([]byte, 4096)
	for b.Loop() {
		_ = checksum(data)
	}
}

func BenchmarkPrintable(b *testing.B) {
	raw := []byte("device::ro.product.name=one\x00")
	for b.Loop() {
		_ = printable(raw)
	}
}

func BenchmarkLittleEndian(b *testing.B) {
	v := new(big.Int).Lsh(big.NewInt(1), 2047)
	for b.Loop() {
		_ = littleEndian(v, 256)
	}
}

func BenchmarkEncodePublicKey(b *testing.B) {
	n := new(big.Int).Lsh(big.NewInt(1), 2047)
	key := &rsa.PublicKey{N: n.Add(n, big.NewInt(1)), E: 65537}
	for b.Loop() {
		_, _ = EncodePublicKey(key, "root@rio")
	}
}
