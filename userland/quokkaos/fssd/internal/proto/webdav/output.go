package webdav

import (
	"bytes"
	"encoding/xml"
	"html"
	"mime"
	"net/http"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// Response header names set in more than one place.
const (
	headerContentType   = "Content-Type"
	headerContentLength = "Content-Length"
)

// The security headers every response carries, and the stricter policy
// for content served from a share: nothing it contains may run.
const (
	cspFiles   = "default-src 'none'; sandbox"
	cspListing = "default-src 'none'; style-src 'unsafe-inline'"
)

// The Allow lists OPTIONS reports: "/" is read-only, a share is not.
const (
	allowRoot  = "OPTIONS, GET, HEAD, PROPFIND"
	allowShare = "OPTIONS, GET, HEAD, PUT, DELETE, PROPFIND, PROPPATCH, MKCOL, COPY, MOVE, LOCK, UNLOCK"
)

// MarshalXML writes a DAV:prop with each property under its own name: DAV:
// properties with the "D:" prefix, others in their namespace declared on
// the element itself.
func (ps propSet) MarshalXML(e *xml.Encoder, start xml.StartElement) error {
	if err := e.EncodeToken(start); err != nil {
		return err
	}
	for _, p := range ps {
		if err := encodeProperty(e, p); err != nil {
			return err
		}
	}
	return e.EncodeToken(start.End())
}

// encodeProperty writes one property element.
func encodeProperty(e *xml.Encoder, p property) error {
	start := propertyStart(p.Name)
	if err := e.EncodeToken(start); err != nil {
		return err
	}
	var err error
	switch {
	case p.Value != nil:
		err = e.Encode(p.Value)
	case p.Text != "":
		err = e.EncodeToken(xml.CharData(p.Text))
	}
	if err != nil {
		return err
	}
	return e.EncodeToken(xml.EndElement{Name: start.Name})
}

// propertyStart is a property's start tag with the prefixing propSet uses.
func propertyStart(n xml.Name) xml.StartElement {
	switch n.Space {
	case davNS:
		return xml.StartElement{Name: xml.Name{Local: "D:" + n.Local}}
	case "":
		return xml.StartElement{Name: xml.Name{Local: n.Local},
			Attr: []xml.Attr{{Name: xml.Name{Local: "xmlns"}, Value: ""}}}
	}
	return xml.StartElement{Name: xml.Name{Local: "x:" + n.Local},
		Attr: []xml.Attr{{Name: xml.Name{Local: "xmlns:x"}, Value: n.Space}}}
}

// writeXML sends v as an XML body with status.
func writeXML(w http.ResponseWriter, status int, v any) error {
	var buf bytes.Buffer
	buf.WriteString(xml.Header)
	if err := xml.NewEncoder(&buf).Encode(v); err != nil {
		return err
	}
	w.Header().Set(headerContentType, `application/xml; charset="utf-8"`)
	w.Header().Set(headerContentLength, strconv.Itoa(buf.Len()))
	w.WriteHeader(status)
	_, _ = w.Write(buf.Bytes())
	return nil
}

// writeMultistatus sends a 207.
func writeMultistatus(w http.ResponseWriter, responses []msResponse) error {
	return writeXML(w, http.StatusMultiStatus, multistatus{NS: davNS, Responses: responses})
}

// writeFailure answers an error: its status, and a DAV:error body when it
// names a precondition, else the bare status text. Never the error's own
// text beyond that, so no path or OS message reaches the client.
func writeFailure(w http.ResponseWriter, err error) {
	code := statusOf(err)
	if se, ok := err.(*statusError); ok && se.cond != "" {
		body := davErrorXML{NS: davNS, Cond: conditionXML{XMLName: xml.Name{Local: "D:" + se.cond}, Hrefs: se.hrefs}}
		_ = writeXML(w, code, body)
		return
	}
	writeText(w, code)
}

// writeText sends a status with its text as a plain body.
func writeText(w http.ResponseWriter, code int) {
	w.Header().Set(headerContentType, "text/plain; charset=utf-8")
	w.WriteHeader(code)
	_, _ = w.Write([]byte(http.StatusText(code) + "\n"))
}

// writeEmpty sends a status with no body.
func writeEmpty(w http.ResponseWriter, code int) {
	w.Header().Set(headerContentLength, "0")
	w.WriteHeader(code)
}

// writeUnauthorized asks for Basic credentials.
func writeUnauthorized(w http.ResponseWriter) {
	w.Header().Set("WWW-Authenticate", `Basic realm="fssd", charset="UTF-8"`)
	writeText(w, http.StatusUnauthorized)
}

// writeLockedOut answers a sign-in refused for too many failures. No
// WWW-Authenticate: a client must not prompt for a password it cannot use.
func writeLockedOut(w http.ResponseWriter) {
	w.Header().Set("Retry-After", "300")
	writeText(w, http.StatusTooManyRequests)
}

// setCommonHeaders are on every response.
func setCommonHeaders(w http.ResponseWriter) {
	h := w.Header()
	h.Set("X-Content-Type-Options", "nosniff")
	h.Set("Referrer-Policy", "no-referrer")
	h.Set("X-Frame-Options", "DENY")
}

// writeOptions answers OPTIONS: the DAV compliance classes and the methods.
func writeOptions(w http.ResponseWriter, root bool) {
	h := w.Header()
	h.Set("DAV", "1, 2")
	h.Set("MS-Author-Via", "DAV")
	h.Set("Allow", allowShare)
	if root {
		h.Set("Allow", allowRoot)
	}
	writeEmpty(w, http.StatusOK)
}

// setDownloadHeaders prepares a file's GET: type by extension, entity tag,
// a sandboxing policy, and attachment for any type a browser would run.
func setDownloadHeaders(w http.ResponseWriter, info fsys.Info) {
	h := w.Header()
	ctype := contentTypeFor(info.Name)
	h.Set(headerContentType, ctype)
	h.Set("ETag", etagOf(info))
	h.Set("Content-Security-Policy", cspFiles)
	if mustDownload(ctype) {
		h.Set("Content-Disposition", mime.FormatMediaType("attachment", map[string]string{"filename": info.Name}))
	}
}

// writeListing sends a collection as a minimal HTML page, every name
// escaped, under a policy that allows no script at all.
func writeListing(w http.ResponseWriter, r *http.Request, title string, items []listingItem) {
	var b bytes.Buffer
	b.WriteString("<!doctype html><meta charset=\"utf-8\"><title>")
	b.WriteString(html.EscapeString(title))
	b.WriteString("</title><h1>")
	b.WriteString(html.EscapeString(title))
	b.WriteString("</h1><ul>")
	for _, it := range items {
		b.WriteString(listingRow(it))
	}
	b.WriteString("</ul>")
	h := w.Header()
	h.Set(headerContentType, "text/html; charset=utf-8")
	h.Set("Content-Security-Policy", cspListing)
	h.Set(headerContentLength, strconv.Itoa(b.Len()))
	w.WriteHeader(http.StatusOK)
	if r.Method != http.MethodHead {
		_, _ = w.Write(b.Bytes())
	}
}

// listingRow is one escaped <li> of a listing.
func listingRow(it listingItem) string {
	name := it.Name
	if it.Dir {
		name += "/"
	}
	return `<li><a href="` + html.EscapeString(it.Href) + `">` + html.EscapeString(name) + "</a></li>"
}

// activeLockOf is a lock as DAV:activelock shows it. The token is shown
// only to the lock's owner: nobody else could use it anyway (conflict
// checks the owner), and it need not be handed around.
func activeLockOf(l lockInfo, viewer string) activeLockXML {
	a := activeLockXML{
		Scope:   scopeOf(l.Exclusive),
		Depth:   formatDepth(l.Infinite),
		Timeout: formatTimeout(l.Timeout),
		Root:    hrefXML{Href: l.Href},
	}
	if l.Owner.Href != "" || l.Owner.Text != "" {
		a.Owner = &ownerXML{Href: l.Owner.Href, Text: l.Owner.Text}
	}
	if l.User == viewer {
		a.Token = &hrefXML{Href: l.Token}
	}
	return a
}

// scopeOf is a DAV:lockscope.
func scopeOf(exclusive bool) lockScopeXML {
	if exclusive {
		return lockScopeXML{Exclusive: &emptyElem{}}
	}
	return lockScopeXML{Shared: &emptyElem{}}
}

// writeLockResponse answers a granted or refreshed LOCK.
func writeLockResponse(w http.ResponseWriter, status int, l lockInfo, viewer string) error {
	w.Header().Set("Lock-Token", "<"+l.Token+">")
	body := lockResponseXML{NS: davNS, Discovery: lockDiscoveryXML{Locks: []activeLockXML{activeLockOf(l, viewer)}}}
	return writeXML(w, status, body)
}
