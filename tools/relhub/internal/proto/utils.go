// SPDX-License-Identifier: MIT

package proto

import "mattmierzwinski.com/rio/tools/relhub/internal/manifest"

// DownloadPath is where the hub serves the artifact a manifest names. Every
// part is inside its grammar once the manifest validated, so no escaping is
// needed and none is done.
func DownloadPath(m manifest.Manifest) string {
	return PathDownload + m.Name + "/" + m.Version + "/" + m.Target
}

// Newest is the release with the highest version among those for target
// (any target when it is empty). Releases whose version is outside the
// grammar are passed over.
func Newest(releases []Release, target string) (Release, bool) {
	var best Release
	found := false
	for _, release := range releases {
		if target != "" && release.Target != target {
			continue
		}
		if !manifest.ValidVersion(release.Version) {
			continue
		}
		if order, _ := manifest.Compare(release.Version, best.Version); !found || order > 0 {
			best, found = release, true
		}
	}
	return best, found
}
