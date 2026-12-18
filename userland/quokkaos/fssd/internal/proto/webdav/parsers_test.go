package webdav

import (
	"bytes"
	"encoding/xml"
	"errors"
	"slices"
	"strings"
	"testing"
	"time"
)

// stubOracle answers If checks from fixed sets, keyed "tag|value".
type stubOracle struct {
	tokens map[string]bool
	etags  map[string]bool
}

func (o stubOracle) tokenMatches(tag, token string) bool { return o.tokens[tag+"|"+token] }
func (o stubOracle) etagMatches(tag, etag string) bool   { return o.etags[tag+"|"+etag] }

func TestParseIfAccepts(t *testing.T) {
	lists, err := parseIf(`(<urn:a> ["e1"]) (Not <DAV:no-lock>)`)
	if err != nil || len(lists) != 2 || lists[0].Conditions[0].Token != "urn:a" || lists[0].Conditions[1].ETag != `"e1"` ||
		!lists[1].Conditions[0].Not || lists[1].Conditions[0].Token != "DAV:no-lock" {
		t.Fatalf("untagged: %+v %v", lists, err)
	}
	lists, err = parseIf(`<http://h/docs/a> (<urn:a>) <http://h/docs/b> (<urn:b>)(Not[W/"x"])`)
	if err != nil || len(lists) != 3 || lists[0].Tag != "http://h/docs/a" || lists[2].Tag != "http://h/docs/b" ||
		lists[2].Conditions[0].ETag != `W/"x"` {
		t.Fatalf("tagged: %+v %v", lists, err)
	}
	if got := submittedTokens(lists); !slices.Equal(got, []string{"urn:a", "urn:b"}) {
		t.Fatalf("submitted %v", got)
	}
}

func TestParseIfRefuses(t *testing.T) {
	bad := []string{
		"", "()", "(", "(<urn:a>", "<http://h/x>", "<http://h/x> <http://h/y> (<a>)",
		"(<urn:a>) <http://h/x> (<b>)", "(Not)", "(<>)", "([])", "(urn:a)", "x", "(<a b>)",
		"(" + strings.Repeat("<urn:x> ", maxIfConditions+1) + ")", "(Nope <a>)",
	}
	for _, h := range bad {
		if _, err := parseIf(h); !errors.Is(err, errBadIfHeader) {
			t.Errorf("parseIf(%q) err = %v", h, err)
		}
	}
}

func TestEvalIf(t *testing.T) {
	o := stubOracle{tokens: map[string]bool{"|urn:a": true, "http://h/b|urn:b": true}, etags: map[string]bool{`|"e"`: true}}
	cases := map[string]bool{
		`(<urn:a>)`:                          true,
		`(<urn:x>)`:                          false,
		`(<urn:x>) (<urn:a>)`:                true,
		`(<urn:a> ["e"])`:                    true,
		`(<urn:a> [W/"e"])`:                  true,
		`(<urn:a> ["f"])`:                    false,
		`(Not <DAV:no-lock>)`:                true,
		`(<urn:a> Not <urn:a>)`:              false,
		`<http://h/b> (<urn:b>)`:             true,
		`<http://h/b> (<urn:a>)`:             false,
		`(Not <DAV:no-lock> ["e"])`:          true,
		`<http://h/c> (<urn:z>) (["e"])`:     false,
		`(<urn:x>) (Not <urn:a>) (["nope"])`: false,
	}
	for h, want := range cases {
		lists, err := parseIf(h)
		if err != nil {
			t.Fatalf("parseIf(%q): %v", h, err)
		}
		if got := evalIf(lists, o); got != want {
			t.Errorf("evalIf(%q) = %v; want %v", h, got, want)
		}
	}
}

func TestParseXMLBody(t *testing.T) {
	root, err := parseXMLBody([]byte(`<?xml version="1.0"?><a:propfind xmlns:a="DAV:"><a:prop><x:y xmlns:x="u"/></a:prop></a:propfind>`), 8, 16)
	if err != nil || !isDAV(root, "propfind") || child(root, "prop") == nil || child(root, "prop").Children[0].Name.Space != "u" {
		t.Fatalf("parse: %+v %v", root, err)
	}
	cases := map[string]error{
		`<!DOCTYPE x [<!ENTITY e "boom">]><x>&e;</x>`: errXMLDoctype,
		`<x>&e;</x>`: errBadXML,
		`<x><y></x>`: errBadXML,
		`<x/><y/>`:   errBadXML,
		``:           errBadXML,
		`plain text`: errBadXML,
		strings.Repeat("<a>", 9) + "x" + strings.Repeat("</a>", 9): errXMLTooDeep,
		"<a>" + strings.Repeat("<b/>", 20) + "</a>":                errXMLTooLarge,
	}
	for body, want := range cases {
		if _, err := parseXMLBody([]byte(body), 8, 16); !errors.Is(err, want) {
			t.Errorf("parseXMLBody(%.40q) err = %v; want %v", body, err, want)
		}
	}
}

func mustTree(t *testing.T, s string) *xmlNode {
	t.Helper()
	n, err := parseXMLBody([]byte(s), 32, 4096)
	if err != nil {
		t.Fatal(err)
	}
	return n
}

func TestParsePropfind(t *testing.T) {
	if r, err := parsePropfind(nil); err != nil || r.Mode != modeAllProp {
		t.Fatal("empty body is allprop")
	}
	r, err := parsePropfind(mustTree(t, `<propfind xmlns="DAV:"><allprop/><include><quota-used-bytes/></include></propfind>`))
	if err != nil || r.Mode != modeAllProp || len(r.Names) != 1 || r.Names[0] != davName("quota-used-bytes") {
		t.Fatalf("allprop include: %+v %v", r, err)
	}
	if r, err = parsePropfind(mustTree(t, `<propfind xmlns="DAV:"><propname/></propfind>`)); err != nil || r.Mode != modePropName {
		t.Fatal("propname")
	}
	if r, err = parsePropfind(mustTree(t, `<propfind xmlns="DAV:"><prop><getetag/><x xmlns="u"/></prop></propfind>`)); err != nil ||
		r.Mode != modeProp || len(r.Names) != 2 {
		t.Fatal("prop")
	}
	for _, bad := range []string{`<propfind xmlns="DAV:"/>`, `<propfind/>`, `<lockinfo xmlns="DAV:"/>`} {
		if _, err := parsePropfind(mustTree(t, bad)); err == nil {
			t.Errorf("parsePropfind(%q) accepted", bad)
		}
	}
}

func TestParseProppatch(t *testing.T) {
	names, err := parseProppatch(mustTree(t, `<propertyupdate xmlns="DAV:"><set><prop><a xmlns="u"/></prop></set><remove><prop><b/></prop></remove></propertyupdate>`))
	if err != nil || len(names) != 2 || names[1] != davName("b") {
		t.Fatalf("%v %v", names, err)
	}
	for _, bad := range []string{`<propertyupdate xmlns="DAV:"/>`, `<propfind xmlns="DAV:"/>`} {
		if _, err := parseProppatch(mustTree(t, bad)); err == nil {
			t.Errorf("parseProppatch(%q) accepted", bad)
		}
	}
	if _, err := parseProppatch(nil); err == nil {
		t.Error("empty PROPPATCH accepted")
	}
}

func TestParseLockinfo(t *testing.T) {
	li, err := parseLockinfo(mustTree(t, lockBody))
	if err != nil || !li.Exclusive || li.Owner.Href != "mailto:alice@example.com" {
		t.Fatalf("exclusive: %+v %v", li, err)
	}
	li, err = parseLockinfo(mustTree(t, `<lockinfo xmlns="DAV:"><lockscope><shared/></lockscope><locktype><write/></locktype><owner> Alice <b xmlns="x">bold</b></owner></lockinfo>`))
	if err != nil || li.Exclusive || li.Owner.Text != "Alice" {
		t.Fatalf("shared: %+v %v", li, err)
	}
	bad := []string{
		`<lockinfo xmlns="DAV:"><locktype><write/></locktype></lockinfo>`,
		`<lockinfo xmlns="DAV:"><lockscope><exclusive/></lockscope><locktype><read/></locktype></lockinfo>`,
		`<lockinfo xmlns="DAV:"><lockscope><other/></lockscope><locktype><write/></locktype></lockinfo>`,
		`<lockinfo xmlns="DAV:"><lockscope><shared/></lockscope><locktype><write/></locktype><owner>` + strings.Repeat("o", maxOwnerBytes+1) + `</owner></lockinfo>`,
		`<propfind xmlns="DAV:"/>`,
	}
	for _, b := range bad {
		if _, err := parseLockinfo(mustTree(t, b)); err == nil {
			t.Errorf("parseLockinfo(%.60q) accepted", b)
		}
	}
}

func TestMultistatusMarshal(t *testing.T) {
	found := propSet{
		{Name: davName("displayname"), Text: "a<b>&"},
		{Name: davName("resourcetype"), Value: collectionType{}},
		{Name: xml.Name{Space: "urn:x", Local: "color"}},
		{Name: xml.Name{Local: "bare"}},
	}
	var buf bytes.Buffer
	ms := multistatus{NS: davNS, Responses: []msResponse{buildResponse("/docs/a%20b/", found, nil)}}
	if err := xml.NewEncoder(&buf).Encode(ms); err != nil {
		t.Fatal(err)
	}
	out := buf.String()
	for _, want := range []string{`<D:multistatus xmlns:D="DAV:">`, `<D:displayname>a&lt;b&gt;&amp;</D:displayname>`,
		`<D:resourcetype><D:collection></D:collection></D:resourcetype>`, `<x:color xmlns:x="urn:x"></x:color>`,
		`<bare xmlns=""></bare>`, `<D:status>HTTP/1.1 200 OK</D:status>`} {
		if !strings.Contains(out, want) {
			t.Errorf("output lacks %s\n%s", want, out)
		}
	}
	parsed := parseMS(t, out)
	if st, _ := propStatus(parsed.Responses[0], "urn:x", "color"); st == "" {
		t.Fatal("foreign-namespace property does not round-trip")
	}
}

func TestLockTable(t *testing.T) {
	now := time.Unix(1000, 0)
	lt := newLockTable(3, 2, func() time.Time { return now })
	a, err := lt.create(lockRequest{Root: "docs/d", Href: "/docs/d/", User: "alice", Exclusive: true, Infinite: true, Timeout: time.Minute})
	if err != nil {
		t.Fatal(err)
	}
	if _, err := lt.create(lockRequest{Root: "docs/d/x", User: "bob", Timeout: time.Minute}); !errors.Is(err, errLockConflict) {
		t.Fatal("shared inside exclusive depth-infinity lock granted")
	}
	if _, err := lt.create(lockRequest{Root: "docs", User: "bob", Infinite: true, Timeout: time.Minute}); !errors.Is(err, errLockConflict) {
		t.Fatal("depth-infinity lock over a locked member granted")
	}
	if _, ok := lt.conflict(writeScope{Key: "docs/d/x"}, "alice", nil); ok {
		t.Fatal("write without token allowed")
	}
	if _, ok := lt.conflict(writeScope{Key: "docs/d/x"}, "bob", []string{a.Token}); ok {
		t.Fatal("another user's token accepted")
	}
	if href, ok := lt.conflict(writeScope{Key: "docs", Subtree: true}, "alice", nil); ok || href != "/docs/d/" {
		t.Fatalf("subtree write past a lock: %q %v", href, ok)
	}
	if _, ok := lt.conflict(writeScope{Key: "docs/d/x"}, "alice", []string{a.Token}); !ok {
		t.Fatal("owner with token refused")
	}
	if !lt.covers(a.Token, "docs/d/x/y") || lt.covers(a.Token, "docs/e") || len(lt.discover("docs/d/x")) != 1 {
		t.Fatal("covers/discover")
	}
	now = now.Add(2 * time.Minute)
	if lt.covers(a.Token, "docs/d") {
		t.Fatal("expired lock still live")
	}
}

func TestLockTableCapsRefreshUnlock(t *testing.T) {
	now := time.Unix(1000, 0)
	lt := newLockTable(3, 2, func() time.Time { return now })
	mk := func(root, user string) error {
		_, err := lt.create(lockRequest{Root: root, User: user, Exclusive: true, Timeout: time.Minute})
		return err
	}
	if mk("a", "u") != nil || mk("b", "u") != nil || !errors.Is(mk("c", "u"), errTooManyLocks) {
		t.Fatal("per-user cap")
	}
	if mk("c", "v") != nil || !errors.Is(mk("d", "w"), errTooManyLocks) {
		t.Fatal("total cap")
	}
	l := lt.discover("a")[0]
	if _, err := lt.refresh(l.Token, "v", "a", time.Hour); !errors.Is(err, errLockNotOwned) {
		t.Fatal("refresh by another user")
	}
	if r, err := lt.refresh(l.Token, "u", "a", time.Hour); err != nil || !r.Expires.Equal(now.Add(time.Hour)) {
		t.Fatal("refresh")
	}
	if !errors.Is(lt.unlock(l.Token, "u", "b"), errNoSuchLock) || !errors.Is(lt.unlock(l.Token, "v", "a"), errLockNotOwned) {
		t.Fatal("unlock checks")
	}
	if lt.unlock(l.Token, "u", "a") != nil || len(lt.discover("a")) != 0 {
		t.Fatal("unlock")
	}
	lt.removeTree("b")
	if len(lt.discover("b")) != 0 {
		t.Fatal("removeTree")
	}
}

func BenchmarkParseIf(b *testing.B) {
	h := `<http://nas:8071/docs/a.txt> (<opaquelocktoken:0a1b2c3d-0000-4000-8000-000000000000> ["abc-12"]) (Not <DAV:no-lock>)`
	for b.Loop() {
		_, _ = parseIf(h)
	}
}

func BenchmarkEvalIf(b *testing.B) {
	lists, _ := parseIf(`(<urn:x>) (Not <DAV:no-lock> ["e"])`)
	o := stubOracle{etags: map[string]bool{`|"e"`: true}}
	for b.Loop() {
		_ = evalIf(lists, o)
	}
}

func BenchmarkParseXMLBody(b *testing.B) {
	body := []byte(propBody)
	for b.Loop() {
		_, _ = parseXMLBody(body, 32, 4096)
	}
}

func BenchmarkParseLockinfo(b *testing.B) {
	root, _ := parseXMLBody([]byte(lockBody), 32, 4096)
	for b.Loop() {
		_, _ = parseLockinfo(root)
	}
}

func BenchmarkMarshalMultistatus(b *testing.B) {
	resp := buildResponse("/docs/a.txt", propSet{{Name: davName("getetag"), Text: `"1-2"`}, {Name: davName("resourcetype")}}, nil)
	ms := multistatus{NS: davNS, Responses: slices.Repeat([]msResponse{resp}, 100)}
	for b.Loop() {
		_ = xml.NewEncoder(&bytes.Buffer{}).Encode(ms)
	}
}

func BenchmarkLockConflict(b *testing.B) {
	lt := newLockTable(10000, 10000, time.Now)
	for i := range 500 {
		_, _ = lt.create(lockRequest{Root: "docs/" + strings.Repeat("x", i%7) + string(rune('a'+i%26)) + "/" + string(rune('0'+i%10)), User: "u", Timeout: time.Hour})
	}
	for b.Loop() {
		_, _ = lt.conflict(writeScope{Key: "docs/a/b", Subtree: true, Membership: true}, "u", nil)
	}
}
