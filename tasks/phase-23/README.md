# Phase 23 — the library's bump brings its own line

Written on 27 December.

**What was asked.** Thomas, 27 December, of what the reviews had found and left: *"I'd
like to modify the existing pile and inklude everything you've found and let it run
through the night....also in the other repos if we have any there..."*.

**What had been found.** On 23 December the repeater firmware's weekly bump was merged
green and could not be released: a release needs a line waiting in
`release-notes/unreleased/`, and the bump's pull request, made by a workflow, brings
none. Thomas: *"that seems like a bug in the pipeline to not generate a releasenote from
upstream builds?"* It was mended there (its pile 3.19, task 01). The weekly bump of the
agent library here has the same shape, and was left as a follow-up.

**Chosen by me, his to change before the run:** one sentence and no list of the
library's changes; and, riding along, phase 13's follow-up that the notes' pull request
says no check runs where one does.

## Order and dependencies

| # | Task | Depends on | What it leaves behind |
|---|---|---|---|
| 01 | [the-librarys-bump-brings-its-own-line](01-the-librarys-bump-brings-its-own-line.md) | — | a bump of the agent library that can be released as it is merged |

```powershell
.\tasks\run-all.ps1 -Phase '23'
```

## Before the run (Thomas)

- Nothing. No pull request of a release is open (read on 24 December).

## Models

`claude-opus-5-6`.

## Afterwards (Thomas)

- Nothing for a unit. The next weekly bump is the proof.

## Follow-ups

`FOLLOWUPS.md`.
