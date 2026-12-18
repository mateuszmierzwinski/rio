package webdav

import (
	"encoding/xml"
	"log/slog"
	"net/http"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Config is one WebDAV listener's settings. A zero field takes its default
// (withDefaults, utils.go); the defaults are the documented values below.
type Config struct {
	// Prefix is the URL path the namespace hangs under ("/dav"); "" for "/".
	Prefix string
	// MaxXMLBytes caps a request body that is XML (PROPFIND, PROPPATCH,
	// LOCK). Default 1 MiB.
	MaxXMLBytes int64
	// MaxXMLDepth caps element nesting in such a body. Default 32.
	MaxXMLDepth int
	// MaxXMLNodes caps the number of elements in such a body. Default 4096.
	MaxXMLNodes int
	// MaxPropfindEntries caps the responses one PROPFIND (or one collection
	// listing) may produce; past it the answer is 507. Default 10,000.
	MaxPropfindEntries int
	// MaxCopyEntries caps the entries one COPY may create. Default 100,000.
	MaxCopyEntries int
	// MaxPutBytes caps one PUT body; 0 is unlimited (the volume decides).
	MaxPutBytes int64
	// MaxLockTimeout is the longest lock granted ("Infinite" asks get this).
	// Default 1 hour.
	MaxLockTimeout time.Duration
	// MaxLocks caps live locks in total (default 10,000); MaxLocksPerUser
	// caps one user's (default 1,000).
	MaxLocks        int
	MaxLocksPerUser int
	// MaxIfHeaderBytes caps the If header (IIS CVE-2017-7269). Default 4 KiB.
	MaxIfHeaderBytes int
	// MaxConns caps open connections (default 256); MaxConnsPerIP caps one
	// address's (default 32). Connections past either are closed at once.
	MaxConns      int
	MaxConnsPerIP int
	// ReadHeaderTimeout (default 10 s), IdleTimeout (default 120 s) and
	// MaxHeaderBytes (default 64 KiB) go to the http.Server.
	ReadHeaderTimeout time.Duration
	IdleTimeout       time.Duration
	MaxHeaderBytes    int
	// ShutdownTimeout is how long Serve lets running requests finish once
	// its context ends before closing their connections. Default 5 s.
	ShutdownTimeout time.Duration
}

// Deps are what the server is built on: the shares, the sign-in, a logger.
type Deps struct {
	Directory shares.Directory
	Auth      auth.Authenticator
	Log       *slog.Logger
}

// davNS is the DAV: namespace; every element this server writes is in it,
// under the "D:" prefix (some Windows clients do not resolve a default
// namespace on DAV: elements reliably, so the prefix is always explicit).
const davNS = "DAV:"

// Depth header values (RFC 4918 §10.2).
const (
	depthZero     = 0
	depthOne      = 1
	depthInfinity = -1
)

// propfindMode is which of RFC 4918 §9.1's three forms a PROPFIND asks.
type propfindMode int

const (
	modeAllProp propfindMode = iota
	modePropName
	modeProp
)

// env is what every method handler shares: configuration and the
// interfaces it serves through. One per server.
type env struct {
	cfg   Config
	dir   shares.Directory
	auth  auth.Authenticator
	locks lockTable
	log   *slog.Logger
	start time.Time
}

// target is the resource a request names: "/" (share ""), a share's root
// (name ""), or an entry of a share.
type target struct {
	share string
	name  string
	tree  fsys.Tree
}

// exchange is one request being served, after sign-in and resolution.
type exchange struct {
	w   http.ResponseWriter
	r   *http.Request
	who auth.Principal
	res target
}

// lockOwner is what a LOCK's DAV:owner said, kept as text only: an href, or
// the element's character data. Arbitrary XML is never stored or echoed.
type lockOwner struct {
	Href string
	Text string
}

// lockRequest is a LOCK being granted.
type lockRequest struct {
	Root      string // lock key of the locked resource
	Href      string // its href, for lockroot and 423 bodies
	User      string
	Exclusive bool
	Infinite  bool
	Owner     lockOwner
	Timeout   time.Duration
}

// lockInfo is a granted lock.
type lockInfo struct {
	lockRequest
	Token   string
	Expires time.Time
}

// writeScope is what a write touches, for the lock check: the resource,
// whether everything beneath it too (DELETE, MOVE, overwrite), and whether
// it adds or removes a member of its parent collection.
type writeScope struct {
	Key        string
	Subtree    bool
	Membership bool
}

// ifCondition is one condition of an If header list: a state token or an
// entity tag, possibly negated.
type ifCondition struct {
	Not   bool
	Token string
	ETag  string
}

// ifList is one parenthesised list, with the resource tag it applies to
// ("" for the request's resource).
type ifList struct {
	Tag        string
	Conditions []ifCondition
}

// xmlNode is one element of a parsed request body: its name, its child
// elements and its character data.
type xmlNode struct {
	Name     xml.Name
	Children []*xmlNode
	Text     string
}

// propfindRequest is a parsed PROPFIND body.
type propfindRequest struct {
	Mode  propfindMode
	Names []xml.Name // modeProp: the asked names; modeAllProp: DAV:include
}

// lockinfoRequest is a parsed LOCK body.
type lockinfoRequest struct {
	Exclusive bool
	Owner     lockOwner
}

// davEntry is one resource a PROPFIND describes.
type davEntry struct {
	Href        string
	Key         string
	DisplayName string
	Info        fsys.Info
	Usage       *usageCache // nil for "/", which is on no volume
}

// usageCache is a volume's usage, asked of the Tree at most once per request.
type usageCache struct {
	tree  fsys.Tree
	done  bool
	free  int64
	total int64
	err   error
}

// propContext is what a propertySource reads: the entry and who asks.
type propContext struct {
	entry davEntry
	locks lockTable
	user  string
}

// listingItem is one row of the HTML listing a browser's GET of a
// collection receives.
type listingItem struct {
	Href string
	Name string
	Dir  bool
}

// ---- XML response shapes (RFC 4918 §14) ----

// multistatus is a 207 body.
type multistatus struct {
	XMLName   xml.Name     `xml:"D:multistatus"`
	NS        string       `xml:"xmlns:D,attr"`
	Responses []msResponse `xml:"D:response"`
}

// msResponse is one resource's answer in a multistatus.
type msResponse struct {
	Href      string     `xml:"D:href"`
	Propstats []propstat `xml:"D:propstat,omitempty"`
	Status    string     `xml:"D:status,omitempty"`
}

// propstat is a group of properties sharing a status.
type propstat struct {
	Prop   propSet `xml:"D:prop"`
	Status string  `xml:"D:status"`
}

// propSet is a DAV:prop's properties; it marshals itself (output.go) because
// each property's element name is chosen at run time.
type propSet []property

// property is one property element: its name, and either a nested value
// (Value, itself marshallable) or text.
type property struct {
	Name  xml.Name
	Text  string
	Value any
}

// emptyElem is an element with no content (<D:exclusive/>).
type emptyElem struct{}

// collectionType is resourcetype's value for a collection.
type collectionType struct {
	XMLName xml.Name `xml:"D:collection"`
}

// lockScopeXML is DAV:lockscope: exactly one of its fields is set.
type lockScopeXML struct {
	Exclusive *emptyElem `xml:"D:exclusive"`
	Shared    *emptyElem `xml:"D:shared"`
}

// lockTypeXML is DAV:locktype; write is the only type there is.
type lockTypeXML struct {
	Write emptyElem `xml:"D:write"`
}

// lockEntryXML is one DAV:supportedlock entry.
type lockEntryXML struct {
	XMLName xml.Name     `xml:"D:lockentry"`
	Scope   lockScopeXML `xml:"D:lockscope"`
	Type    lockTypeXML  `xml:"D:locktype"`
}

// hrefXML is an element holding one DAV:href.
type hrefXML struct {
	Href string `xml:"D:href"`
}

// ownerXML is DAV:owner as this server writes it back: href or text.
type ownerXML struct {
	Href string `xml:"D:href,omitempty"`
	Text string `xml:",chardata"`
}

// activeLockXML is one DAV:activelock.
type activeLockXML struct {
	XMLName xml.Name     `xml:"D:activelock"`
	Type    lockTypeXML  `xml:"D:locktype"`
	Scope   lockScopeXML `xml:"D:lockscope"`
	Depth   string       `xml:"D:depth"`
	Owner   *ownerXML    `xml:"D:owner,omitempty"`
	Timeout string       `xml:"D:timeout"`
	Token   *hrefXML     `xml:"D:locktoken,omitempty"`
	Root    hrefXML      `xml:"D:lockroot"`
}

// lockDiscoveryXML is DAV:lockdiscovery.
type lockDiscoveryXML struct {
	Locks []activeLockXML
}

// lockResponseXML is a LOCK's 200/201 body: a DAV:prop with lockdiscovery.
type lockResponseXML struct {
	XMLName   xml.Name         `xml:"D:prop"`
	NS        string           `xml:"xmlns:D,attr"`
	Discovery lockDiscoveryXML `xml:"D:lockdiscovery"`
}

// conditionXML is the precondition element of a DAV:error body; its
// XMLName is set to the condition at run time.
type conditionXML struct {
	XMLName xml.Name
	Hrefs   []string `xml:"D:href"`
}

// davErrorXML is a DAV:error body (RFC 4918 §16).
type davErrorXML struct {
	XMLName xml.Name     `xml:"D:error"`
	NS      string       `xml:"xmlns:D,attr"`
	Cond    conditionXML // named by its XMLName at run time
}

// statusPair is one row of the error-to-status table (utils.go).
type statusPair struct {
	err  error
	code int
}
