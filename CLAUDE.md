# RIO — Code Quality, Architecture and Working Rules for Claude Code

## How this document works

This is the master ruleset for the RIO repository: the operating system for the StarFive VisionFive 2
(minikern kernel, QuokkaOS userland, board tools). A project may override it in its own `CLAUDE.md`
(`kernel/CLAUDE.md` does, deliberately and with reasons); where a project file is silent, this file applies.

RIO was seeded on 2026-12-17 from the operator's main monorepo (`$MONOREPO`). **`$MONOREPO/CLAUDE.md`'s
rules are in force here, in full.** The engineering rules below (Architecture → Security posture, Rules
1–29) are that file's, carried over word for word with only paths adapted. They are kept alive: when a
rule changes in `$MONOREPO/CLAUDE.md`, the same change is made here (and vice versa for a rule that is
general rather than RIO-specific), and anything RIO deliberately does differently is stated in this file
with its reason, never left to drift. Where a rule
refers to infrastructure that RIO does not have yet (SonarQube project keys, Binnacle), it applies as soon
as RIO is wired to it; until then the local gates (build, tests, CVE suite, posture scanners) still apply.

| Document | Answers | Nature |
|---|---|---|
| `CLAUDE.md` (this file) | *What must I do?* | **Normative** — rules |
| `ORG.md` | *How is this repository wired?* — layout, build, toolchain, pitfalls | **Descriptive** — read before starting work |
| `docs/gpu/GPU_BRINGUP_TASKS.md` | *What is the plan and what does each task mean?* | Plan overview and ground rules |
| `docs/plan/devplan.csv` | *What is the status?* | The only place status lives |

Where `ORG.md` and this file disagree, this file wins and `ORG.md` is corrected.

## Repository layout

| Path | Project |
|---|---|
| `kernel/` | minikern — the RISC-V kernel (C). Its own `CLAUDE.md` governs it. |
| `userland/quokkaos/` | QuokkaOS — init, OpenRC port, shell, coreutils, NanoG, sshd, services (Go) |
| `userland/rootfs/` | the board's `/etc` (service scripts, conf.d, runlevels) |
| `tools/<name>/` | host and board tools: `netfs`, `boardfs`, `qmc`, `planview` (later `kdl`) |
| `lib/go/<name>/` | shared Go libraries (`sealed`, `termkit`, `langkit`) |
| `third_party/c/` | musl, compiler-rt builtins (built from source by Bazel) |
| `tests/`, `refs/`, `patches/` | GPU test ladder, Linux-oracle golden traces, out-of-tree patches (per the plan) |
| `firmware/` | **gitignored** — Imagination's firmware is fetched, never committed |
| `prebuilt/`, `concept/` | **gitignored**, local to one machine, never committed or synced |
| `extras/` | **gitignored**: programs built with RIO that are not RIO's to publish (Matt, 2026-12-30: "Make some vendor directory or extras and gitignore it"); never committed |

Go import paths are `mattmierzwinski.com/rio/<path>`; every Go module is listed in `go.work`.

## Plan tracking — the development loop

The plan is `docs/plan/devplan.csv`; `docs/gpu/GPU_BRINGUP_TASKS.md` ("Plan tracking") holds the full
rules. In short:

1. **The CSV is the only place status lives.** No checkboxes or status anywhere else (project `TASK.md`
   files keep history and detail, not plan status).
2. On existing rows change only `status`, `started`, `finished`, `evidence`, `notes`. Never change an
   `id`, reorder columns or delete a row (use `dropped`). Changing `title`, `done_when` or `depends_on`
   needs Matt's OK, recorded in `notes`.
3. Start a row: `doing` + `started`. Finish: `done` + `finished` + `evidence` (commit hash, path under
   `refs/` or `docs/`, or a `BRINGUP_LOG.md` anchor), and only after `done_when` is verified. Blocked:
   `blocked` + a note saying why and what unblocks it. Notes are append-only `YYYY-MM-DD: text` entries
   separated by ` | `.
4. Pick work from planview's **Ready** list; track order P, A/B/K, C, D; file order within a track.
   Rows owned by `matt` are never marked done by Claude; for `both`, do your part and leave a note.
5. Gates (`GATE-*`) are set `done` only with verified evidence. A failed gate is reported, not worked around.
6. **Edit rows with `planview -update`, never by hand or with `sed`, and on the master copy.** Since 2026-12-29 the
   plan's master copy is on the workstation, where the board is served (`tools/planview/deploy/lan-http/README.md`):
   `http://192.168.86.119:8088/` on the local network, `http://10.9.0.20:8088/` on the VPN, with its token.
   ```
   tools/planview/plan_remote.sh run -update A1.3 -status done -evidence <ref> -note "<text>"
   tools/planview/plan_remote.sh pull     # before a commit that carries plan changes: the master's files into this checkout
   tools/planview/plan_remote.sh docs     # after a push: the documents there follow origin/main
   ```
   The checkout's `docs/plan/` is a copy that is committed; a change made in it and not on the master is lost at the next
   `pull`. `-request` and `-reviews` are run the same way (`plan_remote.sh run -request …`).
   - It changes only `status`/`started`/`finished`/`evidence`/`notes`.
   - It dates a start or finish you leave out, and appends notes as `YYYY-MM-DD: text` after `" | "`.
   - It writes through a CSV writer, so a note with commas cannot break a row (one did, 2026-12-18).
   - It refuses to write a plan that would not validate.
7. **The panel is a board** (`tools/planview/README.md`, "The board"; Matt, 2026-12-29): Backlog (`later`), To do
   (`todo`), In progress (`doing`, `blocked`), Review (`review`), Done (`done`). Cards are dragged, opened and written
   there by Matt, and by Claude through the command line: the same checked path writes the CSV for both.
   - **`review` is the status of work that is finished and waits for Matt's look.** Claude puts a row there
     (`-update <row> -status review`, or `-move <row> -column review`) when its `done_when` needs his eyes or his
     hands; a row whose `done_when` Claude verified itself still goes to `done` with its evidence, as before.
   - **A new card is added with `planview -add <task> -card-title "…" -done-when "…" -owner … -size …`**, never by
     hand in the CSV, and only for work Matt asked for: the note says his words. Its id is the plan's to give.
   - A card's title, `done_when` and owner are changed with `-update <row> -title-to/-done-when/-owner`, under rule 2's
     condition (Matt's OK, recorded in the note). What Matt changes on the board is his OK by itself.
8. **Approvals are Matt's, and are given in the panel** (the board on the workstation, rule 6; `tools/planview/README.md`, "Reviews").
   Ask with `planview -request <row> [-doc <path>] -note "<what is asked>"`, read the answer with `planview -reviews`.
   - Claude never approves: it sends no form to the panel, and writes no line of `docs/plan/reviews.csv` by hand. An
     approval given in the conversation counts too; it is recorded as a note that says so, not as a panel entry.
   - An approval is of the text as it was. A document edited since waits again (`changed`), and is treated as not approved.
9. **Before every commit that touches the CSV:** `plan_remote.sh pull`, then `bazel run //tools/planview -- -check "$PWD/docs/plan/devplan.csv"`
   exits 0 (also enforced by `bazel test //tools/planview:devplan_check_test`). Warnings are fixed, not
   ignored. CSV changes are committed together with the work they describe.

## Operating-system ground rules

- **Go is first-class.** Every change to the kernel or userland keeps the existing Go programs working
  (the Go regression suite, plan B6, once it exists). A Go regression blocks the change. When a musl need
  and Go runtime behaviour conflict (clone flags, signals, futex, `/proc`), keep both working.
- **One unknown at a time.** For the GPU, mainline Linux on the same board is the oracle; never debug the
  GPU and minikern at once (`docs/gpu/GPU_BRINGUP_TASKS.md` §1).
- **Licensing.** RIO is MIT. Copy no GPL code (Linux DRM core and helpers included). Port only files whose
  SPDX offers MIT, keep their copyright line. Never commit the GPU firmware.
- **Hardware safety.** Never change PMIC (AXP15060) voltages or regulator settings.
- **Stop and ask** when a licence is unclear, a clock/reset/power value cannot be taken from Linux or
  StarFive's tree, anything would need voltage changes, or firmware will not boot on Linux after the A5 checks.

### Go regression gate (plan B6)

`./gen_goregress.sh` power-cycles the board, waits for QuokkaOS, and checks everything in
`docs/gpu/go-regression.md`: services, ports, every Go program's health path, and a scripted NanoG edit.
It writes a JSON result and exits 0 only when every check passed (`tools/goregress/README.md`).

- **When:** after every kernel or userland change, once it is deployed to the board (`/boot/minikern.bin`,
  or binaries in the root), and before the commit that carries it. This applies to tracks B, K and C, not
  only at the end.
- **A failure blocks the change.** Restore the previous image or binary (the board keeps
  `minikern.bin.prev-*`), find out why, fix it, and run the gate again.
- **If a musl need conflicts with Go runtime behaviour, keep both working.** Never trade one for the
  other.
- **The baseline changes only with Matt's OK:** `DefaultBaseline()` in
  `tools/goregress/internal/core/regress/baseline.go` and `docs/gpu/go-regression.md` change together.
- Without `-boot` (`bazel run //tools/goregress/cmd/goregress`), it checks the running system only. That
  is useful while iterating, but it is not the gate.

### Operator SMS notifications

A local daemon forwards anything written to the FIFO `/tmp/sms_notify` to the operator's phone
(`echo "message" > /tmp/sms_notify`, ≤ 140 characters). Use it when a long autonomous run finishes, when
blocked and needing input, or when ready for the next prompt — meaningful status only. The daemon runs
only while the operator is logged in; no FIFO means nobody to notify.

### Version control

Git, branch `main`, remote `origin` = `git@github.com:mateuszmierzwinski/rio.git`. **Pushing publishes**: since
2026-12-24 (the operator's word: "commit -> push in general") a commit whose gates passed is pushed to `origin`. Before any commit, confirm no secret, token, private key or firmware
blob is staged. When asked to snapshot/tag: a commit, then an annotated tag
`$(date +%Y%m%d-%H%M%S)-<suffix>`. Claude may be named as co-author: commits Claude made or helped make
end with the `Co-Authored-By: Claude …` trailer.

### Models with a limited context window — divide and conquer

Plan before you write, read narrowly (`offset`/`limit`, `grep -n`), make targeted edits, iterate
function → test, keep the tree compiling after every step, then refactor and run the full gates.

### Language scope

| Rule area | Go | C (kernel, musl userland) | HTML/CSS/JS |
|---|---|---|---|
| Architecture (Rules 1–1.5) | ✅ Full | ⚠️ Where applicable | ➖ N/A |
| Project structure (Rules 2–3) | ✅ Full | ⚠️ Adapted (kernel/CLAUDE.md) | ➖ N/A |
| Design patterns (Rules 4–10) | ✅ Full | ⚠️ Where applicable | ⚠️ Where applicable |
| Code quality (Rules 11–15) | ✅ Full | ✅ Full | ✅ Full |
| Concurrency (Rule 20) | ✅ Full | ⚠️ Platform-specific | ➖ N/A |
| CLI (Rule 21) | ✅ Full | ➖ N/A | ➖ N/A |
| Security (Rule 22), CVE (Rule 25), posture (Rule 29) | ✅ Full | ✅ / ⚠️ where the toolchain supports | ⚠️ Where applicable |
| Testing (Rules 16–18), tooling (23–24) | ✅ Full | ⚠️ Where the toolchain supports | ⚠️ Where applicable |
| Packaging (27), versioning (28) | ✅ Full | ✅ Full | ➖ N/A |

### Tech stack constraints — Go projects

**No Node.js** (assets are plain files embedded with `//go:embed`). **No Python** for Go project management,
code generation, build scripting or test running. **No runtime code generation** at build or test time.
A Go binary builds from source with only the Go toolchain and Bazel. (The plan's Linux-oracle and Mesa
cross-builds need Python + meson as *host tools for third-party builds*; that is not Go tooling and is
allowed there.)

---

---

## Architecture

**Rule 1: Hexagonal + MVC architecture.**
Every project is built around MVP + Hexagon architecture. The application has distinguished component organization covering both patterns.

**Rule 1.1: MVC.**
Each application built as a web/API service implements the MVC pattern with Controller, Service and Repository layers.

- **Rule 1.1.1: Controller** glues APIs to the server. In Go applications this is the point where API calls are exposed to the Gin-Gonic server. Files containing these parts of the application are called either `api_controller.go`, `api.go` or `controller.go` and reside in `internal/api` directories.

- **Rule 1.1.2: Repository** is a connector to a specific data provider — database, external API (as integration), filesystem, system call executors. They reside in `internal/adapters/<adapter>`. Naming uses `adapters` not `integrations` — this aligns with hexagonal terminology and avoids conflating integration with repository.

- **Rule 1.1.3: Services** are business logic connecting repositories, aggregating multiple repositories and interacting with controllers.

**Rule 1.2: Hexagonal architecture.**
Every application implements hexagonal architecture (including non-web applications). The epicenter of the application is business logic. Adapters wrap business logic to unify access (bridge the gap, provide common interfacing) to I/O integrations (APIs, repositories, providers). Dependencies point inward only — adapters depend on core interfaces, core depends on nothing external.

**Rule 1.3: Adapter equality.**
All adapters are equal in architectural status. Ollama is an integration adapter equal in status to Google, Dropbox, filesystem access or command executors. No adapter is architecturally special. The core never imports any adapter directly.

**Rule 1.4: Business logic isolation.**
Business logic (services) has zero knowledge of Gin, Ollama, SQLite or any external system. If a service file contains an import of any framework or IO library, that is an architectural violation.

**Rule 1.5: Inversion of Control.**
Server struct must not be passed into handlers directly. Handlers are plugged to the server, not the opposite. This IoC pattern applies to all components. If a handler needs something from the server, that dependency must be extracted into an interface and injected explicitly. Handlers must not know the server exists.

---

## Project Structure

**Rule 2: Entry points.**
Go applications must have `main.go` files in `cmd/<project>/` subdirectory. This informs developers about command line binaries being built and the `main.go` managing composition root.

**Rule 3: Separate contexts in separate files.**
Do not consolidate handlers that share similar names but different domain concerns. Different domain means different package, regardless of superficial similarity in operation type. Example: `memory_store` and `notebook_update_goal` are not related just because both write data — they belong in separate packages (`memory` vs `notebook`) as they are different domain integrations.

---

## Design Patterns

**Rule 4: Single responsibility.**
Functions, methods and structs must have a single responsibility. You can group them into clusters using patterns like facade, but single responsibility is the priority. Divide and conquer is the correct approach. Use function and method calls as needed to keep other rules applicable — call and jump optimization is the compiler's job, not yours.

**Rule 5: DRY — Do Not Repeat Yourself.**
If any code pattern appears twice, extract it to a named function in the appropriate file immediately. No exceptions for "it's only two lines" or "it's slightly different". Two occurrences is the hard limit.

- **Rule 5.1:** If two code blocks are structurally identical but differ in 1–2 values, extract a general function parameterized by those values, then create facade functions on top with descriptive names that handle each specific use case.

- **Rule 5.2:** The facade is what handlers call — never the general function directly. Facades live in the same file as the general function they wrap.

- **Rule 5.3:** Handlers import the facade, never the general function. This keeps call sites readable and keeps the generalization detail contained.

**Rule 6: Branching.**
If a method or function introduces more than 2 `if` statements checking the same value of a parameter, use a `switch` statement. If a method or function introduces more than 5 value checks for the same parameter, use an associative map:

```go
var associativeMap = map[string]ToolHandler
```

Where `ToolHandler` is an interface defined in `interfaces.go`. The map value is never a raw `func` reference — it is always a struct implementing the handler interface. This ensures every handler is independently testable, mockable and inspectable. This is a HARD rule.

```go
// interfaces.go
type ToolHandler interface {
    Handle(dc dispatchCtx, call ToolCall) string
}

// handler_memory.go
type memoryStoreHandler struct { repo MemoryRepository }
func (h *memoryStoreHandler) Handle(dc dispatchCtx, call ToolCall) string { ... }

// dispatcher.go
var handlers = map[string]ToolHandler{
    "memory_store": &memoryStoreHandler{repo: repo},
}
```

- **Rule 6.1:** Associative maps are initialized in the struct constructor or `init()`, never inline at the call site.
- **Rule 6.2:** Associative maps are NEVER cross-package. They are package-scoped and can use `sync.Once` to load once and reuse within the package context.
- **Rule 6.3:** Every handler in an associative map must be a named struct implementing the handler interface. Raw function references in maps are not permitted.

**Rule 7: Objects and interfaces.**
Proper structures and interfaces must be used throughout. Repository, Integration, Service, Controller — all must have interfaces and implement them. If a service containing business logic uses an XYZ integration, it must reference the interface that integration implements, never the concrete type. This enables full mocking during testing and hot-swap of implementations by configuration.

- **Rule 7.1: Interface arguments.** Function and method arguments must use interfaces, not concrete types, wherever the argument is a struct with behaviour. If you are passing a struct as an argument and that struct has methods that the function calls, the argument type must be an interface. Concrete structs are permitted as arguments only for pure data carriers — models, DTOs, value objects with no behaviour.

- **Rule 7.2: Interface return types.** Constructors and factory functions must return the interface the constructed type implements, not the concrete type. Returning a concrete type leaks the implementation to the caller, prevents mocking at the call site and couples the caller to the implementation detail.

- **Rule 7.3: Composition root exception.** `main.go` is the composition root and the only place where concrete types are permitted to be referenced directly. This is where the dependency graph is wired — concrete implementations are instantiated, injected into their interfaces and passed inward. Nowhere else in the codebase may a concrete type be referenced where an interface exists. If you find yourself needing a concrete type outside of `main.go`, that is a signal the dependency is not properly injected.

- **Rule 7.4: `interfaces.go` convention.** All interfaces for a package are defined in a single `interfaces.go` file, package-scoped. Interfaces are never scattered across implementation files. This makes the package contract immediately inspectable in one place and prevents interface definitions from drifting into files that also contain implementations.

The full dependency inversion chain is:
```
Field references   → interface  (Rule 7)
Function arguments → interface  (Rule 7.1)
Return types       → interface  (Rule 7.2)
Composition root   → main.go only  (Rule 7.3)
All interfaces     → interfaces.go  (Rule 7.4)
```

**Rule 8: No runtime model construction.**
Models are not constructed on the fly. Do NOT use `gin.H` to address API contracts. Response and request shapes must be added to `models.go` as named structs. `var resp struct { ...fields... }` is a hard NO. Use the DECORATOR pattern to merge model similarities. `models.go` files are per-package and are used in test mocking. A struct defined inside a function or method body is a BUG.

The DECORATOR pattern for shared model fields:
```go
// models.go
type baseResponse struct {
    RequestID string `json:"request_id"`
    Timestamp int64  `json:"timestamp"`
}

type CommandResultResponse struct {
    baseResponse
    Command string `json:"command"`
    Stdout  string `json:"stdout"`
    Stderr  string `json:"stderr"`
}

type ErrorResponse struct {
    baseResponse
    Error string `json:"error"`
    Code  int    `json:"code"`
}
```

- **Rule 8.1:** `models.go` is per-package. Models are never cross-package imported for response shaping.

- **Rule 8.2:** Response construction helpers — serialization, envelope wrapping, error response formatting, emission — live in `output.go`, package-scoped. They use named models from `models.go`. Neither `utils.go` nor handler files construct raw response payloads directly.

- **Rule 8.3: `errors.go` convention.** Named error types and sentinel errors belong in `errors.go`, package-scoped. Inline error strings (`"error: command execution failed"`) are not permitted where a named error type would be more expressive and testable. Custom error types implement the `error` interface and are defined in `errors.go`, never inside function bodies or handler files.

**Rule 9: Utility files.**
All functions supporting handlers and methods are placed in `utils.go` on a per-package basis. These include adapters, validators, transformers, classifiers, filters and other atomic helpers. Each function in `utils.go` is atomic — self-contained and independently testable with both positive (happy path) and negative (error, failure, branching) test cases. Functions in `utils.go` are transport-agnostic — they have no knowledge of SSE, JSON, WebSocket or any other output mechanism.

- **Rule 9.1:** Any function that constructs, formats or emits an API response — whether SSE, JSON, WebSocket or any other transport — belongs in `output.go`, not `utils.go`. The distinction is strict: `utils.go` transforms data, `output.go` delivers it. Do not let `utils.go` become a second God file.

The layer chain is:
```
models.go    — shapes (what the data looks like)
output.go    — construction + emission (how it is delivered)
utils.go     — pure transforms, zero transport knowledge
handlers     — orchestration only, call facades
```

**Rule 10: `go:generate` usage.**
`go:generate` is permitted only for repetitive interface mocks (use `mockgen`) and boilerplate that would otherwise be copy-pasted across 3+ files. Document each `//go:generate` directive with a comment explaining why generation was chosen over abstraction.

---

## Code Quality Rules

**Rule 11: Cognitive complexity — 25-line limit.**
No function or method body may exceed 25 lines of code. If a function is materially over that, it is not finished and must be decomposed before the refactor of that unit is considered complete.

**What counts as a line.** Code lines only. Blank lines and comment lines are not code and are not counted — the limit exists to bound how much a reader must hold in their head at once, and an explanation reduces that load rather than adding to it.

**The tolerance: 25 + 2, so 27.** Two lines over is acceptable where the body is one idea read top to bottom and splitting it would only name half a sequence. That is the whole of the ordinary allowance — 27 code lines, not "roughly 10%", not 28. Since comments do not count, a heavily commented body may run well past 27 lines in the file and still be inside the rule; what is measured is code.

**The exception: up to 30 code lines, and only to avoid making the code worse.** A body may run to 30 when extracting the excess would **drastically increase complexity rather than reduce it**. That is a strong claim, so it is not a matter of taste: the body must fail at least one of the five tests below, and the GoDoc must name which one.

| Test | The exception applies when extracting would… |
|---|---|
| **Parameters** | require **four or more arguments**, or return three or more values, purely to carry state across the new boundary. The signature would then be longer to read than the lines it hides |
| **Naming** | leave a fragment that cannot be given an honest name. If the only available names are `step2`, `rest`, `finish`, `doTheOtherPart` or the parent's name with a suffix, the fragment is not a unit — it is half of one |
| **Control flow** | move a `break`, `continue`, `goto` or bare `return` across a function boundary, so the same behaviour needs a sentinel value, a named error or a bool the caller must remember to check. Extraction has then added a protocol |
| **Single derivation** | split one arithmetic or geometric derivation whose intermediate values have no meaning on their own — a layout rectangle, a cache key, a wrap-and-measure pass. Neither half can be verified without the other in front of you |
| **Locking / lifetime** | widen a critical section, require passing a held lock, or force a `defer` to be re-established in the callee. Splitting a locked region across two functions is how a race is introduced |

**What does NOT qualify**, however true it feels:

- *"It is all one topic"* or *"it reads fine as it is"*. Cohesion is the argument for a function, not against splitting one.
- *"An extra call would cost performance."* Rule 12 forbids that reasoning outright, absent profiler data and a benchmark.
- *"The extracted name would be a little awkward."* Awkward is not dishonest — only the Naming test's *impossible* counts.
- **The body does several things.** Never. That one is over the limit at 25 lines and at 20, and no test above can rescue it.

**How it is recorded.** One clause in the GoDoc, naming the test: *"Runs to 29 lines: extracting the placement arithmetic would need six parameters and leave a fragment nothing can honestly be called (Rule 11, Parameters/Naming)."* An over-length body with no such clause is simply over the limit, and a reviewer removes it rather than debating it.

**It is rare by construction.** Two or three occurrences in a whole project is expected; several in one package means the design is wrong upstream of any single function — a struct is carrying state that should be its own type, and the fix is there, not in the body that got long.

Past 30 the rule is hard, and the excess is decomposed rather than explained away.

Both the tolerance and the exception are for a function that is already well written and happens to land just over. Neither is a target to aim at, and neither is reached for while writing — they are found afterwards, when a finished body turns out to measure 28 and every way of splitting it is worse.

Decomposition strategies in order of preference:
1. Extract named sub-steps into private methods on the same struct.
2. Aggregate multiple operations behind a descriptive method name that reads like a sentence.
3. Externalize to a collaborator struct via its interface.

**Rule 12: Compiler trust.**
Do not optimize for fewer function calls. The Go compiler inlines and optimizes aggressively. A chain of 10 small function calls with descriptive names is always preferred over one 50-line block that avoids call overhead. We optimize for human readability and maintainability, not instruction count. Never justify keeping code together for performance reasons at this level. If a profiler with real workload data identifies a specific bottleneck, address it then, in isolation, with a benchmark and a comment explaining the trade-off — not preemptively, not speculatively.

**Rule 13: Readability over minimum effort.**
"Minimum effort" is not a solution. Functions and methods must be designed properly. If a file implements a controller, service or repository and contains only free-floating functions without a wrapping structure, that is BAD design. Free-floating functions are for utility functions only (adapters, validators, classifiers, transformers, filters etc.). We practice OOP in Go and prioritize organization and readability above minimum effort. Do not put everything in one function.

**Rule 14: Self-documenting code.**
Prioritize self-documenting naming at every level — packages, files, structs, interfaces, methods, functions and variables. The name is the documentation. If a name requires a comment to clarify what it does, rename it.

**Rule 15: Documentation on signatures, not in bodies.**
Documentation belongs on the function or method signature, not inside the body. Every exported and non-trivial unexported function must have a GoDoc comment explaining what it does, why it exists and any non-obvious behavioral contracts.

- **Rule 15.1:** A multi-line comment inside a function body is a refactoring signal, not a documentation strategy. If you feel the need to explain what a block of code does with more than one line of comment, that block must become a named function with a GoDoc comment instead.

- **Rule 15.2:** Single-line inline comments are permitted only for non-obvious values or magic constants. Example: `// 1800s — hard cap imposed by executor` is acceptable. A 3-line comment explaining a branching strategy is not.

- **Rule 15.3:** The function name and its GoDoc comment are the documentation. The body must be self-evident from reading the extracted sub-function names alone. If you need a comment to explain what a block of code does, that block is a function that has not been extracted yet.

---

## Testing

**Rule 16: Testing strategy.**
The hexagonal architecture makes the testing strategy explicit: swap any adapter with a mock, and core logic is fully testable in isolation — no network, no disk, no Gin required.

**Rule 17: Mocking.**
Mocking is the GO-TO mechanism inside the repository. Projects and packages introduce interfaces that are mocked using `gomock`. `gomock` is executed in the testing phase as a pre-requisite and must be supported by `//go:generate` directives.

- **Rule 17.1: `mockgen` comes from Bazel, never from `PATH`.** The generator is `@org_uber_go_mock//mockgen`, run as `bazel run @org_uber_go_mock//mockgen -- <args>`. Do NOT `go install` it into `~/go/bin` — that is non-hermetic and drifts per machine. A project consuming it declares `go.uber.org/mock` in its `go.mod`; the repo is already surfaced in `MODULE.bazel`'s `use_repo(go_deps, ...)` list.

- **Rule 17.2: Generated mocks are committed.** They are ordinary `srcs` in the `go_test` or a dedicated `go_library`. The build never invokes the generator — this keeps it hermetic and satisfies the no-runtime-code-generation constraint. `//go:generate` documents how to regenerate; it is not part of the build. Projects ship a `gen_mocks.sh` at the project root, the mocking counterpart to `gen_coverage.sh`.

- **Rule 17.3: Regenerate on every interface change.** A stale committed mock still compiles and silently tests the old contract. Regenerating is part of changing an interface, not a follow-up task.

See `ORG.md` §5 for the concrete wiring and directive form.

**Rule 18: Test coverage.**
Every utility function in `utils.go` must have both positive (happy path) and negative (error, failure, edge case) test cases. Handler logic is tested via mocked interfaces. No test may depend on real network, real disk or real external services.

- **Rule 18.1: Test file requirement.** Every handler file must have a corresponding `_test.go` file. If a handler is created and no test file exists, the work is incomplete. At minimum a stub test file must be created with `TODO` markers for each method that requires coverage. Stubs are not acceptable as final state — they are a tracking mechanism only.

- **Rule 18.2: Benchmarks — utility functions (REQUIRED).** Every function in `utils.go` must have a corresponding `BenchmarkXxx` function in the `_test.go` file. Utility functions are the most frequently called, pure and side-effect-free — making them the easiest and highest-value targets for benchmarking.

```go
func BenchmarkTruncateOutput(b *testing.B) {
    for b.Loop() {
        truncateOutput(sampleInput, 4096, "stdout")
    }
}
```

- **Rule 18.3: Benchmarks — structs, methods and integrations (RECOMMENDED).** Benchmarks for handler structs, service methods and adapter integrations are strongly encouraged but not mandatory. They must be added when: a method is on a hot path, a performance regression has been observed, or a refactor changes the internal structure of a previously benchmarked component.

---

## Concurrency

**Rule 20: Concurrency is explicit, never accidental.**
Go's concurrency primitives — goroutines, channels, mutexes, WaitGroups, atomic operations — must be used deliberately and consistently. Shared state without synchronization is a bug, not a style choice. Claude Code must not omit concurrency primitives because "it works in testing" — concurrent access issues are timing-dependent and will surface in production under load.

- **Rule 20.1: Mutexes.** Any struct field that is read or written from more than one goroutine must be protected by a `sync.Mutex` or `sync.RWMutex`. Use `RWMutex` when reads significantly outnumber writes. Mutex fields are named `mu` by convention and are never exported. Document in the GoDoc which fields the mutex protects.

```go
type store struct {
    mu    sync.RWMutex // protects entries
    entries map[string]Entry
}
```

- **Rule 20.2: WaitGroups.** Any function that spawns goroutines and must wait for their completion must use `sync.WaitGroup`. A goroutine spawned without a WaitGroup or channel rendezvous is a leak unless it is explicitly fire-and-forget with a documented lifecycle.

- **Rule 20.3: Channels.** Prefer channels over shared memory for communication between goroutines. Channel direction must be declared at the function signature level (`chan<-`, `<-chan`). Unbuffered channels are default; buffered channels require a comment explaining the chosen buffer size and why blocking would be incorrect.

- **Rule 20.4: `defer` for cleanup.** `defer` must be used for all resource cleanup — mutex unlocks, WaitGroup dones, file closes, connection releases. A lock acquired without a corresponding `defer mu.Unlock()` is a bug. A file opened without `defer f.Close()` is a resource leak. No exceptions.

```go
func (s *store) get(key string) (Entry, bool) {
    s.mu.RLock()
    defer s.mu.RUnlock()
    e, ok := s.entries[key]
    return e, ok
}
```

- **Rule 20.5: Context propagation.** All blocking operations — HTTP calls, database queries, command execution, channel receives with timeout — must respect `context.Context`. Context is always the first argument. Operations that ignore context cancellation are bugs. Never use `context.Background()` inside a handler or service — it must be threaded from the caller.

- **Rule 20.6: Goroutine ownership.** Every goroutine must have a clearly documented owner responsible for its lifecycle. If a goroutine is spawned inside a method, the method's GoDoc must state: what the goroutine does, how it terminates, and what synchronizes its completion. Anonymous goroutines with no documented lifecycle are not permitted in production code.

---

## Command Line Interface

**Rule 21: `flag` package for all CLI applications.**
All command line applications must use the standard `flag` package (or `pflag` for POSIX-style flags) for argument parsing. Raw `os.Args` indexing is not permitted. Each flag must have a name, default value and usage string. Boolean flags, string flags and integer flags must each use their typed constructor (`flag.Bool`, `flag.String`, `flag.Int` etc.).

```go
var (
    addr    = flag.String("addr", ":8080", "HTTP server listen address")
    verbose = flag.Bool("verbose", false, "enable verbose logging")
    config  = flag.String("config", "", "path to config file (required)")
)

func main() {
    flag.Parse()
    if *config == "" {
        fmt.Fprintln(os.Stderr, "error: -config is required")
        flag.Usage()
        os.Exit(1)
    }
}
```

- **Rule 21.1: `flag.Usage` must be overridden.** The default `flag.Usage` output is minimal and unhelpful. Every CLI application must override `flag.Usage` with a function that prints: the application name, a one-line description, usage syntax, and the full flag set via `flag.PrintDefaults()`. This runs automatically on `-help`, `-h` and on invalid input.

```go
func init() {
    flag.Usage = func() {
        fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
        fmt.Fprintf(os.Stderr, "Purple AI assistant server.\n\n")
        fmt.Fprintf(os.Stderr, "Options:\n")
        flag.PrintDefaults()
    }
}
```

- **Rule 21.2: Required flags must be validated explicitly.** The `flag` package has no built-in required flag concept. After `flag.Parse()`, validate all required flags immediately and call `flag.Usage()` followed by `os.Exit(1)` on missing or invalid values. Validation belongs in `main.go`, not scattered across the application.

- **Rule 21.3: Flag definitions belong in `main.go`.** Flag variables are declared at package level in `main.go` and passed into the application via constructor arguments. Services and handlers must never call `flag.Lookup` or reference flag variables directly — they receive their configuration as typed values through dependency injection.

---

## Security

**Rule 22: Secrets and sensitive values.**
Sensitive values — passwords, tokens, keys, credentials — must never persist in struct fields between calls. They must be accepted as arguments, used immediately and zeroed after use. Zeroing must use `strings.Repeat("\x00", len(secret))` followed by reassignment to empty string, or `copy` over a byte slice. Note that Go's garbage collector does not guarantee memory erasure — zeroing is a best-effort mitigation, not a cryptographic guarantee. If stronger guarantees are required, use a dedicated secrets management library with locked memory.

- **Rule 22.1:** A struct field that holds a password or token between method calls is an architectural violation. Inject credentials at call time via interface arguments, never store them on the struct.

- **Rule 22.2:** Sensitive values must never appear in log output, error strings, SSE payloads or any serialized model. Scrub before any output construction.

---

## Tooling

**Rule 23: Bazel — the single build authority.**
This is a Bazel monorepo, and **Bazel rules it.** Every project — without exception — is built, tested, covered and run through Bazel. Agents integrate and align with the Bazel structure: update `BUILD` files, add/modify build/run/test targets, and keep dependencies in check. The `bazel` command is available to the Agent. All projects are aligned to Bazel; new projects are Bazel-only from the start, and any project still carrying native-toolchain build/coverage machinery is migrated to Bazel.

- **Rule 23.2: Bazel-first — always prefer Bazel over the native language toolchain.** If Bazel provides a capability that the language's own compiler/tester/tooling also provides — **build, test, coverage, run, benchmark, dependency resolution** — the Bazel path MUST be used, and the native path MUST NOT be mixed in for the same capability. Concretely for Go: a project builds from its `BUILD` files (Bazel resolves packages by `importpath` + label deps), so **a `go.mod`/`go.work` is not required and MUST NOT be relied on for building or coverage.** Do not reach for `go build`/`go test`/`go test -coverprofile` when `bazel build`/`bazel test`/`bazel coverage` cover it. This keeps the whole monorepo hermetic, consistent and single-sourced on Bazel's toolchain. (`gofmt`/`go vet` as pure formatters/linters are fine — they are not build/test/coverage.)

- **Rule 23.1: Coverage output — via Bazel (Rule 23.2).** `bazel coverage` must be run so that `coverage.out` (Go coverprofile format) exists in the project root before `sonar-scanner`. rules_go emits **LCOV**, but SonarQube's Go analyzer (`sonar.go.coverage.reportPaths`) parses **only** Go's native coverprofile format, so the combined LCOV report is converted (awk, no Python — per the Go-tooling constraints). This is the standard flow — see any project's `gen_coverage.sh` (e.g. `tools/qmc`, `userland/quokkaos`):

```bash
bazel coverage --combined_report=lcov //path/to/project/...
# convert bazel-out/_coverage/_coverage_report.dat (LCOV SF:/DA:) → Go coverprofile → coverage.out
```

Native `go test -coverprofile` MUST NOT be used for the Sonar gate (Rule 23.2). `coverage.out` must exist before `sonar-scanner` is invoked.

**Rule 24: Code quality — Binnacle (RIO deviation from `$MONOREPO`, operator's decision 2026-12-17).**
In RIO, **Binnacle is the code-quality tool and its quality gate is the gate.** Binnacle (built from `$MONOREPO/src/go/tools/binnacle`) is a SonarQube-compatible server; on this laptop it runs as the systemd user service `binnacle` at `http://127.0.0.1:8131` (gRPC `127.0.0.1:8132`, data `~/.local/share/binnacle`). A scan is `./gen_binnacle.sh <project path>` after the project's `gen_coverage.sh`; its token is `binnacletoken.txt` at the repository root (made in Binnacle under the profile's Tokens), gitignored and never committed. SonarQube (`http://192.168.86.242:9000`, `sonartoken.txt`) is optional here — a second opinion when wanted, never a gate. Everything below that says "Sonar"/"SonarQube" reads as Binnacle in RIO; the `sonar-project.properties` file format is shared by both, which is why it keeps its name.

Scan participation is determined by the following decision logic, evaluated in order:

1. If `sonar-project.properties` already exists in the project directory — use it as-is and proceed to scan.
2. If `sonar-project.properties` does not exist but a `go.mod` file exists in the same directory (and that directory is not the Monorepo root) — the Agent **must create** `sonar-project.properties` automatically before finalizing work.
3. If neither file exists, or the directory is the Monorepo root — skip Sonar entirely.

- **Rule 24.1: Auto-generated `sonar-project.properties`.** When creating the file automatically, the project key is derived from the Bazel target path of the project root — for example, a project at `tools/qmc` gets the key `rio.tools.qmc` (path separators replaced with dots). The generated file must include at minimum:

```properties
sonar.projectKey=rio.tools.qmc
sonar.projectName=qmc
sonar.sources=.
sonar.exclusions=**/*_test.go,**/vendor/**,**/testdata/**,**/*_bench.go
sonar.tests=.
sonar.test.inclusions=**/*_test.go
sonar.go.coverage.reportPaths=coverage.out
```

- **Rule 24.2:** For all projects where scanning applies (rules 1 or 2 above), `./gen_binnacle.sh <project>` must be run at finalization of work. Results are validated via Binnacle's (SonarQube-compatible) API and all issues must be resolved before the task is considered complete.

- **Rule 24.3:** Auto-generated `sonar-project.properties` files must be committed to the repository. They are project configuration, not ephemeral artifacts. Once created they are owned by the project and can be manually tuned.

- **Rule 24.4: Binnacle is primary (RIO).** In `$MONOREPO`, Binnacle runs side by side with SonarQube while it proves itself; in RIO that trial is over by the operator's decision: Binnacle's gate decides. A suspected Binnacle defect (a finding SonarQube would not raise, or one it misses) is recorded in `$MONOREPO/src/go/tools/binnacle/TASK.md` as a parity defect, and can be checked against SonarQube on demand.

---

## Security Regression — CVE Validation

**Rule 25: CVE regression suite — mandatory before finishing.**
Every project maintains a dedicated CVE/security regression suite — the **CVE directory**, `test/cve/` (or a clearly-named `cve_test.go` within the project's black-box `test/e2e` harness) — that adversarially proves the product is not vulnerable to the security issues affecting its product class. This suite MUST be run, and pass, **after the rest of the tests and before any task is considered complete** — a hard gate alongside the Sonar gate (Rule 24.2). "It builds and the unit tests pass" is never sufficient: the product must be demonstrably safe. Real issues found here are fixed before completion, and every mitigation gets a corresponding test.

- **Rule 25.1: Product-class CVE coverage — including other vendors.** Identify the product category (e.g. SMTP/IMAP mail server, OAuth2/OIDC identity provider or relying party, webmail, web/API service, file store) and enumerate every CVE class that affects that category. This **explicitly includes vulnerabilities first disclosed in a different brand/vendor's product with similar functionality** — same functionality means same risk, and "it was someone else's bug" is not an exemption. Examples: a from-scratch SMTP server is validated against the Exim/Postfix/Sendmail and SMTP-smuggling CVE classes; an OIDC provider/RP against the Keycloak/Okta/Auth0-class issues (algorithm confusion, PKCE downgrade, open redirect, state/nonce, token leakage); a webmail against the Roundcube/Zimbra stored/reflected-XSS classes.

- **Rule 25.2: Always validate against the latest CVEs.** At implementation time, check the most recent CVE disclosures for the product class, its protocols and its dependencies, and add a regression test (or a documented, reproducible validation) for each applicable one. Re-run the full CVE suite before finishing and keep it current as new CVEs are published — the audit is repeated, not a one-time event.

- **Rule 25.3: Adversarial, comprehensive, test-backed.** Each check is written from the attacker's perspective (assume both an unauthenticated and an authenticated attacker probing other tenants' identifiers). At minimum the suite covers the standard application classes — broken access control / IDOR and per-tenant (per-profile) isolation, injection (SQL, command, template), XSS, CSRF, SSRF, authentication & session handling (and for OAuth/OIDC: state, PKCE, open redirect, scope enforcement, token leakage, algorithm confusion, session fixation), insecure file upload, denial-of-service / resource exhaustion (incl. unbounded recursion and oversized/slow requests), secret leakage in logs/errors, and prompt-injection for any LLM-backed feature — **plus** the protocol- and category-specific classes from Rule 25.1.

---

## Deployment

**Rule 26: Deployable projects ship a `deploy/lan-http/` bundle.**
Any project that is deployed must include a self-contained deployment directory at **`deploy/lan-http/`** — a complete bundle that runs the service on the local network behind the shared nginx reverse proxy over HTTP. This is the standard interim deployment used until a registered domain and TLS certificate are available.

- **Rule 26.1: Required contents of `deploy/lan-http/`.**
  - the built service **binary** (or a documented `bazel build … && cp` step that produces it for the target architecture);
  - a hardened **systemd unit** (`<service>.service`): listens on **loopback only** (`127.0.0.1:<port>`); `DynamicUser=yes` + `StateDirectory=<org>/<project>` for persistent data; `EnvironmentFile=` for any secrets/config (secrets are **never** inlined in the unit); standard sandboxing (`NoNewPrivileges`, `ProtectSystem=strict`, `ProtectHome`, `PrivateTmp`, `RestrictAddressFamilies`, etc.);
  - an **nginx vhost** (`nginx-<host>.conf`): `server_name <host>` → the loopback `upstream`, passing `Host`, `X-Forwarded-For` and `X-Forwarded-Proto`, plus `client_max_body_size` where the app accepts uploads;
  - a **config/secret template** (`*.env.example`) when the service needs configuration, installed at mode `0600`;
  - an idempotent **`install.sh`**: installs the binary (and runs `restorecon` for SELinux on Fedora hosts), installs + enables the systemd unit, installs the nginx vhost **only as a new file — never editing or clobbering the operator's existing nginx config**, runs `nginx -t` before reloading, opens firewalld where required, and health-checks the result;
  - a **`README.md`**: prerequisites (the internal DNS record, target architecture), the exact copy/install steps, first-run / admin bootstrap, verification commands, operations (logs, restart, backup), and the path to switch to HTTPS later.

- **Rule 26.2: Conventions.** The binary is installed under `/opt/<org>/<project>/` and persistent state under `/var/lib/<org>/<project>/`; the service listens on loopback only (nginx owns `:80`). Secrets live in the `EnvironmentFile` (`0600`), never in the unit, the bundle, or the repository. The bundle must be verified — a build plus a `/healthz` (and where applicable a `-local-test`) smoke — before the work is considered finished.

- **Rule 26.3: HTTPS is the follow-on profile.** The `lan-http` bundle is intentionally HTTP-behind-nginx. When a real domain and TLS certificate are available, add a parallel deployment profile (e.g. `deploy/https/`) that terminates TLS at nginx and flips the service to the `https` scheme, without breaking the `lan-http` bundle. Any HTTP-only limitation (e.g. browser features such as WebAuthn that require a secure context) must be called out in the bundle's `README.md`.

---

## Packaging — Installable Artifacts

**Rule 27: Projects installed on a user's machine ship a package, built by Bazel.**
A tool a human installs — a CLI, a desktop application — is delivered as a package, not as a "copy this binary" instruction. The package is produced by a Bazel target in the project's `BUILD`, wrapping an artifact Bazel has already built; packaging never compiles anything itself. **`$MONOREPO/RPM.md` is the reference** (RIO has no packaged project yet) for the formats, the target shapes, the conventions and the release procedure; `$MONOREPO/src/go/ai/tooling/purple` is the proven end-to-end example.

This rule governs artifacts a user installs. Network services deployed to a host are Rule 26 instead, and the two are not interchangeable.

- **Rule 27.1: RPM is the default format.** Fedora is the target platform, so every packaged project ships an RPM. TGZ is added when users on other distributions matter; AppImage when the application carries heavy runtime dependencies (GTK, WebKit) that a user should not have to install. All three are built from the same binary, as `<name>_rpm`, `<name>_tgz` and `<name>_appimage`.

- **Rule 27.2: Packaging targets are tagged `manual`.** They shell out to host tools (`rpmbuild`, `appimagetool`, `ldd`) and are not hermetic, so a wildcard build must never pick them up — those tools are not present on every machine (`rpm-build` and the GUI `-devel` packages are installable only with root), and the whole-tree green check has to stay green. Whether they are present on *this* machine is checked before packaging work starts, never assumed (Rule 27.7). The consequence is that a broken packaging target is invisible to `bazel build //...`: build it explicitly when cutting a release.

- **Rule 27.3: A package installs files and changes nothing else.** Installing must not enable a service, edit a user's shell configuration, or alter global state. Shell integration and autostart are opt-in per user, documented in the project's `README.md` — typically one line such as `eval "$(<name> init bash)"` added to `~/.bashrc`.

- **Rule 27.4: Every packaged project ships its own `RPM.md`.** The root `RPM.md` is the general guide; the project's is the narrow path — prerequisites, the exact build command, what lands on disk, install, verification **by running the program**, and uninstall. Project-specific packaging detail belongs there, not in the root document.

- **Rule 27.5: Release gates come before artifacts.** No package is built for release until the project's gates pass — the full test suite, the CVE regression suite with zero skipped cases (Rule 25), and the SonarQube scan where reachable (Rule 24.2). A package is then verified by installing and running it, not by inspecting the build log: `bazel-bin` points at the most recent configuration's output tree, so an artifact staged after a `bazel coverage` run is instrumented rather than the one intended to ship.

- **Rule 27.6: A released package maintains a changelog, in both required formats.** Every project that ships a package keeps a `CHANGELOG.md` at its root (Keep a Changelog format, newest release first) *and* a `%changelog` entry in its `.spec`. The two must say the same thing: the spec's changelog is what `rpm -q --changelog` and `dnf` show, and some projects publish it to a website and display it in-app, so a divergence is visible to users rather than internal. Entries are written for the user — what changed and what they must do about it — not as commit messages, and a security-relevant change is called out as such rather than folded into "fixed". Both are updated in the same commit as the version bump, before any artifact is built. Format details, and the rules rpm does and does not actually enforce, are in `the repository root/RPM.md` §9.

- **Rule 27.7: Validate the packaging toolchain before starting packaging work — and stop if it is absent.** `rpmbuild` (and every other host tool the target shells out to: `pkg-config` and the relevant `-devel` packages for a GUI binary, `appimagetool` for an AppImage) is checked **first**, before a `BUILD` file, a spec, a version bump or a changelog entry is touched. If one is missing, **stop immediately**, report every missing tool in one message, and notify the operator over the SMS FIFO — do not scaffold work "for later" and do not adopt a workaround unasked. These tools need root to install, which an agent does not have, so work started before the check cannot be finished or verified, and unverified packaging work is worthless (Rule 27.2: a broken packaging target is invisible to a wildcard build). Taking the no-root fallback is the operator's decision, not the agent's.

---

## Versioning

**Rule 28: One version scheme across the repository — `MAJOR.MINOR.BUILD`.**
Every project is versioned the same way, from one place:

| Part | What it is | Who changes it |
|---|---|---|
| `MAJOR` | Backward-incompatible changes, and major milestones | The operator's call — never raised by an agent on its own initiative |
| `MINOR` | Features added, removed or modified: the day-to-day number | Raised with the work that changes what a user can do |
| `BUILD` | The **unix timestamp** of the build | Nobody: it is the clock's |

`MAJOR.MINOR` is the **series**, and it is the monorepo's, not a project's: the single constant `RIO_VERSION` in **`the repository root/version.bzl`**. `BUILD` is never written down — it is taken at build time, so two builds of one series are always ordered and a build number is never chosen by hand.

- **Rule 28.1: A Bazel target takes both parts from Bazel.** `load("//:version.bzl", "RIO_VERSION")` for the series, and Bazel's own stamp `{BUILD_TIMESTAMP}` for the build, through `x_defs` on the `go_library` the binary embeds. The stamp exists only in a build run with **`--stamp`**, so a release build is a `--stamp` build; anything else reports build `0` rather than an invented number. `tools/qmc` is a worked example, and prints it with `-version`.
- **Rule 28.2: Shell scripts read the same constant** (`sed -n 's/^RIO_VERSION = "\(.*\)"$/\1/p' version.bzl`) and append `date +%s`. A second copy of the series anywhere — a spec, a constant in a source file, a README — is the defect this rule exists to prevent.
- **Rule 28.3: A version never reveals itself to an anonymous caller.** It is printed by a flag and written to the start-up log; it is not added to a health endpoint or a response header, where it tells an attacker which known defects apply.
- **Rule 28.4: Projects that already ship packages keep their numbers until the operator migrates them.** An RPM's version only ever goes up: moving a package whose `Version:` is a bare timestamp (`purple`), or `0.6.0` (`basalt`), onto `1.0.<timestamp>` is an ordering decision (and for the timestamp ones an `Epoch`), made per package by the operator — not a side effect of adopting this rule.

---

## Security Posture

**Rule 29: The scanners run at the completion of every feature, and what they find is recorded.**
A feature is not finished until `the repository root/gen_security_posture.sh <project path>` has been run for the project and its findings triaged. This is a gate alongside the CVE regression suite (Rule 25) and it runs **before** the SonarQube scan (Rule 24.2), which closes the sequence:

| Order | Check | Command the script runs |
|---|---|---|
| 1 | `golint` | `golint ./...` |
| 2 | `go vet` | `go vet ./...` |
| 3 | `govulncheck` | `govulncheck ./...` |
| 4 | `gosec` | `gosec ./...` |
| 5 | `semgrep` | `semgrep --config p/golang --config p/owasp-top-ten --config p/secrets` (telemetry off) |
| 6 | `golangci-lint` | `golangci-lint run ./...` |
| 7 | race detector | `bazel test --@io_bazel_rules_go//go/config:race --test_timeout=3600 //<project>/...` — the Bazel form of `go test -race` (Rule 23.2); the long limit because the detector makes a storage-heavy suite several times slower |
| 8 | `gitleaks` | `gitleaks detect`, over the working tree and over the project path's history. Git here is local-only, so this guards the tree itself and anything later exported from it |
| 9 | Binnacle | `gen_coverage.sh`, then `./gen_binnacle.sh <project>`, then the issues read back through its API (Rule 24) |
| 10 | SonarQube (optional) | `sonar-scanner` against `http://192.168.86.242:9000`, only when a second opinion is wanted (Rule 24.4) |

- **Rule 29.1: Every run is an entry in the project's `SECURITY_POSTURE.md` — every run, without exception.** Dated, newest first, like a changelog, and carrying the version it was measured at (Rule 28). The entry of a release is marked `RELEASE` (`gen_security_posture.sh <project> --release`). The file is committed: it is the record of how the project's posture moved, and a run that is not in it did not happen. The script writes the entry from an exit trap, so a run that was interrupted, timed out or stopped for a missing scanner is recorded too — marked **INCOMPLETE**, with each check that did not run saying "not run" rather than looking clean. **An entry is never deleted or regenerated to make the file open on a better result**: a bad first run followed by a clean second one is two entries, and the second one's triage says what changed between them.
- **Rule 29.2: The script measures; triage is the work.** It writes the counts and an empty *Triage* section. Whoever ran it reads the raw reports (`<project>/.secscan/`, gitignored), **fixes what is real**, and writes what was fixed, what is accepted and why — a false positive with its reason, a finding in code the task did not touch as backlog. An entry whose triage still reads "not written yet" is unfinished work.
- **Rule 29.3: New code is held to zero.** A finding in code the feature added or changed is fixed or individually justified before the feature is done. Findings that predate the feature are counted, never silently adopted as the new normal: the entry says how many there were before and after.
- **Rule 29.4: A missing scanner stops the run.** The script checks every scanner first and names all the missing ones in one message; a posture with a scanner skipped reads as cleaner than it is. The scanners live in `the repository root/tools/secscan/` (gitignored, per machine); the install lines are at the top of the script. `semgrep` is a Python program — an external scanner like `sonar-scanner`, on which no project's build, test or code generation depends, so the Go "No Python" constraint is not in play.
- **Rule 29.5: Native Go tools here are scanners, not the build.** `go vet`, `golint`, `gosec`, `govulncheck` and `golangci-lint` read the project through its `go.mod` and `go.work`, which is why they stay accurate (ORG.md §2). They decide nothing about building, testing or coverage — that remains Bazel's (Rule 23.2), and it is why the race check goes through `bazel test`.
- **Rule 29.6: Every project carries its `SECURITY_POSTURE.md` in its own root.** The log lives at the project root — the directory holding the project's `go.mod`, beside `CLAUDE.md`, `sonar-project.properties` and `gen_coverage.sh` — never in a subdirectory, never one shared file for several projects, and never at the repository root. That applies to **every** project: a service, a CLI, a desktop application and a shared library under `lib/go/` alike. A project that has no `SECURITY_POSTURE.md` has not been through this gate yet: the first time it is worked on, run the script, which creates the file with that run as its first entry, and triage it — the backlog it shows is recorded, not hidden (Rule 29.3). When work touches several projects (a service and the shared library it changed), each one gets its own run and its own entry.
