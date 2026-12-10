# Memory

Memory is the living state of the project. It is not a second specification and not a
place to paste code. Keep it short, current and honest.

## Files

| File | Use |
|------|-----|
| `status.md` | Current phase, verified state, blockers, next actions |
| `backlog.md` | Task IDs, owner, status, dependencies, acceptance check |
| `questions.md` | Open decisions, owner, impact and next step |
| `porting-log.md` | C# module -> C++ progress, session by session |
| `glossary.md` | Terms used by the format and the agents |
| `gotchas.md` | Traps that already caused bugs or near misses |
| `handoffs/TEMPLATE.md` | Handoff file format |
| `handoffs/YYYY-MM-DD-*.md` | Dated session handoffs worth keeping |

Durable decisions belong in [`../decisions/`](../decisions/), not here. Architecture
reference belongs in [`../architecture/`](../architecture/).

## Update rules

* Update memory in the same session as the change.
* Prefer replacing stale text over appending a correction at the end.
* Record what actually happened, including a rejected option when it matters.
* Every open question needs an owner and a next step; every backlog item needs an
  acceptance check.
* Do not copy long logs or generated output. Link to the command or the file.
* If two memory files disagree, `status.md` wins for current state; fix the other one.
