package webdav

import (
	"bytes"
	"encoding/xml"
	"errors"
	"io"
	"strings"
)

// maxOwnerBytes caps the DAV:owner text a lock keeps.
const maxOwnerBytes = 1024

// xmlTreeBuilder turns a request body's token stream into an xmlNode tree,
// bounding nesting depth and element count. A DOCTYPE (and so any entity
// declaration — XXE, billion laughs) is refused outright; encoding/xml
// itself never expands an entity it was not given, so an undeclared
// reference is a parse error too.
type xmlTreeBuilder struct {
	stack    []*xmlNode
	root     *xmlNode
	nodes    int
	maxDepth int
	maxNodes int
}

// parseXMLBody parses a request body into its root element. The body is
// already capped in size by the caller (readXMLBody).
func parseXMLBody(body []byte, maxDepth, maxNodes int) (*xmlNode, error) {
	dec := xml.NewDecoder(bytes.NewReader(body))
	dec.Strict = true
	b := &xmlTreeBuilder{maxDepth: maxDepth, maxNodes: maxNodes}
	for {
		tok, err := dec.Token()
		if errors.Is(err, io.EOF) {
			break
		}
		if err != nil {
			return nil, errBadXML
		}
		if err := b.add(tok); err != nil {
			return nil, err
		}
	}
	if b.root == nil || len(b.stack) != 0 {
		return nil, errBadXML
	}
	return b.root, nil
}

// add feeds one token to the tree.
func (b *xmlTreeBuilder) add(tok xml.Token) error {
	switch t := tok.(type) {
	case xml.StartElement:
		return b.open(t.Name)
	case xml.EndElement:
		b.stack = b.stack[:len(b.stack)-1]
	case xml.CharData:
		if len(b.stack) > 0 {
			top := b.stack[len(b.stack)-1]
			top.Text += string(t)
		}
	case xml.Directive:
		return errXMLDoctype
	}
	return nil
}

// open starts an element under the current one, enforcing the caps and the
// single root.
func (b *xmlTreeBuilder) open(name xml.Name) error {
	b.nodes++
	if len(b.stack) >= b.maxDepth {
		return errXMLTooDeep
	}
	if b.nodes > b.maxNodes {
		return errXMLTooLarge
	}
	n := &xmlNode{Name: name}
	if len(b.stack) == 0 {
		if b.root != nil {
			return errBadXML
		}
		b.root = n
	} else {
		parent := b.stack[len(b.stack)-1]
		parent.Children = append(parent.Children, n)
	}
	b.stack = append(b.stack, n)
	return nil
}

// isDAV reports whether a node is the DAV: element local.
func isDAV(n *xmlNode, local string) bool {
	return n != nil && n.Name.Space == davNS && n.Name.Local == local
}

// child is a node's first DAV: child named local, or nil.
func child(n *xmlNode, local string) *xmlNode {
	for _, c := range n.Children {
		if isDAV(c, local) {
			return c
		}
	}
	return nil
}

// childNames is the element names of a node's children.
func childNames(n *xmlNode) []xml.Name {
	if n == nil {
		return nil
	}
	out := make([]xml.Name, 0, len(n.Children))
	for _, c := range n.Children {
		out = append(out, c.Name)
	}
	return out
}

// parsePropfind reads a PROPFIND body (RFC 4918 §14.20); nil is allprop.
func parsePropfind(root *xmlNode) (propfindRequest, error) {
	if root == nil {
		return propfindRequest{Mode: modeAllProp}, nil
	}
	if !isDAV(root, "propfind") {
		return propfindRequest{}, errBadXML
	}
	switch {
	case child(root, "propname") != nil:
		return propfindRequest{Mode: modePropName}, nil
	case child(root, "allprop") != nil:
		return propfindRequest{Mode: modeAllProp, Names: childNames(child(root, "include"))}, nil
	case child(root, "prop") != nil:
		return propfindRequest{Mode: modeProp, Names: childNames(child(root, "prop"))}, nil
	}
	return propfindRequest{}, errBadXML
}

// parseProppatch reads a PROPPATCH body (RFC 4918 §14.19): the names of
// every property set or removed, in document order.
func parseProppatch(root *xmlNode) ([]xml.Name, error) {
	if !isDAV(root, "propertyupdate") {
		return nil, errBadXML
	}
	var names []xml.Name
	for _, op := range root.Children {
		if !isDAV(op, "set") && !isDAV(op, "remove") {
			continue
		}
		names = append(names, childNames(child(op, "prop"))...)
	}
	if len(names) == 0 {
		return nil, errBadXML
	}
	return names, nil
}

// parseLockinfo reads a LOCK body (RFC 4918 §14.11).
func parseLockinfo(root *xmlNode) (lockinfoRequest, error) {
	if !isDAV(root, "lockinfo") {
		return lockinfoRequest{}, errBadXML
	}
	scope, kind := child(root, "lockscope"), child(root, "locktype")
	if scope == nil || kind == nil || child(kind, "write") == nil {
		return lockinfoRequest{}, errBadXML
	}
	exclusive := child(scope, "exclusive") != nil
	if !exclusive && child(scope, "shared") == nil {
		return lockinfoRequest{}, errBadXML
	}
	owner, err := ownerOf(child(root, "owner"))
	if err != nil {
		return lockinfoRequest{}, err
	}
	return lockinfoRequest{Exclusive: exclusive, Owner: owner}, nil
}

// ownerOf is a DAV:owner as text: its href if it has one, else its own
// character data. Longer than maxOwnerBytes is refused.
func ownerOf(n *xmlNode) (lockOwner, error) {
	if n == nil {
		return lockOwner{}, nil
	}
	var o lockOwner
	if h := child(n, "href"); h != nil {
		o.Href = strings.TrimSpace(h.Text)
	} else {
		o.Text = strings.TrimSpace(n.Text)
	}
	if len(o.Href)+len(o.Text) > maxOwnerBytes {
		return lockOwner{}, errXMLTooLarge
	}
	return o, nil
}
