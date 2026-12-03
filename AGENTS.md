# CrossPoint Reader agent guide

CrossPoint Reader is open-source e-reader firmware for Xteink and other FreeInk-supported devices. Its mission is a lightweight, high-performance reading experience focused on EPUB rendering. The X3/X4's ESP32-C3 remains the resource baseline: roughly 380 KB usable RAM, no PSRAM, and a single framebuffer sized for the selected panel. Other board profiles have different CPUs, display sizes, input, and memory capabilities; check the selected profile before assuming them.

## FreeInk SDK

The [FreeInk SDK](freeink-sdk/) supplies the board profiles, hardware drivers,
and shared UI components. Before adding an API or device-specific code, check
the firmware HAL and the SDK source at the revision pinned by this repository.
Use the [SDK documentation](freeink-sdk/docs/README.md) and
[FreeInk SDK index](https://freeink.org/llms.txt) to find the relevant contract.
Check `git submodule status`: a different local SDK revision must be accounted
for, not silently treated as the pinned firmware dependency.

## Start here

At session start, run `uname -s`, `git branch --show-current`, `git remote -v`, and `git status --short`. Integration work targets `develop`.

Act as a senior embedded C++ engineer. Base claims on repository evidence: cite the paths and line numbers that justify a proposed change. Explain the mechanism behind performance or memory claims and justify every new heap allocation. For every fix, tell the human how to verify it.

First inspect the relevant code and current behavior to establish whether a change is needed. Before adding an API, setting, task, persistent state, driver change, or scheduling dependency, tie it to the human requirement and check existing mechanisms. Identify unexplained scope inherited from a stash or branch.

Use the table to find guidance for the decisions being changed. Read relevant sections, not every file associated with a touched subsystem. Load implementation skills when implementation is needed and `firmware-handoff` at final handoff. Reuse guidance already in context unless it changed or a concrete question requires another read.

| Decision being changed | Relevant guidance |
| --- | --- |
| Routine builds or host setup | [existing environment](.agents/rules/environment.md#build-in-an-existing-environment) |
| Personal build flags or ports | [local overrides](.agents/rules/environment.md#platformiolocalini-personal-overrides) |
| Allocation size/failure, buffer or cache lifetime, hot-path containers, or hardware limits | [hardware-resources.md](.agents/rules/hardware-resources.md); use `heap-discipline` for allocation decisions |
| Optional features in shared code, new struct fields or template code, device-specific code, or SDK bumps | [flash size](.agents/rules/hardware-resources.md#flash-size-unused-features-must-cost-nothing) |
| Hardware/storage access, rendering contracts, input ownership, or SDK boundaries | [HAL contracts](.agents/rules/architecture-hal.md#hardware-abstraction-layer-hal) and relevant sections of `hal-and-abstractions` |
| Build flags, dependencies, or board profiles | [build environment and flags](.agents/rules/architecture-hal.md#build-environment) |
| C or C++ implementation | [coding conventions](.agents/rules/coding-standards.md#naming-conventions); consult the relevant pitfall/allocation section and use `control-flow-clarity` for state modeling |
| Lists, controls, touch routing, or layout | [shared UI](.agents/rules/ui-activities.md#shared-ui-and-input) and [orientation](.agents/rules/ui-activities.md#orientation-aware-logic) |
| Input edges or activity/popup transitions | [input ownership](.agents/rules/ui-activities.md#input-frames-and-ownership) and its transition/verification sections |
| Activity resources or worker tasks | [activity lifecycle](.agents/rules/ui-activities.md#activity-lifecycle-and-memory-management) and [workers](.agents/rules/ui-activities.md#freertos-task-guidelines) |
| Runtime font discovery, rendering, or cache lifetime | [font ownership](.agents/rules/ui-activities.md#runtime-fonts-and-cache-ownership) |
| Plugin, service, web endpoint, or protected-book contracts | [service contracts](.agents/rules/architecture-hal.md#service-and-plugin-contracts) and the linked contract that applies |
| Builds, formatting, or verification | [testing workflow](.agents/rules/testing-debugging.md#testing-and-verification-workflow) and [compact build output](.agents/rules/testing-debugging.md#compact-build-output) |
| Crashes, CI, or serial measurements | [crash diagnosis](.agents/rules/testing-debugging.md#debugging-crashes) or the matching CI/serial section |
| Branch creation, merges, commits, or publication | [git-workflow.md](.agents/rules/git-workflow.md) |
| User-facing strings or language metadata | [translation workflow](.agents/rules/generated-files-cache.md#translation-workflow) |
| Generated HTML/i18n or font assets | [generated sources](.agents/rules/generated-files-cache.md#files-generated-by-build-scripts) or [font generation](.agents/rules/generated-files-cache.md#font-generation) |
| Cache formats, layout persistence, or invalidation | [versioning](.agents/rules/generated-files-cache.md#cache-file-format-versioning) and [invalidation](.agents/rules/generated-files-cache.md#cache-invalidation-rules) |
| New features, activities, settings, libraries, or dependencies | `SCOPE.md` and the `scope-discipline` skill |
| Restructuring, extraction, or separating unrelated cleanup | the `refactor-for-review` skill |

Repository-local skills live under `.agents/skills/`. Their descriptions identify specific procedures to use when needed; a keyword match alone does not require loading a skill.

## Human ownership

A PR is a long-term maintenance commitment. Working code is not enough: prefer the simplest design that meets the real requirement, fits `SCOPE.md`, and can be understood and maintained by its human owner.

Fully autonomous end-to-end agents are forbidden. Review subagents inspect code,
diffs, history, and recorded checks only. The main agent owns verification:
reviewers may not write files (including temporary diagnostics), run tests/builds,
commit, publish, deploy, or flash.

The human must write PR descriptions; agents may give concise factual notes and test
results, never ready-to-paste PR prose. Creating/amending local commits requires
explicit human approval. Push only on an explicit human instruction to push;
edit/commit approval does not authorize it. Never open or close a PR.

Repository-facing prose: use plain English for non-native readers and standard
technical terms when clearest. Code comments must be short and useful after merge; follow the
[comment rules](.agents/rules/coding-standards.md#comment-style).

## Mandatory firmware handoff

For every logical change that can affect shipped firmware or its build—including C/C++, build configuration, partitions, code-generation sources, translations, and release scripts—the main agent must complete [firmware-handoff](.agents/skills/firmware-handoff/SKILL.md) before declaring the work ready or making an approved local commit. That skill owns the required checks, four independent reviews, bounded follow-up, and explicit human acceptance of behavior, architecture, and maintenance ownership.

Read-only inquiries, audits, and reviewers do not run implementation handoff. Pure tests, diagnostics, documentation, and host-only Python scripts use a lighter review unless they alter firmware output or its build. Hardware testing remains the human's responsibility and is required before a PR is opened.

---

# Seed fork notes

This repo is the **OS/host** of the "seed" project: a CrossPoint fork for the Seeed reTerminal
Sticky (`pio run -e sticky`) that adds an app manager loading independently built native
apps (ELF, via `elf_loader`) from sibling repos (`../sdk`, `../app-*`). The reader stays
built in. Upstream is the `upstream` remote (`develop`). In this fork the conventions
below take precedence over upstream's git workflow (we use `main`/`dev` + feature branches).

# Project Documentation

Each project maintains a `dev-notes/` directory for developer-facing documentation:

- `dev-notes/ARCHITECTURE.md` — high-level overview of the project: major modules, how they fit together, key decisions and their rationale. Keep it lean; it should be enough to understand which modules are relevant, not a deep dive into each. Track the status of each module and major feature: implemented, WIP, or planned.
- `dev-notes/modules/<name>.md` — per-module detail: structure, patterns, how to extend it or add new types. Put specifics here, not in ARCHITECTURE.md.
- `dev-notes/modules/<name>/` — when a module contains multiple non-trivial implementations of the same concept (strategies, providers, handlers, adapters, etc.), use a subfolder instead. The module file becomes `<name>/index.md` and acts as an index: what the concept is, how implementations are registered or selected, and a list of the implementations with one-line descriptions. Each implementation gets its own file covering its behaviour, configuration, edge cases, and extension notes. File names should match the corresponding code identifiers. Don't pre-create files for planned implementations — list them in the index instead.

Cross-reference between module files when there are meaningful dependencies between modules. If one module's behaviour depends on or extends another, note it explicitly rather than leaving it implicit.

At the start of a new session, read `dev-notes/ARCHITECTURE.md` to orient yourself. When working in a specific module, read its module file if one exists.

Documentation is maintained by the `doc-updater` agent. Spawn it in the background (do not wait for it) in these situations, passing enough context for it to act without needing the session history:

- **Starting a task**: spawn with the task description and affected modules → it marks them WIP
- **Planning a feature**: spawn with the feature description and how it fits → it adds it as planned
- **Completing a task**: spawn with a summary of what changed, which modules were affected, and any new patterns or extension points → it updates statuses and module files

# Git

## Clean working tree before starting

Before starting any new feature branch — and before any non-trivial task — run `git status`. If there are uncommitted modifications or untracked files that look like in-progress work from a prior session, **stop and ask the user how to handle them** rather than working on top of them. Carrying someone else's uncommitted state into a new feature branch risks accidentally overwriting their work, mixing it into your commits, or having to revert files mid-task and losing it. Acceptable resolutions: (a) ask the user to commit/stash/discard, (b) stash them yourself with the user's explicit confirmation, (c) work on a different branch and come back later. Do not silently proceed.

## Branches

Work happens on feature branches, never directly on `dev` or `main`.

- Branch naming: `feature/<description>` or `bugfix/<description>`
- Create a branch at the start of any non-trivial task if one doesn't exist yet
- Feature branches merge into `dev` directly (no PR required)
- Merges from `dev` into `main` always go via a PR
- Every merge into `main` must be accompanied by a semver tag (e.g. `v1.2.0`), inferred from conventional commits since the last tag:
  - `fix:` → patch bump
  - `feat:` → minor bump
  - Any breaking change (`BREAKING CHANGE` in footer or `!` suffix) → major bump

## Commits

Use conventional commit messages: `feat:`, `fix:`, `chore:`, `refactor:`, `docs:`, `test:`.

On a feature branch, commit proactively at natural stopping points — when a coherent unit of work is complete and the code is in a working state. Don't accumulate a session's worth of changes into one commit.

Before switching to a new task or context, run `git status`. If there are uncommitted changes, complete and commit them first rather than carrying dirty state across task boundaries.

## Committing only on AI-owned branches

Claude commits without asking for confirmation, but **only on AI-owned feature branches**. Never commit to `main`, `dev`, or a branch containing manual work.

A branch is **AI-owned** if it is a `feature/`, `bugfix/` or `claude/` branch and every commit on it since it left its base (`dev`, or `main` if there is no `dev`) carries a `Co-Authored-By:` trailer with `noreply@anthropic.com`. Check before the first commit of a session on that branch:

```
git log --format='%h%x09%(trailers:key=Co-Authored-By,valueonly,separator=%x2C)' dev..HEAD
```

Any commit without the Anthropic trailer means the branch has manual work. A branch with no commits since its base counts as AI-owned only if Claude created it in the current session.

If the current branch is `main`, `dev`, or not AI-owned, **branch off** first: create a new `feature/<description>` or `bugfix/<description>` from the current HEAD and commit there. Never add commits to the user's branch. Mention the new branch name to the user when you create it.

Never skip hooks (`--no-verify`).

# Handoffs

Implementation work can be handed off from a planning session to another session: a cloud session at claude.ai/code (`cloud-handoff` skill) or a separate local session (`start-claude-session` skill). Handoff plans go in `dev-notes/plans/<descriptive-name>.md`, based on `dev-notes/plans/plan-template.md`.
