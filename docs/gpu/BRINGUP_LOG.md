# GPU bring-up log

Every attempt in the PowerVR BXE-4-32 bring-up is logged here: what was tried, on which versions
(`versions.md`), what happened, and the evidence (paths under `refs/`, UART logs, dmesg). Newest entries
at the bottom. Each entry has an anchor so `docs/plan/devplan.csv` can point at it as `evidence`
(e.g. `docs/gpu/BRINGUP_LOG.md#2026-12-18-a1-1`).

Status lives in the CSV only; this file is the narrative and the record.

Entry template:

```
## <YYYY-MM-DD> <plan id(s)> — <short title>   {#<yyyy-mm-dd>-<id>}

- **Goal:** what this attempt was meant to show
- **Setup:** kernel / Mesa / firmware / toolchain (versions.md section), board state, boot path
- **Did:** commands, patches, parameters
- **Saw:** output, with the decisive lines quoted
- **Evidence:** paths
- **Next:** what follows, or what blocks
```

---

## 2026-12-17 P1 — repository created   {#2026-12-17-p1}

- **Did:** RIO seeded from `$MONOREPO`: minikern (`kernel/`), QuokkaOS (`userland/quokkaos`), board
  tools (`tools/netfs`, `tools/boardfs`, `tools/qmc`), shared Go libraries (`lib/go/`), musl and
  compiler-rt (`third_party/c/`); `tools/planview` and this plan added. Built artifacts of the
  workstation's `~/vf2` copied to `prebuilt/vf2-119/` (gitignored).
- **Next:** track A (Linux oracle) and B6 (Go regression suite) are the first Ready items.
