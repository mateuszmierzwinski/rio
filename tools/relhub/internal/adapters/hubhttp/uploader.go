// SPDX-License-Identifier: MIT

package hubhttp

import (
	"bytes"
	"context"
	"io"
	"net/http"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/publisher"
)

// uploader is the writing side: the publish form.
type uploader struct {
	endpoint *endpoint
}

// NewUploader is the hub at base as relsign publishes to it.
func NewUploader(base string, options Options) (publisher.Uploader, error) {
	endpoint, err := newEndpoint(base, options)
	if err != nil {
		return nil, err
	}
	return &uploader{endpoint: endpoint}, nil
}

// Publish implements publisher.Uploader. The token goes into the one
// request's header and nowhere else: not into the URL, not into an error.
func (u *uploader) Publish(ctx context.Context, token []byte, release proto.Release, artifact io.Reader) error {
	parts, err := formAround(release)
	if err != nil {
		return err
	}
	body := io.MultiReader(bytes.NewReader(parts.before), artifact, bytes.NewReader(parts.after))
	request, err := http.NewRequestWithContext(ctx, http.MethodPost, u.endpoint.base.JoinPath(proto.PathPublish).String(), body)
	if err != nil {
		return err
	}
	request.ContentLength = int64(len(parts.before)) + release.Size + int64(len(parts.after))
	request.Header.Set("Content-Type", parts.contentType)
	request.Header.Set("Authorization", "Bearer "+string(token))
	response, err := u.endpoint.succeed(request, http.StatusCreated)
	if err != nil {
		return err
	}
	return response.Body.Close()
}
