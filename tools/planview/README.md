# planview

A progress dashboard, a review page and a validator for `docs/plan/devplan.csv`. It's a single Go binary with no dependencies outside the standard library.

```sh
bazel build //tools/planview

# Validate. Exits 1 on errors. Run this before every commit that touches the plan.
./planview -check docs/plan/devplan.csv
./planview -check -strict docs/plan/devplan.csv     # also fail on warnings

# Serve the dashboard
PLANVIEW_TOKEN=change-me ./planview -csv docs/plan/devplan.csv -listen 0.0.0.0:8088 -title "riscv_minikern plan"
```

To authenticate, open `http://host:8088/?token=change-me` once. That sets a cookie for 30 days. Scripts can send `Authorization: Bearer change-me` instead.

## The board

The panel's first page is a kanban board (2026-12-29). Every row that carries a status is a card on one of five columns:

| Column | Status in the CSV |
|---|---|
| Backlog | `later` |
| To do | `todo` (a card whose dependencies are all done says **ready** and comes first) |
| In progress | `doing`, and `blocked` (the card says so, in red) |
| Review | `review`: finished, waiting for the reviewer's look |
| Done | `done` (the newest 30; "show all" lists the rest) |

- **Dragging a card onto a column changes its status**, with a dated note saying who moved it and from where. A card put on
  Done with no evidence yet takes the move itself as its evidence. `dropped` rows are on no column (they are in the tree).
- **Clicking a card opens it**: title, column, owner, size, `done_when`, what it depends on, its evidence, its notes newest
  first, and a link to its review page. Title, `done_when`, owner and size can be changed there and a note added; only what
  was changed is written, and the note says what and by whom.
- **New card** makes a subtask under a task; the plan gives it the next id there (`K10.13` after `K10.12`).
- The search box, the track and the owner filter are kept by the browser. The page loads itself again within 10 s of the
  plan changing, unless a card is open or being dragged.
- Changes are taken only where reviews are (`-reviewer` set, and on this machine or with a token), only from the page itself
  (the process's secret and the browser's word on where the form came from), and never leave the plan invalid: the same
  locked, validated write as `-update`.

The same from the command line, which is how an agent writes cards:

```sh
planview -csv docs/plan/devplan.csv -add K10 -card-title "The JPEG unit" -done-when "…" -owner claude -size L -column todo
planview -csv docs/plan/devplan.csv -move K10.12 -column review          # as dragging it does
planview -csv docs/plan/devplan.csv -update K10.12 -title-to "…" -note "Matt's OK, 2026-12-29"
```

The plan as a tree, with the reviews and the desktop's screenshots, is one link away (`/tree`).

## What the tree page shows

- Overall and per-track progress bars. They're server-generated SVG; no JS charting.
- Gate status.
- In progress, Blocked (with the notes explaining why) and Ready. An item is Ready when it's `todo` and every dependency is `done` or `dropped`.
- Recent git commits that touched the CSV.
- The full plan as a collapsible tree (track → task → subtask, with gates under each track):
  - Branch lines connect the nodes; each track and task carries a mini progress bar and counts.
  - Status markers are inline SVG, so they look the same in every font: done is a filled check, doing is half-filled, blocked is a struck circle, dropped is crossed out.
  - Dependencies that aren't done yet show in red. Clicking any ID opens the branches above it and scrolls to it.
  - Tasks with work in progress, blocked or ready items start expanded.
  - Expand all / collapse all buttons. Nodes you open or close are remembered in the browser and survive reloads.
  - Filters: text search, status, owner, ready only. While a filter is active, matching branches open automatically.
- The page reloads itself within about 15 s of the CSV changing. It re-reads the file on every request, so it never needs a restart.

## The desktop's screenshots

Under the reviews, the dashboard shows the newest pictures in `refs/ui/` (`-shots`, `-shots-count`): the newest one large, the
rest smaller, newest first, so the desktop's progress can be followed in the browser. A new picture reloads an open page.

- Each picture opens the review page of the row whose evidence or notes name it, else of `-shots-row` (E4.3, the desktop).
- A picture the row does not have yet is shown there with a comment box: commenting attaches it to the row with the comment
  (the same `review-attach` action, with its checks). After that it is decided on like any document.
- Only plain files under `refs/` are listed, by picture extension, and never through a symbolic link.

## Reviews

What waits for the reviewer is at the top of the dashboard. Every row has a **review / attach** link, where the reviewer

- reads the document, rendered, or opens the file (Markdown, text, PDF, pictures, patches);
- **approves**, **requests changes** (with a comment), or only comments;
- attaches a document of the repository, or uploads one (up to 10 MB, kept in `docs/plan/attachments/<row>/`).

```sh
planview -csv docs/plan/devplan.csv -request K2.1 -doc docs/kernel/areas.md -note "four decisions, in 2.9"   # ask
planview -csv docs/plan/devplan.csv -request GATE-A -note "May I close it?"                                 # a question
planview -csv docs/plan/devplan.csv -reviews                                                                # what became of it
```

- **An approval is of the exact text that was on the screen**, by its SHA-256. If the document is edited afterwards, the page
  says so and it waits again; if it changes while it is being read, the decision is refused and the comment kept.
- **There is no way to decide on the command line.** The decision is a person's, in the browser.
- Everything goes into `docs/plan/reviews.csv`, which is only ever added to, and a dated note goes into the row. Both are
  committed. A decision does not change a status; that is done with `-update`, as before.
- The page takes decisions only when it listens on this machine, or has a token. It refuses a form another site sent
  (a secret in the form, `Origin`, `Sec-Fetch-Site`) and a request by another host name (DNS rebinding).
- Only documents are shown: under `docs/`, `refs/`, `kernel/docs/` and `patches/`, by extension, and through no symbolic link.
  Nothing in a document is used as HTML.

## Endpoints

| Path | Returns |
|------|---------|
| `/` | Dashboard |
| `/api/plan` | Full parsed plan as JSON, including computed `ready`, `unmet_deps`, counts, errors and warnings |
| `/api/version` | Content hash, used for auto-reload |
| `/review?row=ID[&doc=PATH]` | The review page of a row |
| `/doc?path=PATH` | A document as a file |
| `POST /review-decide`, `/review-attach`, `/review-upload` | The page's forms |
| `/healthz` | `ok` (no auth) |

Apart from those forms only GET and HEAD are allowed. Responses carry a strict CSP and `nosniff`/`DENY` headers. If you serve it on a non-loopback address without a token, it logs a warning at startup.

## Flags

| Flag | Default | Meaning |
|------|---------|---------|
| `-csv` | `docs/plan/devplan.csv` | Plan file |
| `-listen` | `127.0.0.1:8088` | Bind address |
| `-token` | `$PLANVIEW_TOKEN` | Access token; empty disables auth |
| `-title` | `Development plan` | Page title |
| `-git` | `true` | Show recent commits touching the CSV |
| `-owners` | `claude,matt,both` | Allowed `owner` values |
| `-shots` | `refs/ui` | Directory of the desktop's screenshots, under `refs/`; empty shows none |
| `-shots-row` | `E4.3` | Row a screenshot is commented on when no row's evidence names it |
| `-shots-count` | `8` | How many of the newest screenshots the dashboard shows |
| `-ready-limit` | `25` | Max items in the dashboard's Ready list |
| `-reviewer` | `matt` | Whose decisions the review page records; empty makes it read-only |
| `-request`, `-doc`, `-note`, `-by` | | Put a document or a question before the reviewer, and exit |
| `-reviews` | | Print every item and what became of it, and exit |
| `-check` / `-strict` | | Validate and exit |

## systemd user unit (workstation)

```ini
# ~/.config/systemd/user/planview.service
[Unit]
Description=planview dashboard for riscv_minikern

[Service]
WorkingDirectory=%h/src/riscv_minikern
Environment=PLANVIEW_TOKEN=change-me
ExecStart=%h/src/riscv_minikern/tools/planview/planview -csv docs/plan/devplan.csv -listen 0.0.0.0:8088 -title "riscv_minikern plan"
Restart=on-failure

[Install]
WantedBy=default.target
```

Enable it with `systemctl --user enable --now planview`. If you expose it beyond your LAN, put it behind your reverse proxy with TLS. Relative URLs mean a path prefix works too.

## CSV format

The columns are fixed and in this order:

`id,kind,parent,title,done_when,depends_on,owner,size,status,started,finished,evidence,notes`

- **kind:**
  - `track` (no parent)
  - `task` (parent: a track)
  - `sub` (parent: a task)
  - `gate` (parent: a track)
- Only `sub` and `gate` rows have status, owner, size and dependencies. Tracks and tasks are computed from them.
- **status:** `todo`, `doing`, `blocked`, `done`, `dropped`, `later`.
- **owner:** see `-owners`.
- **size:** `S`, `M`, `L` (optional on gates).
- **depends_on:** space-separated ids of subs or gates. Cycles are rejected.
- **dates:** `YYYY-MM-DD`.
- **notes:** dated entries separated by ` | `, e.g. `2026-12-18: started | 2026-12-19: waiting for X`.
- **Errors:** bad header, duplicate ids, unknown values, missing parents or dependencies, cycles, bad dates.
- **Warnings:** `done` without a finished date or evidence, `doing` without a start date, `blocked` without a note, and active work that depends on something parked as `later`.

Run the tests with `bazel test //tools/planview/...`.
