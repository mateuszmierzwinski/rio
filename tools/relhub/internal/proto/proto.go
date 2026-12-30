// SPDX-License-Identifier: MIT

// Package proto is the wire contract of the release hub: the paths it
// answers, the fields of the publish form and the index document.
package proto

// The hub's paths.
const (
	PathIndex    = "/api/index.json"
	PathPublish  = "/api/publish"
	PathHealth   = "/healthz"
	PathDownload = "/dl/"
)

// HeaderDigest carries an artifact's SHA-256 on a download. It is a
// convenience for people: rio-get takes the digest from the signed manifest.
const HeaderDigest = "X-Rio-Sha256"

// The fields of the publish form. The artifact is the last part, so the hub
// can refuse a release before it reads a byte of it.
const (
	FieldName        = "name"
	FieldVersion     = "version"
	FieldTarget      = "target"
	FieldSHA256      = "sha256"
	FieldSize        = "size"
	FieldDescription = "description"
	FieldSignature   = "signature"
	FieldKeyID       = "key_id"
	FieldArtifact    = "artifact"
)
