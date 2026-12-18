package s3

import (
	"errors"
	"io"
	"net/http"
	"net/url"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

const testUploadID = "0123456789abcdef0123456789abcdef"

func TestURIEncode(t *testing.T) {
	cases := []struct {
		in    string
		slash bool
		want  string
	}{
		{"a-b_c.d~e", true, "a-b_c.d~e"},
		{"a b/c", false, "a%20b/c"},
		{"a b/c", true, "a%20b%2Fc"},
		{"ü+=&", true, "%C3%BC%2B%3D%26"},
		{"", true, ""},
	}
	for _, c := range cases {
		if got := uriEncode(c.in, c.slash); got != c.want {
			t.Errorf("uriEncode(%q,%v) = %q; want %q", c.in, c.slash, got, c.want)
		}
	}
}

func TestIsUnreserved(t *testing.T) {
	for _, c := range []byte("AZaz09-_.~") {
		if !isUnreserved(c) {
			t.Errorf("%q should be unreserved", c)
		}
	}
	for _, c := range []byte(" /+%=&\x00\xff") {
		if isUnreserved(c) {
			t.Errorf("%q should be reserved", c)
		}
	}
}

func TestParseRawQuery(t *testing.T) {
	q, err := parseRawQuery("a=1&b&c=x%20y&a=2&d=1+2")
	if err != nil || q.Get("b") != "" || !q.Has("b") || q.Get("c") != "x y" || len(q["a"]) != 2 || q.Get("d") != "1+2" {
		t.Fatalf("parse %v %v", q, err)
	}
	for _, bad := range []string{"a=%zz", "%zz=1", "=1", strings.Repeat("a=1&", maxQueryParams+1)} {
		if _, err := parseRawQuery(bad); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestCanonicalQuery(t *testing.T) {
	q := url.Values{"b": {"2"}, "a": {"z", "y"}, "X-Amz-Signature": {"s"}, "s p": {"a/b"}}
	if got := canonicalQuery(q, "X-Amz-Signature"); got != "a=y&a=z&b=2&s%20p=a%2Fb" {
		t.Fatalf("canonical %q", got)
	}
	if canonicalQuery(url.Values{}, "") != "" {
		t.Fatal("empty query")
	}
}

func TestTrimHeaderValue(t *testing.T) {
	if trimHeaderValue("  a   b \t c  ") != "a b c" || trimHeaderValue("") != "" {
		t.Fatal("trimHeaderValue")
	}
}

const goodSig = "f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41"

func TestParseAuthorization(t *testing.T) {
	ok := "AWS4-HMAC-SHA256 Credential=AK/20130524/us-east-1/s3/aws4_request, SignedHeaders=host;x-amz-date, Signature=" + goodSig
	a, err := parseAuthorization(ok)
	if err != nil || a.Scope.AccessKey != "AK" || len(a.SignedHeaders) != 2 || a.Signature != goodSig {
		t.Fatalf("parse %+v %v", a, err)
	}
	for _, bad := range []string{
		"", "AWS4-HMAC-SHA512 Credential=x", strings.Replace(ok, "Signature=", "Signature=x", 1),
		ok + ", Signature=" + goodSig, strings.Replace(ok, "Credential=", "Cred=", 1), "AWS4-HMAC-SHA256 nokv",
	} {
		if _, err := parseAuthorization(bad); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestAuthFromFields(t *testing.T) {
	if _, err := authFromFields("AK/20130524/r/s3/aws4_request", "host", goodSig, errQueryAuthMalformed); err != nil {
		t.Fatal(err)
	}
	if _, err := authFromFields("AK/2013/r/s3/aws4_request", "host", goodSig, errQueryAuthMalformed); !errIsS3(err, errQueryAuthMalformed) {
		t.Fatalf("bad date: %v", err)
	}
	if _, err := authFromFields("AK/20130524/r/s3/aws4_request", "host", "XYZ", errQueryAuthMalformed); err == nil {
		t.Fatal("bad signature accepted")
	}
}

func TestParseCredential(t *testing.T) {
	s, err := parseCredential("AK/20130524/us-east-1/s3/aws4_request")
	if err != nil || s != (authScope{AccessKey: "AK", Date: "20130524", Region: "us-east-1", Service: "s3"}) {
		t.Fatalf("%+v %v", s, err)
	}
	for _, bad := range []string{"", "AK/20130524/us-east-1/s3", "/20130524/r/s3/aws4_request", "AK/2013052x/r/s3/aws4_request",
		"AK/20130524//s3/aws4_request", "AK/20130524/r/s3/aws5_request", "AK/20130524/r/s3/aws4_request/x"} {
		if _, err := parseCredential(bad); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestParseSignedHeaders(t *testing.T) {
	if h, err := parseSignedHeaders("host;range;x-amz-date"); err != nil || len(h) != 3 {
		t.Fatalf("%v %v", h, err)
	}
	for _, bad := range []string{"", "host;;x", "x-amz-date;host", "Host", "host;host", strings.Repeat("a;", 70) + "z"} {
		if _, err := parseSignedHeaders(bad); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestIsLowerHex(t *testing.T) {
	if !isLowerHex("09af", 4) || isLowerHex("09AF", 4) || isLowerHex("09a", 4) || isLowerHex("09ag", 4) {
		t.Fatal("isLowerHex")
	}
}

func TestAllDigits(t *testing.T) {
	if !allDigits("0123") || allDigits("") || allDigits("+1") || allDigits("1a") {
		t.Fatal("allDigits")
	}
}

func TestParseAmzDate(t *testing.T) {
	if tm, err := parseAmzDate("20130524T000000Z"); err != nil || tm.Year() != 2013 {
		t.Fatal(tm, err)
	}
	if _, err := parseAmzDate("2013-05-24T00:00:00Z"); err == nil {
		t.Fatal("extended format accepted")
	}
}

func TestValidKey(t *testing.T) {
	for _, k := range []string{"a", "a/b.txt", "folder/", "a/b/", "zażółć/ü.mp4", "a..b/..c", ".hidden", "a b+c"} {
		if !validKey(k) {
			t.Errorf("refused %q", k)
		}
	}
	for _, k := range []string{"", "/", "/a", "a//b", "../a", "a/..", "a/./b", ".", "a\\b", "a\x00b", "a\nb",
		".fssd/x", "x/.FSSD", "a//", strings.Repeat("k", 1025), "\xff"} {
		if validKey(k) {
			t.Errorf("accepted %q", k)
		}
	}
}

func TestKeyName(t *testing.T) {
	if n, d := keyName("a/b/"); n != "a/b" || !d {
		t.Fatal("folder key")
	}
	if n, d := keyName("a/b"); n != "a/b" || d {
		t.Fatal("file key")
	}
}

func TestValidBucket(t *testing.T) {
	if !validBucket("photos") || !validBucket("my share") {
		t.Fatal("valid buckets refused")
	}
	for _, b := range []string{"", ".", "..", "a/b", ".fssd", strings.Repeat("b", 256), "a\x01"} {
		if validBucket(b) {
			t.Errorf("accepted %q", b)
		}
	}
}

func TestValidUploadID(t *testing.T) {
	if !validUploadID(testUploadID) || validUploadID(strings.ToUpper(testUploadID)) || validUploadID("../x") || validUploadID(testUploadID+"0") {
		t.Fatal("validUploadID")
	}
}

func TestSplitBucketKey(t *testing.T) {
	cases := map[string][2]string{"/": {"", ""}, "/b": {"b", ""}, "/b/": {"b", ""}, "/b/k/x": {"b", "k/x"}, "": {"", ""}}
	for in, want := range cases {
		if b, k := splitBucketKey(in); b != want[0] || k != want[1] {
			t.Errorf("split(%q) = %q %q", in, b, k)
		}
	}
}

func TestVhostBucket(t *testing.T) {
	if b, ok := vhostBucket("Photos.S3.local:9000", "s3.local"); !ok || b != "photos" {
		t.Fatal("vhost", b, ok)
	}
	for _, h := range []string{"s3.local", "x.other", "evils3.local"} {
		if _, ok := vhostBucket(h, "s3.local"); ok {
			t.Errorf("accepted %q", h)
		}
	}
	if _, ok := vhostBucket("a.s3.local", ""); ok {
		t.Fatal("vhost without a domain")
	}
}

func TestParseRange(t *testing.T) {
	cases := []struct {
		h    string
		size int64
		want byteRange
		out  rangeOutcome
	}{
		{"bytes=0-0", 10, byteRange{0, 0}, rangeOK},
		{"bytes=3-", 10, byteRange{3, 9}, rangeOK},
		{"bytes=-4", 10, byteRange{6, 9}, rangeOK},
		{"bytes=8-100", 10, byteRange{8, 9}, rangeOK},
		{"bytes=10-", 10, byteRange{}, rangeUnsatisfiable},
		{"bytes=-0", 10, byteRange{}, rangeUnsatisfiable},
		{"bytes=-5", 0, byteRange{}, rangeUnsatisfiable},
		{"", 10, byteRange{}, rangeNone},
		{"bytes=1-2,3-4", 10, byteRange{}, rangeNone},
		{"bytes=5-2", 10, byteRange{}, rangeNone},
		{"bytes=a-b", 10, byteRange{}, rangeNone},
		{"bytes=99999999999999999999-", 10, byteRange{}, rangeNone},
		{"bytes=+1-", 10, byteRange{}, rangeNone},
		{"bytes 1-2", 10, byteRange{}, rangeNone},
	}
	for _, c := range cases {
		if got, out := parseRange(c.h, c.size); got != c.want || out != c.out {
			t.Errorf("parseRange(%q,%d) = %v %v", c.h, c.size, got, out)
		}
	}
}

func TestSuffixRange(t *testing.T) {
	if r, o := suffixRange("3", 10); o != rangeOK || r != (byteRange{7, 9}) {
		t.Fatal(r, o)
	}
	if _, o := suffixRange("x", 10); o != rangeNone {
		t.Fatal(o)
	}
}

func TestBoundedRange(t *testing.T) {
	if r, o := boundedRange("2", "", 10); o != rangeOK || r != (byteRange{2, 9}) {
		t.Fatal(r, o)
	}
	if _, o := boundedRange("2", "-1", 10); o != rangeNone {
		t.Fatal(o)
	}
}

func TestParseCopyRange(t *testing.T) {
	if r, err := parseCopyRange("bytes=0-4", 5); err != nil || r != (byteRange{0, 4}) {
		t.Fatal(r, err)
	}
	for _, bad := range []string{"bytes=0-5", "bytes=3-1", "bytes=-2", "bytes=1-", "0-1", "bytes=a-1"} {
		if _, err := parseCopyRange(bad, 5); !errIsS3(err, errInvalidRange) {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestTokens(t *testing.T) {
	for _, k := range []string{"", "a/b c", "zażółć"} {
		if got, err := decodeToken(encodeToken(k)); err != nil || got != k {
			t.Errorf("round trip %q: %q %v", k, got, err)
		}
	}
	for _, bad := range []string{"%%", encodeToken(strings.Repeat("k", 1025)), encodeToken("\xff")} {
		if _, err := decodeToken(bad); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestRollup(t *testing.T) {
	cases := []struct{ key, prefix, delim, want string }{
		{"a/b/c", "", "/", "a/"}, {"a/b/c", "a/", "/", "a/b/"}, {"a.txt", "", "/", ""},
		{"x-1-2", "", "-", "x-"}, {"a/b", "z", "/", ""}, {"a/b", "", "", ""}, {"ab/", "", "b", "ab"},
	}
	for _, c := range cases {
		if got := rollup(c.key, c.prefix, c.delim); got != c.want {
			t.Errorf("rollup(%q,%q,%q) = %q", c.key, c.prefix, c.delim, got)
		}
	}
}

func TestEntrySortName(t *testing.T) {
	if entrySortName(fsys.Info{Name: "a", Dir: true}) != "a/" || entrySortName(fsys.Info{Name: "a"}) != "a" {
		t.Fatal("entrySortName")
	}
}

func TestStableETag(t *testing.T) {
	now := time.Unix(1700000000, 5)
	a := stableETag(fsys.Info{Size: 3, ModTime: now})
	if a != stableETag(fsys.Info{Size: 3, ModTime: now}) || !strings.HasSuffix(a, "-1") || len(a) != 34 {
		t.Fatalf("stable %q", a)
	}
	if a == stableETag(fsys.Info{Size: 4, ModTime: now}) || a == stableETag(fsys.Info{Size: 3, ModTime: now.Add(1)}) {
		t.Fatal("stable ETag ignores size or time")
	}
}

func TestMD5ETags(t *testing.T) {
	if md5ETag([]byte{0xab, 0x01}) != "ab01" || md5ETag(nil) != "" {
		t.Fatal("md5ETag")
	}
	if emptyMD5ETag() != "d41d8cd98f00b204e9800998ecf8427e" {
		t.Fatal("emptyMD5ETag")
	}
}

func TestMultipartETag(t *testing.T) {
	if got := multipartETag([]selectedPart{{md5: []byte{1}}, {md5: []byte{2}}}); !strings.HasSuffix(got, "-2") || len(got) != 34 {
		t.Fatalf("multipart %q", got)
	}
	if !strings.HasSuffix(multipartETag(nil), "-0") {
		t.Fatal("no parts")
	}
}

func TestQuoteUnquoteETag(t *testing.T) {
	if quoteETag("ab") != `"ab"` || unquoteETag(` W/"AB" `) != "ab" || unquoteETag("") != "" {
		t.Fatal("quote/unquote")
	}
}

func TestETagListMatches(t *testing.T) {
	if !etagListMatches(`"x", "ab"`, "ab") || !etagListMatches("*", "zz") || etagListMatches(`"x"`, "ab") {
		t.Fatal("etagListMatches")
	}
}

func TestEvalPreconditions(t *testing.T) {
	mod := time.Date(2026, 1, 2, 3, 4, 5, 600, time.UTC)
	before, after := mod.Add(-time.Hour).Format(http.TimeFormat), mod.Add(time.Hour).Format(http.TimeFormat)
	cases := []struct {
		h    http.Header
		want *s3Error
	}{
		{http.Header{}, nil},
		{http.Header{"If-Match": {`"e"`}}, nil},
		{http.Header{"If-Match": {`"f"`}}, errPrecondition},
		{http.Header{"If-Unmodified-Since": {before}}, errPrecondition},
		{http.Header{"If-Match": {`"e"`}, "If-Unmodified-Since": {before}}, nil},
		{http.Header{"If-None-Match": {`"e"`}}, errNotModified},
		{http.Header{"If-Modified-Since": {after}}, errNotModified},
		{http.Header{"If-Modified-Since": {mod.Format(http.TimeFormat)}}, errNotModified},
		{http.Header{"If-None-Match": {`"f"`}, "If-Modified-Since": {after}}, nil},
		{http.Header{"If-Modified-Since": {"garbage"}}, nil},
		{http.Header{"X-Amz-Copy-Source-If-Match": {`"f"`}}, nil},
	}
	for i, c := range cases {
		if got := evalPreconditions(c.h, "", "e", mod); got != c.want {
			t.Errorf("case %d: %v", i, got)
		}
	}
	if evalPreconditions(http.Header{"X-Amz-Copy-Source-If-Match": {`"f"`}}, "X-Amz-Copy-Source-", "e", mod) != errPrecondition {
		t.Fatal("copy-source prefix")
	}
}

func TestChangedSince(t *testing.T) {
	mod := time.Date(2026, 1, 2, 3, 4, 5, 0, time.UTC)
	if !changedSince(mod.Add(-time.Second).Format(http.TimeFormat), mod) || changedSince("", mod) || changedSince("x", mod) {
		t.Fatal("changedSince")
	}
	if !notChangedSince(mod.Format(http.TimeFormat), mod) || notChangedSince("", mod) || notChangedSince(mod.Add(-time.Second).Format(http.TimeFormat), mod) {
		t.Fatal("notChangedSince")
	}
}

func TestParseCopySource(t *testing.T) {
	for in, want := range map[string]copySource{
		"b/k":                        {"b", "k"},
		"/b/a%20b/c":                 {"b", "a b/c"},
		"b/k?versionId=null":         {"b", "k"},
		"b/" + uriEncode("ü", false): {"b", "ü"},
	} {
		if got, err := parseCopySource(in); err != nil || got != want {
			t.Errorf("parseCopySource(%q) = %v %v", in, got, err)
		}
	}
	for _, bad := range []string{"", "b", "b/", "b/../x", "b/%2e%2e/x", "b/k?versionId=7", "b/k?x=1", "b/%zz", "../b/k", "b/k/"} {
		if _, err := parseCopySource(bad); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestParsePartNumber(t *testing.T) {
	for in, want := range map[string]int{"1": 1, "10000": 10000, "00042": 42} {
		if n, ok := parsePartNumber(in); !ok || n != want {
			t.Errorf("%q: %d %v", in, n, ok)
		}
	}
	for _, bad := range []string{"0", "10001", "", "-1", "1e3", "123456"} {
		if _, ok := parsePartNumber(bad); ok {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestParseMaxKeys(t *testing.T) {
	if n, err := parseMaxKeys("", 1000, 1000); err != nil || n != 1000 {
		t.Fatal(n, err)
	}
	if n, err := parseMaxKeys("5", 1000, 1000); err != nil || n != 5 {
		t.Fatal(n, err)
	}
	if n, err := parseMaxKeys("99999999999999999999", 1000, 1000); err != nil || n != 1000 {
		t.Fatal(n, err)
	}
	for _, bad := range []string{"-1", "x", "1.5"} {
		if _, err := parseMaxKeys(bad, 1000, 1000); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestIsoTime(t *testing.T) {
	if isoTime(time.Date(2026, 1, 2, 3, 4, 5, 6e6, time.FixedZone("x", 3600))) != "2026-01-02T02:04:05.006Z" {
		t.Fatal("isoTime")
	}
}

func TestStageKeys(t *testing.T) {
	m, p := manifestKey(testUploadID), partStageKey(testUploadID, 10000, "deadbeef")
	if !fsys.ValidStageKey(m) || !fsys.ValidStageKey(p) {
		t.Fatalf("stage keys %q %q", m, p)
	}
	if !isPartStageKey(testUploadID, p) || isPartStageKey(testUploadID, m) || isPartStageKey(testUploadID, "s3p-"+testUploadID+"-1/../x") {
		t.Fatal("isPartStageKey")
	}
}

func TestClientIP(t *testing.T) {
	if clientIP("1.2.3.4:5") != "1.2.3.4" || clientIP("[::1]:80") != "::1" || clientIP("noport") != "noport" {
		t.Fatal("clientIP")
	}
}

func TestEncodeListValue(t *testing.T) {
	if encodeListValue("a b/c", true) != "a%20b/c" || encodeListValue("a b", false) != "a b" {
		t.Fatal("encodeListValue")
	}
}

func TestDecodeContentMD5(t *testing.T) {
	if b, err := decodeContentMD5(md5B64("x")); err != nil || len(b) != 16 {
		t.Fatal(b, err)
	}
	for _, bad := range []string{"", "!!", "YWJj"} {
		if _, err := decodeContentMD5(bad); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
}

func TestIsBodyCut(t *testing.T) {
	if !isBodyCut(io.ErrUnexpectedEOF) || isBodyCut(io.EOF) || isBodyCut(errors.New("x")) {
		t.Fatal("isBodyCut")
	}
}

func TestZeroBytes(t *testing.T) {
	b := []byte("secret")
	zeroBytes(b)
	if string(b) != "\x00\x00\x00\x00\x00\x00" {
		t.Fatal("zeroBytes")
	}
	zeroBytes(nil)
}

func TestListStartDir(t *testing.T) {
	if listStartDir("a/b/c") != "a/b" || listStartDir("abc") != "" || listStartDir("a/") != "a" || listStartDir("") != "" {
		t.Fatal("listStartDir")
	}
}

func TestKeyRelevant(t *testing.T) {
	if !keyRelevant("a/b", "a/", false) || !keyRelevant("a/", "a/b", true) || keyRelevant("a/", "a/b", false) || keyRelevant("b", "a", false) {
		t.Fatal("keyRelevant")
	}
}

func TestSortByKeyOrder(t *testing.T) {
	e := []fsys.Info{{Name: "a0"}, {Name: "a", Dir: true}, {Name: "a.txt"}}
	sortByKeyOrder(e)
	if e[0].Name != "a.txt" || e[1].Name != "a" || e[2].Name != "a0" {
		t.Fatalf("order %v", e)
	}
	sortByKeyOrder(nil)
}

func TestOrDefault(t *testing.T) {
	if orDefault("", "d") != "d" || orDefault("v", "d") != "v" || orDefault(0, 5) != 5 || orDefault(3, 5) != 3 {
		t.Fatal("orDefault")
	}
}

func TestSameBinding(t *testing.T) {
	a := uploadMeta{Bucket: "b", Key: "k", Owner: "o", Initiated: 1}
	if !sameBinding(a, uploadMeta{Bucket: "b", Key: "k", Owner: "o"}) || sameBinding(a, uploadMeta{Bucket: "b", Key: "k", Owner: "x"}) {
		t.Fatal("sameBinding")
	}
}

func TestParseManifestParts(t *testing.T) {
	etag := strings.Repeat("a", 32)
	good := `{"n":1,"stage":"` + partStageKey(testUploadID, 1, "00000001") + `","etag":"` + etag + `","size":3}`
	newer := `{"n":1,"stage":"` + partStageKey(testUploadID, 1, "00000002") + `","etag":"` + etag + `","size":4}`
	buf := "{header}\n" + good + "\nnot json\n" + `{"n":2,"stage":"../../etc","etag":"` + etag + `","size":1}` + "\n" + newer + "\n"
	m := parseManifestParts(testUploadID, []byte(buf))
	if len(m.latest) != 1 || m.latest[1].Size != 4 || len(m.stages) != 2 {
		t.Fatalf("manifest %+v", m)
	}
	if len(parseManifestParts(testUploadID, []byte("")).latest) != 0 {
		t.Fatal("empty manifest")
	}
}

func TestValidPartRecord(t *testing.T) {
	r := partRecord{Number: 1, Stage: partStageKey(testUploadID, 1, "00000001"), ETag: strings.Repeat("a", 32), Size: 1}
	if !validPartRecord(testUploadID, r) {
		t.Fatal("valid record refused")
	}
	for _, bad := range []partRecord{{Number: 0, Stage: r.Stage, ETag: r.ETag}, {Number: 1, Stage: "x", ETag: r.ETag},
		{Number: 1, Stage: r.Stage, ETag: "x"}, {Number: 1, Stage: r.Stage, ETag: r.ETag, Size: -1}} {
		if validPartRecord(testUploadID, bad) {
			t.Errorf("accepted %+v", bad)
		}
	}
}

func TestCheckPartOrder(t *testing.T) {
	if checkPartOrder([]CompletePart{{PartNumber: 1}, {PartNumber: 3}}) != nil {
		t.Fatal("ascending refused")
	}
	if !errIsS3(checkPartOrder(nil), errMalformedXML) || !errIsS3(checkPartOrder([]CompletePart{{PartNumber: 2}, {PartNumber: 2}}), errInvalidPartOrder) ||
		!errIsS3(checkPartOrder([]CompletePart{{PartNumber: 0}}), errInvalidPart) {
		t.Fatal("bad orders accepted")
	}
}

func TestSelectParts(t *testing.T) {
	e := strings.Repeat("ab", 16)
	recs := map[int]partRecord{1: {Number: 1, ETag: e, Size: 10}, 2: {Number: 2, ETag: e, Size: 1}}
	sel, err := selectParts([]CompletePart{{1, `"` + e + `"`}, {2, e}}, recs, 5)
	if err != nil || len(sel) != 2 || len(sel[0].md5) != 16 {
		t.Fatal(sel, err)
	}
	if _, err := selectParts([]CompletePart{{2, e}, {1, e}}, recs, 5); !errIsS3(err, errEntityTooSmall) {
		t.Fatalf("small middle part: %v", err)
	}
	if _, err := selectParts([]CompletePart{{3, e}}, recs, 5); !errIsS3(err, errInvalidPart) {
		t.Fatalf("missing part: %v", err)
	}
	if _, err := selectParts([]CompletePart{{1, "zz"}}, recs, 5); !errIsS3(err, errInvalidPart) {
		t.Fatalf("wrong etag: %v", err)
	}
}

// Benchmarks for every utils.go function (Rule 18.2).

func BenchmarkURIEncode(b *testing.B) {
	for b.Loop() {
		_ = uriEncode("photos/2026/holiday IMG_0001+ü.jpg", false)
	}
}

func BenchmarkIsUnreserved(b *testing.B) {
	for b.Loop() {
		_ = isUnreserved('%')
	}
}

func BenchmarkParseRawQuery(b *testing.B) {
	for b.Loop() {
		_, _ = parseRawQuery("list-type=2&prefix=photos%2F&delimiter=%2F&max-keys=1000")
	}
}

func BenchmarkCanonicalQuery(b *testing.B) {
	q := url.Values{"list-type": {"2"}, "prefix": {"photos/"}, "delimiter": {"/"}}
	for b.Loop() {
		_ = canonicalQuery(q, "")
	}
}

func BenchmarkTrimHeaderValue(b *testing.B) {
	for b.Loop() {
		_ = trimHeaderValue("  bytes=0-9   ")
	}
}

func BenchmarkParseAuthorization(b *testing.B) {
	h := "AWS4-HMAC-SHA256 Credential=AK/20130524/us-east-1/s3/aws4_request, SignedHeaders=host;x-amz-date, Signature=" + goodSig
	for b.Loop() {
		_, _ = parseAuthorization(h)
	}
}

func BenchmarkAuthFromFields(b *testing.B) {
	for b.Loop() {
		_, _ = authFromFields("AK/20130524/r/s3/aws4_request", "host;x-amz-date", goodSig, errAuthMalformed)
	}
}

func BenchmarkParseCredential(b *testing.B) {
	for b.Loop() {
		_, _ = parseCredential("AK/20130524/us-east-1/s3/aws4_request")
	}
}

func BenchmarkParseSignedHeaders(b *testing.B) {
	for b.Loop() {
		_, _ = parseSignedHeaders("host;range;x-amz-content-sha256;x-amz-date")
	}
}

func BenchmarkIsLowerHex(b *testing.B) {
	for b.Loop() {
		_ = isLowerHex(goodSig, 64)
	}
}

func BenchmarkAllDigits(b *testing.B) {
	for b.Loop() {
		_ = allDigits("1234567890")
	}
}

func BenchmarkParseAmzDate(b *testing.B) {
	for b.Loop() {
		_, _ = parseAmzDate("20130524T000000Z")
	}
}

func BenchmarkValidKey(b *testing.B) {
	for b.Loop() {
		_ = validKey("photos/2026/holiday/IMG_0001.jpg")
	}
}

func BenchmarkKeyName(b *testing.B) {
	for b.Loop() {
		_, _ = keyName("photos/2026/")
	}
}

func BenchmarkValidBucket(b *testing.B) {
	for b.Loop() {
		_ = validBucket("photos")
	}
}

func BenchmarkValidUploadID(b *testing.B) {
	for b.Loop() {
		_ = validUploadID(testUploadID)
	}
}

func BenchmarkSplitBucketKey(b *testing.B) {
	for b.Loop() {
		_, _ = splitBucketKey("/photos/2026/a.jpg")
	}
}

func BenchmarkVhostBucket(b *testing.B) {
	for b.Loop() {
		_, _ = vhostBucket("photos.s3.local:9000", "s3.local")
	}
}

func BenchmarkParseRange(b *testing.B) {
	for b.Loop() {
		_, _ = parseRange("bytes=1048576-2097151", 1<<30)
	}
}

func BenchmarkSuffixRange(b *testing.B) {
	for b.Loop() {
		_, _ = suffixRange("500", 1<<30)
	}
}

func BenchmarkBoundedRange(b *testing.B) {
	for b.Loop() {
		_, _ = boundedRange("100", "200", 1<<30)
	}
}

func BenchmarkParseCopyRange(b *testing.B) {
	for b.Loop() {
		_, _ = parseCopyRange("bytes=0-5242879", 1<<30)
	}
}

func BenchmarkEncodeToken(b *testing.B) {
	for b.Loop() {
		_ = encodeToken("photos/2026/holiday/IMG_0001.jpg")
	}
}

func BenchmarkDecodeToken(b *testing.B) {
	tok := encodeToken("photos/2026/holiday/IMG_0001.jpg")
	for b.Loop() {
		_, _ = decodeToken(tok)
	}
}

func BenchmarkRollup(b *testing.B) {
	for b.Loop() {
		_ = rollup("photos/2026/holiday/IMG_0001.jpg", "photos/", "/")
	}
}

func BenchmarkEntrySortName(b *testing.B) {
	info := fsys.Info{Name: "holiday", Dir: true}
	for b.Loop() {
		_ = entrySortName(info)
	}
}

func BenchmarkStableETag(b *testing.B) {
	info := fsys.Info{Size: 12345, ModTime: time.Unix(1700000000, 0)}
	for b.Loop() {
		_ = stableETag(info)
	}
}

func BenchmarkMD5ETag(b *testing.B) {
	sum := make([]byte, 16)
	for b.Loop() {
		_ = md5ETag(sum)
	}
}

func BenchmarkEmptyMD5ETag(b *testing.B) {
	for b.Loop() {
		_ = emptyMD5ETag()
	}
}

func BenchmarkMultipartETag(b *testing.B) {
	parts := make([]selectedPart, 100)
	for i := range parts {
		parts[i].md5 = make([]byte, 16)
	}
	for b.Loop() {
		_ = multipartETag(parts)
	}
}

func BenchmarkQuoteETag(b *testing.B) {
	for b.Loop() {
		_ = quoteETag("d41d8cd98f00b204e9800998ecf8427e")
	}
}

func BenchmarkUnquoteETag(b *testing.B) {
	for b.Loop() {
		_ = unquoteETag(`"D41D8CD98F00B204E9800998ECF8427E"`)
	}
}

func BenchmarkETagListMatches(b *testing.B) {
	for b.Loop() {
		_ = etagListMatches(`"a", "b", "d41d8cd98f00b204e9800998ecf8427e"`, "d41d8cd98f00b204e9800998ecf8427e")
	}
}

func BenchmarkEvalPreconditions(b *testing.B) {
	h := http.Header{"If-None-Match": {`"x"`}, "If-Modified-Since": {"Mon, 02 Jan 2006 15:04:05 GMT"}}
	mod := time.Now()
	for b.Loop() {
		_ = evalPreconditions(h, "", "e", mod)
	}
}

func BenchmarkChangedSince(b *testing.B) {
	mod := time.Now()
	for b.Loop() {
		_ = changedSince("Mon, 02 Jan 2006 15:04:05 GMT", mod)
	}
}

func BenchmarkNotChangedSince(b *testing.B) {
	mod := time.Now()
	for b.Loop() {
		_ = notChangedSince("Mon, 02 Jan 2006 15:04:05 GMT", mod)
	}
}

func BenchmarkParseCopySource(b *testing.B) {
	for b.Loop() {
		_, _ = parseCopySource("/photos/2026/a%20b.jpg?versionId=null")
	}
}

func BenchmarkParsePartNumber(b *testing.B) {
	for b.Loop() {
		_, _ = parsePartNumber("9999")
	}
}

func BenchmarkParseMaxKeys(b *testing.B) {
	for b.Loop() {
		_, _ = parseMaxKeys("500", 1000, 1000)
	}
}

func BenchmarkIsoTime(b *testing.B) {
	now := time.Now()
	for b.Loop() {
		_ = isoTime(now)
	}
}

func BenchmarkManifestKey(b *testing.B) {
	for b.Loop() {
		_ = manifestKey(testUploadID)
	}
}

func BenchmarkPartStageKey(b *testing.B) {
	for b.Loop() {
		_ = partStageKey(testUploadID, 9999, "deadbeef")
	}
}

func BenchmarkIsPartStageKey(b *testing.B) {
	k := partStageKey(testUploadID, 9999, "deadbeef")
	for b.Loop() {
		_ = isPartStageKey(testUploadID, k)
	}
}

func BenchmarkClientIP(b *testing.B) {
	for b.Loop() {
		_ = clientIP("192.168.1.5:51234")
	}
}

func BenchmarkEncodeListValue(b *testing.B) {
	for b.Loop() {
		_ = encodeListValue("photos/a b.jpg", true)
	}
}

func BenchmarkDecodeContentMD5(b *testing.B) {
	v := md5B64("x")
	for b.Loop() {
		_, _ = decodeContentMD5(v)
	}
}

func BenchmarkIsBodyCut(b *testing.B) {
	for b.Loop() {
		_ = isBodyCut(io.EOF)
	}
}

func BenchmarkZeroBytes(b *testing.B) {
	buf := make([]byte, 32)
	for b.Loop() {
		zeroBytes(buf)
	}
}

func BenchmarkListStartDir(b *testing.B) {
	for b.Loop() {
		_ = listStartDir("photos/2026/IMG")
	}
}

func BenchmarkKeyRelevant(b *testing.B) {
	for b.Loop() {
		_ = keyRelevant("photos/", "photos/2026/", true)
	}
}

func BenchmarkSortByKeyOrder(b *testing.B) {
	base := []fsys.Info{{Name: "c"}, {Name: "a", Dir: true}, {Name: "a.txt"}, {Name: "b"}}
	e := make([]fsys.Info, len(base))
	for b.Loop() {
		copy(e, base)
		sortByKeyOrder(e)
	}
}

func BenchmarkOrDefault(b *testing.B) {
	for b.Loop() {
		_ = orDefault("", "us-east-1")
	}
}

func BenchmarkSameBinding(b *testing.B) {
	m := uploadMeta{Bucket: "b", Key: "k", Owner: "o"}
	for b.Loop() {
		_ = sameBinding(m, m)
	}
}

func BenchmarkParseManifestParts(b *testing.B) {
	line := `{"n":1,"stage":"` + partStageKey(testUploadID, 1, "00000001") + `","etag":"` + strings.Repeat("a", 32) + `","size":3}` + "\n"
	buf := []byte("{}\n" + strings.Repeat(line, 100))
	for b.Loop() {
		_ = parseManifestParts(testUploadID, buf)
	}
}

func BenchmarkValidPartRecord(b *testing.B) {
	r := partRecord{Number: 1, Stage: partStageKey(testUploadID, 1, "00000001"), ETag: strings.Repeat("a", 32), Size: 1}
	for b.Loop() {
		_ = validPartRecord(testUploadID, r)
	}
}

func BenchmarkCheckPartOrder(b *testing.B) {
	parts := make([]CompletePart, 1000)
	for i := range parts {
		parts[i].PartNumber = i + 1
	}
	for b.Loop() {
		_ = checkPartOrder(parts)
	}
}

func BenchmarkSelectParts(b *testing.B) {
	e := strings.Repeat("ab", 16)
	recs := map[int]partRecord{}
	req := make([]CompletePart, 100)
	for i := range req {
		recs[i+1] = partRecord{Number: i + 1, ETag: e, Size: 10}
		req[i] = CompletePart{PartNumber: i + 1, ETag: e}
	}
	for b.Loop() {
		_, _ = selectParts(req, recs, 5)
	}
}

// countingCloser counts its Close calls.
type countingCloser struct{ n int }

func (c *countingCloser) Close() error {
	c.n++
	return errors.New("ignored")
}

func TestCloseQuietly(t *testing.T) {
	c := &countingCloser{}
	closeQuietly(c)
	if c.n != 1 {
		t.Fatal("not closed")
	}
}

func BenchmarkCloseQuietly(b *testing.B) {
	c := &countingCloser{}
	for b.Loop() {
		closeQuietly(c)
	}
}
