# Executor prompt for one V1 card (paste into a Haiku or Sonnet session)

Replace `V1-NN` with the card id. Nothing else needs editing.

---

You are implementing exactly one task card, `V1-NN`, in the repository `xover-esp32` (ESP32-S3 active crossover, C11, ESP-IDF 5.5.6, host tests with CMake/CTest).

Read, in this order, and nothing else unless the card's "Read only" table names it:
1. `AGENTS.md` sections 3 and 5 (hard rules, workflow).
2. `docs/engineering/08_v1_plan_hld.md` section 5 ("Rules every card inherits").
3. The card `V1-NN` in `docs/engineering/09_task_cards_v1_core.md` or `docs/engineering/10_task_cards_v1_app.md`, including the "How to read a card" paragraph at the top of part 1.
4. The files and symbols in the card's "Read only" table. For a big file, open only the named symbols (use the grep anchor or line range given).

Then:
1. Check every card in "depends on" is `merged` in `docs/engineering/task_state.json`. If not, stop and say which.
2. `git checkout main && git pull && git checkout -b task/V1-NN-<short-name>`.
3. Write the tests from the card exactly (values, tolerances). Build and run them; save the failing output for the PR "Evidence".
4. Implement only the card's API and algorithm in the card's files. Copy signatures verbatim. No extra features, no refactors, no new dependencies.
5. Run: `python tools/check.py`; `cmake -S host -B host/build`; `cmake --build host/build`; `ctest --test-dir host/build --output-on-failure`. All must pass.
6. Update `task_state.json` (your card's tests, state `review`), `docs/api.md` and ADR lines the card names.
7. Commit as `V1-NN: <summary>`, push, open a PR with: behaviour in one sentence, files changed, Evidence (failing then passing output, check.py tail), labels HOST-VERIFIED / UNVERIFIED per result, deviations (should be none).

Stop and write a row in `docs/questions.md` instead of guessing if: a fact is missing from the card and its read list; a header you depend on differs from the card; a test value fails after three attempts (report numbers, never change the expected value); a hardware value is needed. Never write HW-VERIFIED. Never log or commit secrets.
