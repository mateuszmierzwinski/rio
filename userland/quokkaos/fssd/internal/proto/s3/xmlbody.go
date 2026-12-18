package s3

import (
	"bytes"
	"encoding/xml"
	"errors"
	"io"
)

// Limits of an XML request body beyond its size.
const (
	maxXMLDepth  = 16
	maxXMLTokens = 200000 // 10,000 parts of a CompleteMultipartUpload fit easily
)

// readXMLBody reads a request's XML body (at most limit bytes, verified
// as the signature declared) into v, answering the raw bytes for a
// Content-MD5 check. The document is first walked token by token: too
// deep, too many tokens, or any directive (<!DOCTYPE>, <!ENTITY>) is
// MalformedXML — encoding/xml expands no entities, and this makes sure no
// bomb is even attempted.
func readXMLBody(c *call, limit int64, v any) ([]byte, error) {
	if c.bodySize > limit {
		return nil, errXMLTooLarge
	}
	raw, err := io.ReadAll(&limitedBody{r: c.body, left: limit})
	if errors.Is(err, errEntityTooLarge) {
		return nil, errXMLTooLarge
	}
	if err != nil {
		return nil, err
	}
	if err := checkXMLShape(raw); err != nil {
		return nil, err
	}
	if err := xml.Unmarshal(raw, v); err != nil {
		return nil, errMalformedXML
	}
	return raw, nil
}

// checkXMLShape walks a document, refusing directives and anything too
// deep or too long.
func checkXMLShape(raw []byte) error {
	d := xml.NewDecoder(bytes.NewReader(raw))
	depth := 0
	for tokens := 0; ; tokens++ {
		tok, err := d.Token()
		if err == io.EOF {
			return nil
		}
		if err != nil || tokens > maxXMLTokens {
			return errMalformedXML
		}
		switch tok.(type) {
		case xml.StartElement:
			if depth++; depth > maxXMLDepth {
				return errMalformedXML
			}
		case xml.EndElement:
			depth--
		case xml.Directive:
			return errMalformedXML
		}
	}
}
