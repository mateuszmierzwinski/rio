package nettools

import (
	"sort"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// gatherInterfaces is every interface with its addresses and counters, in
// index order (lo first).
func gatherInterfaces(sys System) ([]iface, error) {
	links, err := sys.Links()
	if err != nil {
		return nil, err
	}
	addrs, err := sys.Addrs()
	if err != nil {
		return nil, err
	}
	stats, err := sys.DevStats()
	if err != nil {
		return nil, err
	}
	sort.Slice(links, func(i, j int) bool { return links[i].Index < links[j].Index })
	out := make([]iface, 0, len(links))
	for _, l := range links {
		out = append(out, iface{link: l, addrs: addrsOf(addrs, l.Index), stats: stats[l.Name]})
	}
	return out, nil
}

// addrsOf is the addresses on the link with this index.
func addrsOf(addrs []netinfo.Addr, index int) []netinfo.Addr {
	var mine []netinfo.Addr
	for _, a := range addrs {
		if a.Index == index {
			mine = append(mine, a)
		}
	}
	return mine
}

// linkNames is each link's name by index, for the route table's Iface.
func linkNames(sys System) map[int]string {
	names := map[int]string{}
	links, err := sys.Links()
	if err != nil {
		return names
	}
	for _, l := range links {
		names[l.Index] = l.Name
	}
	return names
}
