package s3

import (
	"strings"
	"testing"
)

func xmlCall(body string) *call {
	return &call{body: strings.NewReader(body), bodySize: int64(len(body))}
}

func TestReadXMLBody(t *testing.T) {
	var d DeleteRequest
	raw, err := readXMLBody(xmlCall(`<Delete xmlns="http://s3.amazonaws.com/doc/2006-03-01/"><Object><Key>a</Key></Object></Delete>`), 1024, &d)
	if err != nil || len(d.Objects) != 1 || d.Objects[0].Key != "a" || len(raw) == 0 {
		t.Fatalf("decode %+v %v", d, err)
	}
	if _, err := readXMLBody(xmlCall(strings.Repeat("x", 2000)), 1024, &d); !errIsS3(err, errXMLTooLarge) {
		t.Fatalf("too large: %v", err)
	}
	c := xmlCall(strings.Repeat("x", 2000))
	c.bodySize = -1
	if _, err := readXMLBody(c, 1024, &d); !errIsS3(err, errXMLTooLarge) {
		t.Fatalf("too large, undeclared: %v", err)
	}
	if _, err := readXMLBody(xmlCall("<Delete><Object>"), 1024, &d); !errIsS3(err, errMalformedXML) {
		t.Fatalf("truncated: %v", err)
	}
}

func TestCheckXMLShape(t *testing.T) {
	if checkXMLShape([]byte(`<?xml version="1.0"?><a><b>c</b></a>`)) != nil {
		t.Fatal("plain document refused")
	}
	for _, bad := range []string{`<!DOCTYPE a><a/>`, strings.Repeat("<a>", 17) + strings.Repeat("</a>", 17), "<a>&x;</a>", "<a></b>"} {
		if checkXMLShape([]byte(bad)) == nil {
			t.Errorf("accepted %.30q", bad)
		}
	}
}

func BenchmarkCheckXMLShape(b *testing.B) {
	doc := []byte("<Delete>" + strings.Repeat("<Object><Key>k</Key></Object>", 100) + "</Delete>")
	for b.Loop() {
		_ = checkXMLShape(doc)
	}
}
