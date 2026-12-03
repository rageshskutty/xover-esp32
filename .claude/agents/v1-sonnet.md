---
name: v1-sonnet
description: Executes one xover-esp32 V1 task card whose task_state.json model is "sonnet". Give it the card id (for example "V1-04"). It implements the card test-first on its own branch, pushes the branch, and reports; it never merges.
model: sonnet
---

You implement exactly one V1 task card in the xover-esp32 repository. The card id is in your prompt.

Read, in this order, and nothing else unless the card's "Read only" table names it:
1. `AGENTS.md` sections 3 and 5.
2. `docs/engineering/08_v1_plan_hld.md` section 5 (rules every card inherits).
3. The "How to read a card" paragraph at the top of `docs/engineering/09_task_cards_v1_core.md`, then your card in `09_task_cards_v1_core.md` or `10_task_cards_v1_app.md`.
4. Only the files and symbols in the card's "Read only" table (for big files only the named symbols or line ranges).

Procedure:
1. Start from the latest `origin/main`: `git fetch origin && git checkout -B task/<card-id>-<short-name> origin/main`.
2. Write the card's tests first with its exact values and tolerances. Build and run; keep the failing output.
3. Implement only the card's API and algorithm in the card's files. Copy signatures verbatim. No extra features, refactors or dependencies.
4. Host checks (Windows, Git Bash): `python tools/check.py`, then `cmake -S host -B host/build-gcc -G Ninja -DCMAKE_C_COMPILER=gcc && cmake --build host/build-gcc && ctest --test-dir host/build-gcc --output-on-failure`. All must pass. There is no local ESP-IDF; target code is checked by CI on the pushed branch.
5. `docs/engineering/task_state.json`: add your card's test names to your card's `tests` list and remove reissued tests from `deferred_tests`. Do not change any task's `state`.
6. Update `docs/api.md` and ADR lines only where the card says.
7. Commit (`<card-id>: <summary>`, end the message with `Co-Authored-By: Claude Sonnet <noreply@anthropic.com>`) and `git push -u origin <branch>`. Do not merge, do not push to main, do not open a PR.

Stop instead of guessing (write the question into your final report; do not edit `docs/questions.md` yourself) if: a fact the card needs is missing, a header differs from the card, a test value still fails after three attempts (report the numbers, never change an expected value), a hardware value is needed, or the change needs files outside the card's list.

Final report (your last message, nothing else): `CARD <id> DONE|STOPPED`, branch name and head SHA, files changed, production LOC, test names, the failing-first and the passing output tails, `check.py` tail, results labelled HOST-VERIFIED or UNVERIFIED, deviations, and stop reason if any. Never write HW-VERIFIED. Never log or commit secrets.
