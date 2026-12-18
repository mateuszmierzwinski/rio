# The Linux oracle's disk: repartitioning the board's NVMe (plan A1.3)

**Approved by Matt 2026-12-18:** a new NVMe partition for Linux, split ROOT 64 GiB / Linux about 54 GiB.

The board boots minikern from the NVMe:
- `p1` FAT `BOOT` 512 MiB, holding `minikern.bin`, which U-Boot's saved `bootcmd` loads;
- `p2` XFS `ROOT` 118.7 GiB, of which 225 MB is used (UUID `a1b5eeac-ec54-4d2d-9f64-5585da4f3ebf`).

`p2` fills the rest of the drive, and **XFS cannot shrink**. So `p2` is backed up, recreated at 64 GiB and
restored, and `p3` takes the rest. minikern finds its root by the filesystem **label** `ROOT`
(`kernel/docs/BOOTING.md`), so a new `p2` labelled `ROOT` boots as before. `p1` is not touched.

## The tools

| Tool | What |
|---|---|
| `tools/linux/build_linux.sh` | the oracle kernel, with NVMe/PCIe, network, XFS and ext4 built in |
| `tools/linux/build_initramfs.sh` | a RAM-only Alpine userland: DHCP, then `apk add` of the disk tools, then sshd with this laptop's key and its own pinned host key (`.cache/linux-oracle/known_hosts`) |
| `tools/linux/boot_linux.py` | power cycle, U-Boot `wget` of `Image` + `.dtb` + initramfs, `booti`; waits for `rio-oracle: ready` |
| `tools/linux/rootfs-debian.sh` | run **on the board** in the RAM oracle: Debian trixie riscv64 onto `LABEL=LINUX` only (debootstrap, signature-checked), networkd on any link, sshd, serial getty, the ready unit, powervr's option and the module guards |
| `tools/linux/install_payload.sh` | from this laptop: the oracle's modules and the PowerVR firmware (sha256-checked) into that root, then `depmod` |
| `tools/linux/boot_linux.py --root <PARTUUID>` | the same boot without an initramfs: `root=PARTUUID=… rootwait`, ready when the disk's `rio-oracle-ready` unit prints |
| `tools/linux/boot_board.sh minikern\|linux\|linux-ram` | **one command, either kernel** (A1.4); minikern is proven by the Go gate, Linux by its ready line and SSH |

A plain power cycle afterwards boots minikern again: U-Boot's saved `bootcmd` is never changed.

## The procedure, each step checked before the next

1. **Safety copy from minikern.** SFTP of `/bin /sbin /etc /root /var /boot` and an `ls -lRa` manifest,
   into `prebuilt/backups/2026-12-18-nvme-root-from-minikern/`. This is belt and braces: scp follows
   links and cannot keep owners.
2. **Boot the RAM-only oracle** (`boot_linux.py`). Check that `lsblk` shows `nvme0n1p1` vfat `BOOT`
   512 MiB and `nvme0n1p2` xfs `ROOT` with the UUID above. **Stop if anything differs.**
3. **The authoritative backup, from Linux.**
   - Record the old layout: `sfdisk -d /dev/nvme0n1` and `xfs_info`.
   - Mount `p2` **read-only** and take a sha256 manifest of every regular file.
   - Stream `tar --xattrs --acls --numeric-owner` of `/` and of `/boot` (FAT, read-only) to the laptop.
   - **On the laptop:** unpack the tar into a scratch directory and check every file against the
     manifest. Also compare the tar listing's count of files, directories and links with the board's.
     **Stop unless they all match.**
4. **Repartition.**
   - `p1`: identical start, size, type and GUID (it is re-written from the dump, never recreated).
   - `p2`: same start, 64 GiB, type Linux filesystem, name `ROOT`.
   - `p3`: the rest, name `LINUX`.
   - Re-read the table and check it with `sfdisk -d`.
5. **Recreate ROOT.** `mkfs.xfs -L ROOT` with the **same feature set as the old filesystem**, taken from
   its `xfs_info`:
   - no feature the old one lacked;
   - in particular no parent pointers (`-n parent=0`), the feature minikern's own XFS test turns off
     (`kernel/test/xfs_write_test.sh`).
   Compare the new `xfs_info` feature flags with the old.
6. **Restore** the tar into the new `p2` and re-run the manifest on the board: every sha256 must match,
   and the counts of directories and links too.
7. **Make `p3`:** `mkfs.ext4 -L LINUX` (the Debian rootfs goes there next, plan A1.3 proper).
8. **Back to minikern:** `sync`, unmount, plain power cycle. **The Go regression gate (`./gen_goregress.sh`)
   must pass.** The NVMe repartition is done only when it does.

**Rollback** at any point after step 4: boot the RAM oracle again, write back the old `sfdisk` dump
(`p2` full size), `mkfs.xfs` with the old features, and restore the same tar. The verified tar from step
3 is the safety net, and the reason step 3 must pass before step 4.

## Record

**Done 2026-12-18**, every step checked; the gate passed afterwards (39/39). Today's layout:

| Partition | Size | Filesystem | Who |
|---|---|---|---|
| `nvme0n1p1` BOOT | 512 MiB | vfat | minikern's `/boot` (unchanged) |
| `nvme0n1p2` ROOT | 64 GiB | XFS, the old features, UUID `b3e505b9-a5ac-42d8-8154-957c967f35fd` | minikern's `/` |
| `nvme0n1p3` LINUX | 54.7 GiB | ext4, UUID `9f291de9-1f25-47e9-8172-445d13868ed5` | the Linux oracle's root (A1.3) |


The run is logged in `docs/gpu/BRINGUP_LOG.md` (anchor `2026-12-18-a1-3-nvme`). The old and new
`sfdisk` dumps, `xfs_info` outputs and manifests are kept in `prebuilt/backups/` (local only) and
summarised there.

## The Debian root on `p3` (A1.3)

Built 2026-12-18 by the scripts above: 250 packages, 1.0 GB. The disk's SSH host key was read from the
partition over the pinned RAM oracle and is pinned in `.cache/linux-oracle/known_hosts_disk`, never
accepted on first use. Its PARTUUID is `eea814c0-a23f-4143-8fc2-2004f9ee1501`.

Two modules are refused (`/etc/modprobe.d/rio-oracle-guards.conf`): `jh7110_trng`, whose probe stops
CPU 0 in about half the boots under 7.3.9, and `spi_cadence_quadspi`, so Linux never owns the flash that
holds SPL and U-Boot. The record is `docs/gpu/BRINGUP_LOG.md#2026-12-18-a1-3-trng`.

To rebuild from nothing: boot the RAM oracle, empty `/mnt/linux` (the script refuses anything not
labelled LINUX), `ssh root@board 'cat > /tmp/r.sh && sh /tmp/r.sh' < tools/linux/rootfs-debian.sh`, then
`tools/linux/install_payload.sh`, and re-pin the disk's new host key the same way.
