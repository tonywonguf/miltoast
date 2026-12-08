# Miltoast

## LID
- Mode: Full
- Version: 1.4.0

## Linked-Intent Development (MANDATORY)

Consult the `linked-intent-dev` skill for ALL code changes, including bug fixes. If the harness does not provide it, read `docs/lid/workflow.md`; if missing, offer to add the shipped workflow from https://raw.githubusercontent.com/jszmajda/lid/v1.4.0/plugins/linked-intent-dev/skills/update-lid/references/workflow-doc.md. Record a decline as `- Workflow doc: declined` in the LID block and preserve it.

Follow high-level design → component design → EARS requirements → ambiguity audit → failing tests → implementation. Stop for explicit user approval at each phase boundary unless the user authorizes a consolidated cadence for a named milestone. Bring ambiguity and unsettled architectural choices to the user. Before resuming implementation, check coherence across the affected design, specs, and tests; fix documentation drift first.

Docs carry current intent, written to be read cold. Record project intent in the design tree, not private agent memory. Wiki pages describe verified facts and cannot approve or override design decisions. New database behavior waits for the corresponding design and specification reviews.

### Navigation

| Artifact | Location |
| --- | --- |
| High-level design | `docs/high-level-design.md` |
| Component designs | `docs/intent/<component>/<component>-design.md` |
| EARS requirements | `docs/intent/<component>/<component>-specs.md` |
| Project decisions | `docs/decisions/` (create lazily) |
| Component decisions | `docs/intent/<component>/decisions/` (create lazily) |

Each design node owns a directory. Leaf designs own EARS requirements and carry `parent:` and `prefix:` frontmatter; deeper subsystems may have child nodes. Spec IDs are stable, path-concatenated identifiers. Requirement markers are `[x]` implemented, `[ ]` active gap, and `[D]` deferred. EARS requirement definitions live only in spec files.

Annotate behavior entry points and their direct tests with `@spec` comments citing EARS IDs. Require tests to fail for the intended reason before implementation. Verify passing tests, valid annotations, behavioral coverage, and semantic coherence before declaring implementation complete.

Cascade downstream within a component; pause before crossing component boundaries or modifying user-authored uncommitted work. Surface conflicting intent rather than repairing it silently.

Use existing installed engineering skills for research, domain modeling, tests, and review. The engine is C, orchestration and CLI are Go; use standard libraries and toolchains only. Ask before introducing a third-party dependency. External product research is limited to public capabilities and use cases; implementation internals and source code are outside scope.

## Agent skills
- Issue tracker: GitHub Issues; see docs/agents/issue-tracker.md.
- Triage labels: standard five roles; see docs/agents/triage-labels.md.
- Domain docs: single-context; see docs/agents/domain.md.

<!-- BEGIN LLM WIKI -->
## Wiki

This project has an LLM-maintained knowledge base in `wiki/`.

- `wiki/` — grounded project knowledge.
- `wiki/index.md` — page catalog.
- `wiki/log.md` — compiled changelog; update `wiki/log.d/` fragments instead.
- `wiki/gaps.md` — unknowns and missing coverage.
- `raw/notes/` — manually supplied reference material.

Before architecture, planning, or implementation work, use `wiki-research` and read relevant project and shared wiki pages. Read `.llm-wiki/config.json` for the shared wiki path. Use QMD if available; otherwise use `rg`. Check `~/wikis/master/wiki/`, `~/wikis/main/wiki/`, `../wikis/master/wiki/`, and `../wikis/main/wiki/` when present.

Ground wiki claims in source files or verified existing pages; record uncertainty in `wiki/gaps.md`. Use `[[page-name]]` backlinks. When recording new knowledge, update the relevant page, update the index if needed, and add a timestamped fragment in `wiki/log.d/`. Run `.llm-wiki/compile-log.sh .` to regenerate the changelog.

Pi owns scheduled and post-commit refreshes. The canonical runtime works in a disposable worktree and publishes only the `llm-wiki/refresh` branch. Other agents consume the same wiki context.
<!-- END LLM WIKI -->
