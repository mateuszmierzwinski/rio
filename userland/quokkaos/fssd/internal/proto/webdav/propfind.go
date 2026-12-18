package webdav

import (
	"net/http"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// optionsHandler answers OPTIONS on a share (OPTIONS of "/" is answered by
// the dispatcher, before sign-in).
type optionsHandler struct{}

func (optionsHandler) handle(x *exchange) error {
	writeOptions(x.w, x.res.isRoot())
	return nil
}

// propfindHandler answers PROPFIND (RFC 4918 §9.1) at Depth 0 or 1.
//
// Depth infinity is refused with 403 and DAV:propfind-finite-depth: one
// request must not walk a whole volume. An absent Depth header is taken as
// 1, as Apache's and SabreDAV's servers do, rather than as the RFC's
// infinity, because the refusal would then break clients that omit it.
type propfindHandler struct {
	env *env
}

func (h *propfindHandler) handle(x *exchange) error {
	depth, err := parseDepth(x.r.Header.Get("Depth"), depthOne)
	if err != nil {
		return err
	}
	if depth == depthInfinity {
		return newCondition(http.StatusForbidden, "propfind-finite-depth")
	}
	req, err := h.readRequest(x)
	if err != nil {
		return err
	}
	entries, err := h.collect(x, depth)
	if err != nil {
		return err
	}
	out := make([]msResponse, 0, len(entries))
	for _, e := range entries {
		out = append(out, propResponse(&propContext{entry: e, locks: h.env.locks, user: x.who.User}, req))
	}
	return writeMultistatus(x.w, out)
}

// readRequest parses the body; an empty one is allprop.
func (h *propfindHandler) readRequest(x *exchange) (propfindRequest, error) {
	root, err := h.env.readXML(x.r)
	if err != nil {
		return propfindRequest{}, err
	}
	return parsePropfind(root)
}

// collect is the entries the PROPFIND describes: the target, and at Depth
// 1 its members, up to MaxPropfindEntries (507 past it).
func (h *propfindHandler) collect(x *exchange, depth int) ([]davEntry, error) {
	if x.res.isRoot() {
		return h.collectRoot(x, depth)
	}
	self, err := h.env.entryOf(x.res, &usageCache{tree: x.res.tree})
	if err != nil {
		return nil, err
	}
	if depth == depthZero || !self.Info.Dir {
		return []davEntry{self}, nil
	}
	members, err := h.env.members(x.res, self.Usage)
	if err != nil {
		return nil, err
	}
	return append([]davEntry{self}, members...), nil
}

// collectRoot is "/" and, at Depth 1, each share the caller may use.
func (h *propfindHandler) collectRoot(x *exchange, depth int) ([]davEntry, error) {
	root := davEntry{Href: h.env.href(target{}, true), Info: fsys.Info{Name: "/", Dir: true, ModTime: h.env.start}}
	if depth == depthZero {
		return []davEntry{root}, nil
	}
	views, err := h.env.dir.Shares(x.r.Context(), x.who, shares.WebDAV)
	if err != nil {
		return nil, err
	}
	if len(views)+1 > h.env.cfg.MaxPropfindEntries {
		return nil, newStatus(http.StatusInsufficientStorage)
	}
	out := []davEntry{root}
	for _, v := range views {
		if e, err := h.env.shareEntry(x, v.Name); err == nil {
			out = append(out, e)
		}
	}
	return out, nil
}

// shareEntry is a share's root as an entry of "/".
func (e *env) shareEntry(x *exchange, share string) (davEntry, error) {
	t, err := e.resolve(x, share, "")
	if err != nil {
		return davEntry{}, err
	}
	return e.entryOf(t, &usageCache{tree: t.tree})
}

// entryOf describes one resource of a share.
func (e *env) entryOf(t target, u *usageCache) (davEntry, error) {
	info, err := t.tree.Stat(t.name)
	if err != nil {
		return davEntry{}, err
	}
	name := info.Name
	if t.name == "" {
		name = t.share
	}
	return davEntry{Href: e.href(t, info.Dir), Key: t.key(), DisplayName: name, Info: info, Usage: u}, nil
}

// members describes a collection's entries, sharing its volume's usage.
func (e *env) members(t target, u *usageCache) ([]davEntry, error) {
	list, err := t.tree.List(t.name)
	if err != nil {
		return nil, err
	}
	if len(list)+1 > e.cfg.MaxPropfindEntries {
		return nil, newStatus(http.StatusInsufficientStorage)
	}
	out := make([]davEntry, 0, len(list))
	for _, info := range list {
		m := target{share: t.share, name: fsys.Join(t.name, info.Name), tree: t.tree}
		out = append(out, davEntry{Href: e.href(m, info.Dir), Key: m.key(), DisplayName: info.Name, Info: info, Usage: u})
	}
	return out, nil
}

// readXML reads a request body of at most MaxXMLBytes and parses it; nil
// for an empty body.
func (e *env) readXML(r *http.Request) (*xmlNode, error) {
	body, err := readCapped(r.Body, e.cfg.MaxXMLBytes)
	if err != nil {
		return nil, err
	}
	if len(body) == 0 {
		return nil, nil
	}
	return parseXMLBody(body, e.cfg.MaxXMLDepth, e.cfg.MaxXMLNodes)
}
