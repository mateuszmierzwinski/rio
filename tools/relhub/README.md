# relhub — the RIO release hub

Programs for a RIO machine, published to a hub, listed on a page, and installed and updated from it (plan card E5.10).
Three programs, one Go module (`mattmierzwinski.com/rio/tools/relhub`), standard library only:

| Program | Runs on | Does |
|---|---|---|
| `relhubd` | a server on the network | stores releases, shows the release page, serves the index and the artifacts, accepts uploads |
| `relsign` | the publisher's workstation | makes the signing key, signs a release, uploads it |
| `rio-get` | the board | lists, installs, updates and verifies programs |

## The trust model, in plain words

- **The publisher signs; the board checks; the hub is only a shelf.** A release is signed with the publisher's Ed25519
  private key, which lives in one file on the publisher's machine and nowhere else. The board holds the matching public
  key in `/etc/rio/hub-keys.d/` and installs a program only when that key signed exactly what was downloaded.
- **The hub is not trusted.** It never signs and holds no private key. If it lies about a hash, a size, a version or a
  signature, serves other bytes, or offers another program under this name, `rio-get` refuses and the installed program
  stays as it was. A hub that is broken into can withhold updates; it cannot make a board run anything.
- **What is signed** is the *canonical manifest*: name, version, target, SHA-256 and size (below). The description and
  the publish date on the page are the hub's word, used for display only.
- **No going back.** The board remembers the version it installed (`/var/lib/rio-get/<name>.json`) and refuses one that
  is not higher, so a genuine old release with a known hole cannot be replayed. `-force` lifts this rule and only this
  rule: the signature is still checked.
- **The hub checks too**, so that it does not hand out what boards would refuse: an upload needs the publish token *and*
  a signature by a key in the hub's own list of trusted publishers, and its bytes must match the signed hash and size.
  Releases are immutable: a version, once published, is never replaced.
- **What this does not protect against:** a stolen private key (withdraw it by removing its `.pub` from every board), a
  hub that keeps offering an old index so that boards never learn of an update, and anything a signed program does once
  it runs. The description is not signed.

### The canonical manifest

```
"rio-release-manifest-v1\0"
u32be len(name)    name          [a-z0-9][a-z0-9-]{0,63}
u32be len(version) version       MAJOR.MINOR.BUILD, digits, no leading zeros
u32be len(target)  target        [a-z0-9][a-z0-9_]{0,31}, e.g. riscv64
u32be len(sha256)  sha256        64 lower-case hex digits
u64be size
```

Every field is length-prefixed, so no two different manifests encode to the same bytes (`a`+`1.0.10` cannot become
`a1`+`.0.10`), and the leading magic keeps the signature from meaning anything elsewhere. The signature is Ed25519 over
these bytes, carried as base64. A key's id is the first 8 bytes of the SHA-256 of the public key, in hex.
One package, `internal/manifest`, encodes it for all three programs.

## Use

### Make a key (once, on the publisher's machine)

```sh
relsign keygen -out ~/.config/rio
# key id: 3f9c…            private key: ~/.config/rio/3f9c….key (0600)      public key: ~/.config/rio/3f9c….pub
```

Give the `.pub` file to the hub (`/etc/rio/relhub-keys.d/`) and to every board (`/etc/rio/hub-keys.d/`). The `.key` file
never leaves the machine; `relsign` refuses to read one that group or others can read, and never prints it.

### Publish

```sh
relsign publish -hub http://releases.rio.lan -token-file ~/.config/rio/hub-token \
    -key ~/.config/rio/3f9c….key -name hello -version 1.1.1798000000 -target riscv64 \
    -file bazel-bin/…/hello_riscv64 -description "Says hello"
```

`relsign sign` (the same flags without `-hub` and `-token-file`) prints the manifest and the signature and uploads
nothing. The version is RIO's `MAJOR.MINOR.BUILD` (CLAUDE.md Rule 28): the series from `version.bzl` and the build's
unix timestamp, so a newer build is always a higher version.

### Install and update (on the board)

`/etc/rio/hub.conf`:

```
hub    = http://releases.rio.lan     # required
keys   = /etc/rio/hub-keys.d         # default
root   = /usr/bin                    # default: where programs go
state  = /var/lib/rio-get            # default: what is installed
target = riscv64                     # default: this machine's architecture
```

```sh
rio-get list                 # what the hub offers this machine, and what is installed
rio-get install hello        # newest release: signature, then version, then download, then hash and size, then in place
rio-get update               # every installed program; or: rio-get update hello other
rio-get verify hello         # the installed file against its signed record; asks the hub nothing
rio-get -force install hello # install even if not newer (the signature is still required)
```

An install downloads to a temporary file in the destination's directory, checks it, makes it `0755` and renames it into
place; the program it replaces is kept as `<name>.prev`. Any failure leaves the old program untouched.

## The hub

| | |
|---|---|
| `GET /` | the release page: every program with its latest version, description, size and date (HTML, no JavaScript) |
| `GET /p/<name>` | one program's versions, each a link to its artifact |
| `GET /api/index.json` | the machine index: programs, versions, target, sha256, size, signature, key id |
| `GET /dl/<name>/<version>/<target>` | the artifact, with `Content-Length` and `X-Rio-Sha256` |
| `POST /api/publish` | multipart form (`name`, `version`, `target`, `sha256`, `size`, `description`, `signature`, `key_id`, then the file part `artifact`), `Authorization: Bearer <token>` |
| `GET /healthz` | `ok` |

```sh
RELHUB_TOKEN=… relhubd -data /var/lib/rio/relhub -keys /etc/rio/relhub-keys.d     # 127.0.0.1:8140
```

`-addr` (default loopback), `-allow` (CIDRs served besides this machine, for a LAN address without nginx), `-max-size`
(default 64 MiB, enforced while the upload is read), `-upload-timeout`. The token is read from `$RELHUB_TOKEN` at start
and only its SHA-256 is kept; with no token the hub is read-only. Deployment: `deploy/lan-http/README.md`.

## Where files live

| | |
|---|---|
| Hub: releases | `<data>/releases/<name>/<version>/<target>/artifact` and `release.json`; uploads in progress under `<data>/staging/` |
| Hub: trusted publishers | `-keys` directory, `*.pub` |
| Publisher | `<key id>.key` (0600) and `<key id>.pub` where `keygen -out` said; the token in a 0600 file |
| Board | `/etc/rio/hub.conf`, `/etc/rio/hub-keys.d/*.pub`, programs in `/usr/bin`, records in `/var/lib/rio-get/<name>.json` |

## Layout

```
cmd/relhubd  cmd/relsign  cmd/rio-get      composition roots: flags and wiring only
internal/manifest                          the canonical manifest, the grammar, version order (pure)
internal/keys  internal/trust              key and signature text forms; "is this signed by a key held here?"
internal/proto                             paths, form fields and the index document shared by the three
internal/hub                               the hub's core          → adapters/diskstore, adapters/keydir
internal/api                               the hub's controller, the embedded pages (web/)
internal/publisher                         relsign's core          → adapters/localfiles, adapters/hubhttp
internal/client  internal/hubconf          rio-get's core          → adapters/installfs, adapters/hubhttp, adapters/keydir
test/harness  test/e2e  test/cve           the whole product on loopback; the end-to-end and CVE suites
deploy/lan-http                            relhubd behind the shared nginx (Rule 26)
```

## Build and test

```sh
bazel build //tools/relhub/...                         # includes //tools/relhub/cmd/rio-get:rio-get_riscv64 for the board
bazel test  //tools/relhub/...                         # unit tests, test/e2e and test/cve (Rule 25)
bazel build --stamp //tools/relhub/cmd/...             # a release build: -version prints MAJOR.MINOR.<timestamp>
./gen_coverage.sh                                      # coverage.out for Binnacle (Rules 23.1, 24)
```
