package s3

import (
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

func TestAsS3Error(t *testing.T) {
	cases := []struct {
		in   error
		want *s3Error
	}{
		{errNoSuchBucket, errNoSuchBucket},
		{fmt.Errorf("wrapped: %w", errBadDigest), errBadDigest},
		{fsys.ErrNotFound, errNoSuchKey},
		{fsys.ErrReadOnly, errAccessDenied},
		{fsys.ErrNoSpace, errStorageFull},
		{&http.MaxBytesError{Limit: 1}, errEntityTooLarge},
		{io.ErrUnexpectedEOF, errIncompleteBody},
		{os.ErrDeadlineExceeded, errRequestTimeout},
		{errors.New("open /srv/secret/path: permission denied"), errInternal},
	}
	for _, c := range cases {
		if got := asS3Error(c.in); got != c.want {
			t.Errorf("asS3Error(%v) = %s; want %s", c.in, got.Code, c.want.Code)
		}
	}
	if errInternal.Error() != "InternalError: "+errInternal.Message {
		t.Fatal("Error()")
	}
}
