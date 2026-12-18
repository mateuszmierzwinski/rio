package webdav

import (
	"encoding/xml"
	"net/http"
	"strings"
)

// win32NS is the namespace of the file-time properties Windows' redirector
// sets after every upload.
const win32NS = "urn:schemas-microsoft-com:"

// proppatchHandler answers PROPPATCH (RFC 4918 §9.2). fssd stores no dead
// properties: every property gets 403 in the multistatus, which clients
// accept as "not kept". The one exception is Windows' Win32* file-time and
// attribute properties, answered 200 without being stored — Explorer
// reports a failed copy when they are refused, and a Tree cannot set times.
// PROPPATCH is all-or-nothing, so when anything is refused the 200s
// become 424 Failed Dependency.
type proppatchHandler struct {
	env *env
}

func (h *proppatchHandler) handle(x *exchange) error {
	if err := requireShare(x.res); err != nil {
		return err
	}
	info, err := x.res.tree.Stat(x.res.name)
	if err != nil {
		return err
	}
	if err := requireWritable(x.res); err != nil {
		return err
	}
	root, err := h.env.readXML(x.r)
	if err != nil {
		return err
	}
	names, err := parseProppatch(root)
	if err != nil {
		return err
	}
	if err := h.env.checkWrite(x, writeScope{Key: x.res.key()}); err != nil {
		return err
	}
	return writeMultistatus(x.w, []msResponse{proppatchResponse(h.env.href(x.res, info.Dir), names)})
}

// proppatchResponse is the multistatus entry for the properties asked.
func proppatchResponse(href string, names []xml.Name) msResponse {
	var accepted, refused propSet
	for _, n := range names {
		if isWin32Prop(n) {
			accepted = append(accepted, property{Name: n})
		} else {
			refused = append(refused, property{Name: n})
		}
	}
	r := msResponse{Href: href}
	okStatus := http.StatusOK
	if len(refused) > 0 {
		okStatus = http.StatusFailedDependency
		r.Propstats = append(r.Propstats, propstat{Prop: refused, Status: statusLine(http.StatusForbidden)})
	}
	if len(accepted) > 0 {
		r.Propstats = append(r.Propstats, propstat{Prop: accepted, Status: statusLine(okStatus)})
	}
	return r
}

// isWin32Prop reports whether a property is one of Windows' Win32* ones.
func isWin32Prop(n xml.Name) bool {
	return n.Space == win32NS && strings.HasPrefix(n.Local, "Win32")
}
