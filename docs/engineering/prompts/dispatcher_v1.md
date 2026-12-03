# V1 dispatcher procedure

One coordinating session (Opus) runs the V1 cards from `task_state.json` until done or until a human is needed. Start it with: "Run the V1 dispatcher in docs/engineering/prompts/dispatcher_v1.md".

## Loop
1. `git fetch origin && git checkout main && git merge --ff-only origin/main`.
2. Ready set = V1 cards with `state` `open`. A `blocked` card becomes `open` when every id in its "(waits for ...)" title is `merged`; the dispatcher flips it when it merges the last dependency.
3. For each ready card start an executor agent (Agent tool, `isolation: worktree`, run in background): `subagent_type` `v1-haiku` or `v1-sonnet` per the card's `model` field (if those agent types are not loaded in the session, use `general-purpose` with `model` set to the same value and the body of `.claude/agents/v1-<model>.md` as the prompt prefix). Prompt: the card id. Never two agents on cards whose "Create / Modify" lists overlap, except the shared append-only files (HLD section 4.2).
4. When an agent reports `DONE`:
   - `git fetch origin <branch>`; read the diff stat and check it touches only the card's files plus the shared files.
   - CI on the branch head: `curl -s https://api.github.com/repos/rageshskutty/xover-esp32/commits/<sha>/check-runs`; every run must be `completed` / `success` (wait for `in_progress`). Target-only cards need the `target-build` runs green.
   - Before merging, add one commit to the card branch: set the card `merged` in `task_state.json` and flip newly unblocked cards to `open` (merge `origin/main` into the branch first if it is behind; resolve shared files by keeping both sides). Run `python tools/check.py` and the host build plus CTest (`host/build-gcc`).
   - `main` accepts changes only through a PR with the `guardrails` check: `gh pr create --base main --head <branch>`, wait for `gh pr checks <n> --watch`, then `gh pr merge <n> --merge --delete-branch`. If `gh` is not logged in, run it with `GH_TOKEN` from `git credential fill` (approved by the maintainer 2026-12-03).
5. When an agent reports `STOPPED`, or CI fails after one fix round by a new agent on the same branch: put the question in `docs/questions.md`, set the card `blocked` with the reason in its title, and continue with the other cards.
6. Repeat until no card is `open` and no agent is running.

## Wait for the human only when
- A card is `STOPPED` on a hardware fact, a datasheet value or a safety decision (S1, S4, V3).
- A human card (H-*) is the only thing left before a ready card (for example V1-18b after H-Q14).
- `main` cannot be pushed, or CI on `main` turns red and one fix attempt failed.
Everything else continues without asking (autonomy grant 2026-12-03). Never write HW-VERIFIED, never weaken a gate.
