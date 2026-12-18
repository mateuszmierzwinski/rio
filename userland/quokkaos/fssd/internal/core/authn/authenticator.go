package authn

import (
	"context"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
)

// dummyHash is a bcrypt hash (cost 10) of a random string nobody knows. An
// unknown user is compared against it, so "no such user" takes as long as
// "wrong password" and the timing does not tell which names exist.
// nosemgrep: generic.secrets.security.detected-bcrypt-hash.detected-bcrypt-hash
const dummyHash = "$2a$10$.nvN2ZQWaoE2RmgV3nhjpOrGr5S0mHz2RgYyf8.RRT5fn.IVPfTru"

// authenticator is auth.Authenticator over the accounts.
type authenticator struct {
	creds  Credentials
	hasher Hasher
	clock  Clock
	policy Policy
	key    []byte // process-random HMAC key for the success cache
	guard  *lockout
	cache  *successCache
}

// New is the Authenticator. The cache key is fresh for every process, so a
// cache entry means nothing outside it.
func New(creds Credentials, hasher Hasher, clock Clock, policy Policy) (auth.Authenticator, error) {
	key := make([]byte, sha256.Size)
	if _, err := rand.Read(key); err != nil {
		return nil, ErrRandom
	}
	return &authenticator{
		creds: creds, hasher: hasher, clock: clock, policy: policy, key: key,
		guard: newLockout(policy), cache: newSuccessCache(policy.MaxTracked),
	}, nil
}

func (a *authenticator) Password(ctx context.Context, user, password, from string) (auth.Principal, error) {
	if err := ctx.Err(); err != nil {
		return auth.Principal{}, err
	}
	now := a.clock.Now()
	if a.guard.locked(from, user, now) {
		return auth.Principal{}, auth.ErrLocked
	}
	hash, admin, ok := a.creds.PasswordHash(user)
	if !ok {
		_ = a.hasher.Compare(dummyHash, password)
		a.guard.fail(from, user, now)
		return auth.Principal{}, auth.ErrDenied
	}
	if !a.checkPassword(user, hash, password) {
		a.guard.fail(from, user, now)
		return auth.Principal{}, auth.ErrDenied
	}
	a.guard.succeed(from, user)
	return auth.Principal{User: user, Admin: admin}, nil
}

// checkPassword answers from the cache when this exact (user, password) was
// checked against this exact hash recently, and runs bcrypt otherwise.
func (a *authenticator) checkPassword(user, hash, password string) bool {
	k := a.cacheKey(user, password)
	now := a.clock.Now()
	if a.cache.hit(k, user, hash, now) {
		return true
	}
	if a.hasher.Compare(hash, password) != nil {
		return false
	}
	a.cache.store(k, cached{user: user, hash: hash, expires: now.Add(a.policy.CacheTTL)}, now)
	return true
}

// cacheKey is HMAC-SHA256(processKey, user NUL password): the cache never
// holds the password, and its keys are useless without this process's key.
func (a *authenticator) cacheKey(user, password string) [sha256.Size]byte {
	m := hmac.New(sha256.New, a.key)
	m.Write([]byte(user))
	m.Write([]byte{0})
	m.Write([]byte(password))
	var out [sha256.Size]byte
	copy(out[:], m.Sum(nil))
	return out
}

// S3Key looks up an access key's owner and secret. Failures are counted
// under the owner when the key is known (so S3 and FTP share one limit) and
// under the key itself when it is not.
func (a *authenticator) S3Key(ctx context.Context, accessKey, from string) (auth.Principal, auth.Secret, error) {
	if err := ctx.Err(); err != nil {
		return auth.Principal{}, nil, err
	}
	now := a.clock.Now()
	if a.guard.locked(from, s3Subject(accessKey), now) {
		return auth.Principal{}, nil, auth.ErrLocked
	}
	user, admin, secret, ok := a.creds.S3Secret(accessKey)
	if !ok {
		a.guard.fail(from, s3Subject(accessKey), now)
		return auth.Principal{}, nil, auth.ErrDenied
	}
	if a.guard.locked(from, user, now) {
		auth.Secret(secret).Zero()
		return auth.Principal{}, nil, auth.ErrLocked
	}
	return auth.Principal{User: user, Admin: admin}, auth.Secret(secret), nil
}

func (a *authenticator) S3Failed(_ context.Context, accessKey, from string) {
	now := a.clock.Now()
	user, _, secret, ok := a.creds.S3Secret(accessKey)
	auth.Secret(secret).Zero()
	if !ok {
		user = s3Subject(accessKey)
	}
	a.guard.fail(from, user, now)
}
