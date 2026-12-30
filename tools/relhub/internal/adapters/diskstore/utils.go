// SPDX-License-Identifier: MIT

package diskstore

import (
	"encoding/json"
	"path/filepath"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// releasePath is the directory of one release under the releases tree, or
// "" when any part is outside its grammar. Nothing becomes a path here
// without passing the grammar first, whatever the callers already checked.
func releasePath(tree string, wanted manifest.Manifest) string {
	if !manifest.ValidName(wanted.Name) || !manifest.ValidVersion(wanted.Version) || !manifest.ValidTarget(wanted.Target) {
		return ""
	}
	return filepath.Join(tree, wanted.Name, wanted.Version, wanted.Target)
}

// decodeRelease reads a stored release.json and accepts it only when it is a
// valid manifest and describes the directory it was found in: a file moved
// or edited by hand cannot make the hub announce a release it does not hold.
func decodeRelease(text []byte, found manifest.Manifest) (proto.Release, bool) {
	var release proto.Release
	if err := json.Unmarshal(text, &release); err != nil {
		return proto.Release{}, false
	}
	if manifest.Validate(release.Manifest) != nil {
		return proto.Release{}, false
	}
	if release.Name != found.Name || release.Version != found.Version || release.Target != found.Target {
		return proto.Release{}, false
	}
	return release, true
}
