# The chip's random-number block and crypto engine

Plan K11.2. What the JH7110 has for randomness and cryptography, what minikern does with it, and where it
deliberately does nothing. Figures and the boot lines are in `refs/minikern/2026-12-31-hardware-rng.txt` and
`refs/minikern/2027-01-01-crypto-engine.txt`.

## The random-number block (`rng@1600c000`)

`drivers/trng_jh7110.{h,c}`, `trng_jh7110_step.c`. Once a second a 256-bit number, when the block has one,
is mixed into the kernel's pool (`kernel/entropy.h`) with the interrupts' timings: nothing rests on the block
alone. `/proc/trng` says whether it is there and what it gave. Registers from OpenBSD's ISC-licensed driver.

## The crypto engine (`crypto@16000000`)

`drivers/crypto_jh7110.{h,c}`, `crypto_jh7110_step.c`; `kernel/hwhash.{h,c}` on top of it.

| | |
|---|---|
| Driven | SHA-224/256/384/512 and SM3 (one set of steps), AES-ECB/CBC/CTR with 128/192/256-bit keys |
| Not driven | HMAC, AES-CCM/GCM, the public-key part, the engine's DMA controller and its interrupt |
| How | a processor writes the words and waits: a caller asks and has its answer |
| Sources | Linux's `drivers/crypto/starfive` (GPL-2.0), read for facts with Matt's word of 2027-01-01, nothing copied |

Three rules the code keeps:

1. **The hash part takes nothing while it works a block off.** The feed waits for "not busy" after every
   block (16 words; 32 for SHA-384/512). Without the wait a longer message comes out wrong, and a byte
   written then hangs the engine until power-off. Found on the board; the host test's model spoils its digest
   the same way, so a feed that stops waiting fails the test.
2. **It is asked at every boot before it is trusted**: SHA-256 of 3 bytes, 64 bytes and 64 KiB against the
   kernel's own code, and the AES-128 example of FIPS 197. One wrong answer and nothing uses it.
3. **One engine, one caller.** `crypto_jh7110_take` says whether it was free. Whoever finds it taken does the
   work on a processor; an engine that fails on the way is not asked again.

### Who uses it

`hwhash` is SHA-256 "by the engine when it is to be had, by the processor otherwise". The one long hash the
kernel makes goes through it: a program's file, taken the first time a measured program asks for one of its
areas (`kernel/membership.c`, through `xfsmount_hash_file`) and for `minikern.sha=`. The engine does 73 MiB a
second against the kernel's 25: a 20 MB program is read and hashed in 343 ms instead of 939.

Short hashes stay on the processor (the set-up costs more than they do), and so does AES: the engine manages
16.6 MiB a second fed by a processor against Go's 13.1, which a system call and two copies per buffer would
eat. Feeding it from its DMA controller (a PL080 at `dma@16008000`) is what would change that.

### Looking at it

| | |
|---|---|
| `/proc/hwcrypto` | present, answers right, file hashes by the engine and by the processor, timeouts, times found taken |
| `/proc/hwcryptobench` | reading it puts 1 MiB through SHA-256 both ways and through AES-128: microseconds each |
| `minikern.nohwcrypto` | the control: the engine is started and asked, and nothing uses it |
| `minikern.sha=<file>` | the file's digest and the time at boot, by the processor; once more by the engine when it is used |

A new user of the hash takes `hwhash_begin(&h, true)`, `hwhash_update`, `hwhash_final`, and hashes again
with `false` when the end says `KERR_IO` (as `xfsmount.c` does).
