---
name: code-review
description: The pre-commit code review for Melaphyre. Run it over the full diff (tracked and untracked files) before every commit; fix every real finding, then commit and push. Use when asked to review, before committing, or before merging a branch.
---

# Pre-commit review

The user's rule: **review every change before it is committed** — style, production quality and
tests. A change is ready only when this procedure finds nothing left to fix.

## 1. Collect the whole change

```sh
git status --short
git diff main --stat                 # on a feature branch; plain `git diff` on main
git diff main -- <path>              # tracked files
git ls-files --others --exclude-standard   # new files: read each one completely
```

Read every changed and new file in full, not only the hunks: most bugs live in the context.

## 2. Check, in this order

1. **Correctness.** Edge cases: empty scene, invalid entity, missing asset, zero or negative
   scale, NaN, zero-size viewport. Lifetimes: EnTT views while creating or destroying entities,
   `Entity` handles after destruction, references into vectors that may reallocate (for example a
   `FieldBuilder` kept across `Field()` calls). Error paths return errors, never assert on input.
   Threads: what crosses threads, and what guards it.
2. **Robustness.** Malformed files, script errors and bad RPC input produce errors that name the
   entity, component and field; nothing crashes; loading never half-modifies existing state.
3. **Tests.** Every new behaviour has a test; every fix has a regression test; tests are
   deterministic (no sleeps, no wall-clock timing, no dependence on random values or order).
   Run `python Scripts/test.py` (and `--config Release` for anything touching asserts or
   optimization-sensitive code).
4. **Style.** `python Scripts/format.py --check`, plus the conventions clang-format cannot see
   (AGENTS.md "Code style"): naming (`m_`, `s_`, PascalCase/camelCase), class layout, include order
   and case-exact paths, `Ref`/`Scope` ownership, no `using namespace` in headers, comments that
   explain *why*.
5. **Architecture.** Module boundaries (lower modules never include higher ones), OS code only in
   `src/Platform/`, reflection instead of per-component code, no new global state without reason.
6. **Portability.** Would it compile with GCC 13 / Clang 17 on Linux and macOS? Case-exact
   includes, no MSVC-only constructs, POSIX implementations for every platform function,
   `std::filesystem` for paths, UTF-8 strings.
7. **Docs and skills.** `Docs/Architecture.md`, `Docs/Roadmap.md`, `AGENTS.md` (gotchas) and
   `.claude/skills/*` updated when behaviour or workflow changed. Vendored edits recorded in
   `Melaphyre/vendor/README.md`.

## 3. Record and fix

Write findings as `file:line — problem — fix`. Fix each one (or explain precisely why it is not a
problem), rebuild, re-run the tests, and review the fixes themselves.

## 4. Commit and push

```sh
git add -A
git commit      # "Module: Imperative summary", body = what/why + test summary + required trailer
```

Feature branches stay local. Merging a reviewed feature branch:
`git switch main && git merge --no-ff feature/<topic>`, run `python Scripts/test.py` on `main`, then
push `main` to both remotes: `git push origin main` (GitHub) and `git push local main` (the bare
backup in `Remote/`).
