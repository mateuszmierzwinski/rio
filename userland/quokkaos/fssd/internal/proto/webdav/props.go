package webdav

import (
	"encoding/xml"
	"net/http"
	"slices"
	"strconv"
	"time"
)

// davName is a DAV: element name.
func davName(local string) xml.Name {
	return xml.Name{Space: davNS, Local: local}
}

// allpropNames are what allprop returns, in this order. The RFC 4331
// quota properties are left out of allprop as that RFC asks, and answered
// only when named.
var allpropNames = []xml.Name{
	davName("displayname"), davName("resourcetype"), davName("getcontentlength"),
	davName("getcontenttype"), davName("getlastmodified"), davName("creationdate"),
	davName("getetag"), davName("supportedlock"), davName("lockdiscovery"),
}

// liveProps are the properties this server knows, by name.
var liveProps = map[xml.Name]propertySource{
	davName("displayname"):           displayNameProp{},
	davName("resourcetype"):          resourceTypeProp{},
	davName("getcontentlength"):      contentLengthProp{},
	davName("getcontenttype"):        contentTypeProp{},
	davName("getlastmodified"):       lastModifiedProp{},
	davName("creationdate"):          creationDateProp{},
	davName("getetag"):               etagProp{},
	davName("supportedlock"):         supportedLockProp{},
	davName("lockdiscovery"):         lockDiscoveryProp{},
	davName("quota-available-bytes"): quotaAvailableProp{},
	davName("quota-used-bytes"):      quotaUsedProp{},
}

type displayNameProp struct{}

func (displayNameProp) value(c *propContext) (property, bool) {
	return property{Text: c.entry.DisplayName}, true
}

type resourceTypeProp struct{}

func (resourceTypeProp) value(c *propContext) (property, bool) {
	if c.entry.Info.Dir {
		return property{Value: collectionType{}}, true
	}
	return property{}, true
}

type contentLengthProp struct{}

func (contentLengthProp) value(c *propContext) (property, bool) {
	if c.entry.Info.Dir {
		return property{}, false
	}
	return property{Text: strconv.FormatInt(c.entry.Info.Size, 10)}, true
}

type contentTypeProp struct{}

func (contentTypeProp) value(c *propContext) (property, bool) {
	if c.entry.Info.Dir {
		return property{}, false
	}
	return property{Text: contentTypeFor(c.entry.Info.Name)}, true
}

type lastModifiedProp struct{}

func (lastModifiedProp) value(c *propContext) (property, bool) {
	return property{Text: c.entry.Info.ModTime.UTC().Format(http.TimeFormat)}, true
}

// creationDateProp: a Tree keeps no birth time, so this is the
// modification time — what most servers on POSIX filesystems answer.
type creationDateProp struct{}

func (creationDateProp) value(c *propContext) (property, bool) {
	return property{Text: c.entry.Info.ModTime.UTC().Format(time.RFC3339)}, true
}

type etagProp struct{}

func (etagProp) value(c *propContext) (property, bool) {
	if c.entry.Key == "" {
		return property{}, false
	}
	return property{Text: etagOf(c.entry.Info)}, true
}

// supportedLockProp: exclusive and shared write locks, on everything but
// "/" (which cannot be locked).
type supportedLockProp struct{}

func (supportedLockProp) value(c *propContext) (property, bool) {
	if c.entry.Key == "" {
		return property{}, true
	}
	return property{Value: []lockEntryXML{
		{Scope: scopeOf(true)},
		{Scope: scopeOf(false)},
	}}, true
}

type lockDiscoveryProp struct{}

func (lockDiscoveryProp) value(c *propContext) (property, bool) {
	locks := c.locks.discover(c.entry.Key)
	out := make([]activeLockXML, 0, len(locks))
	for _, l := range locks {
		out = append(out, activeLockOf(l, c.user))
	}
	return property{Value: out}, true
}

type quotaAvailableProp struct{}

func (quotaAvailableProp) value(c *propContext) (property, bool) {
	free, _, ok := c.entry.Usage.get()
	if !ok {
		return property{}, false
	}
	return property{Text: strconv.FormatInt(free, 10)}, true
}

// quotaUsedProp is the volume's used bytes: a share has no quota of its
// own, so the volume it lives on is the honest answer (RFC 4331 §3 allows
// the figure to cover more than the collection).
type quotaUsedProp struct{}

func (quotaUsedProp) value(c *propContext) (property, bool) {
	free, total, ok := c.entry.Usage.get()
	if !ok {
		return property{}, false
	}
	return property{Text: strconv.FormatInt(max(total-free, 0), 10)}, true
}

// get is the volume's free and total bytes, asked once; false when there is
// no volume ("/") or the Tree could not say.
func (u *usageCache) get() (int64, int64, bool) {
	if u == nil || u.tree == nil {
		return 0, 0, false
	}
	if !u.done {
		u.free, u.total, u.err = u.tree.Usage()
		u.done = true
	}
	return u.free, u.total, u.err == nil
}

// lookupProps splits names into the properties the entry has (with their
// values) and the names it has not.
func lookupProps(c *propContext, names []xml.Name) (propSet, propSet) {
	var found, missing propSet
	for _, n := range names {
		src, ok := liveProps[n]
		if !ok {
			missing = append(missing, property{Name: n})
			continue
		}
		p, ok := src.value(c)
		p.Name = n
		if ok {
			found = append(found, p)
		} else {
			missing = append(missing, property{Name: n})
		}
	}
	return found, missing
}

// propResponse is one entry's PROPFIND answer for a request.
func propResponse(c *propContext, req propfindRequest) msResponse {
	switch req.Mode {
	case modePropName:
		found, _ := lookupProps(c, allpropNames)
		return buildResponse(c.entry.Href, namesOnly(found), nil)
	case modeAllProp:
		found, _ := lookupProps(c, allpropNames)
		more, missing := lookupProps(c, extraNames(req.Names))
		return buildResponse(c.entry.Href, append(found, more...), missing)
	}
	found, missing := lookupProps(c, req.Names)
	return buildResponse(c.entry.Href, found, missing)
}

// extraNames are allprop's DAV:include names not already in allprop.
func extraNames(names []xml.Name) []xml.Name {
	var out []xml.Name
	for _, n := range names {
		if !slices.Contains(allpropNames, n) {
			out = append(out, n)
		}
	}
	return out
}

// namesOnly is a property set with the values dropped (propname).
func namesOnly(ps propSet) propSet {
	out := make(propSet, 0, len(ps))
	for _, p := range ps {
		out = append(out, property{Name: p.Name})
	}
	return out
}

// buildResponse is a response with a 200 propstat for found and a 404 one
// for missing, each only when it has a property.
func buildResponse(href string, found, missing propSet) msResponse {
	r := msResponse{Href: href}
	if len(found) > 0 {
		r.Propstats = append(r.Propstats, propstat{Prop: found, Status: statusLine(http.StatusOK)})
	}
	if len(missing) > 0 {
		r.Propstats = append(r.Propstats, propstat{Prop: missing, Status: statusLine(http.StatusNotFound)})
	}
	return r
}
