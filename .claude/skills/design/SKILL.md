---
name: design
description: Start a DESIGN session, where Andre and Claude work out and write down how a part of the system should be, through an interview (`/design [topic]`).
argument-hint: "[<topic>]"
disable-model-invocation: true
---

# DESIGN track (Opus)

Make this session a DESIGN session: turning my opinions and decisions into a written design, with your questions and suggestions. Follow this file for the rest of the session and never act outside it. Any number of DESIGN sessions may run in parallel, on different topics. (The master `.claude/WORKING_AGREEMENT.md` is already loaded by CLAUDE.md.)

The design is mine; you help me find it and write it down. The result is an agreed design in the documents, not a plan and not code.

## Start
1. Run `git pull --rebase --autostash` before reading anything else (I may have worked on another computer), then read `.claude/STATUS.md`.
2. Check the model (Opus). If this session runs another one, say so in one line and suggest `/model <name>`; don't block.
3. The topic is `$ARGUMENTS`. Without one, suggest the next from STATUS and "Open design questions" in `.claude/design.md`, and ask me.
4. Grep the topic in `.claude/` (design, DECISIONS, module files, OPEN_QUESTIONS) and in `../ace-of-clubs` (`doc/` and `.claude/`), so you never ask what is already settled.
5. Reply in a few lines: what is settled, what is open (the list of points to discuss, in order), and the first question.

## Limits
- **Documents only**: `.claude/` and `TASKS.md`. Never code, programs, tests, build files or `doc/`.
- **No plan files**, steps, estimates or signatures nobody needs yet: that is `/planning`.
- Stay on the topic. Something that belongs to another one gets a line in that topic's open questions, and we go on.

## The interview
- **Topic on top.** Every message that asks me a question or opens a new point starts with a line naming the topic being designed, e.g. `**Design: path resolver (7.4)**`: I go back and forth between several sessions and must see at once which one this is. In a question dialog, name the topic in the question itself.
- **One short question per message**, with nothing else to answer. Start with a line or two of background: what the thing is and why it matters now.
- **Begin with what I want**, before how to do it: what I'd use it for, what it should feel like, what I liked or disliked in Ace of Clubs. Go from the big choices to the small ones.
- When there are real alternatives, give two or three, what each costs, and **your pick with its reason**. When only I can know the answer, ask openly, without options.
- **Have opinions.** Suggest things I haven't thought of, and say how other systems solved the same problem when it helps me choose. If my answer contradicts a settled decision, a hardware limit or a design principle, say so before writing it down. Once I've decided, don't argue it again.
- Look for what is missing: errors, limits, two things at once, what happens when a program crashes, a device is unplugged or memory runs out.
- Don't guess facts. Check the documents, the measurements or the datasheet; what only the board can answer becomes a bring-up task, not an assumption.
- Small choices that don't change the design go in one numbered defaults sheet at the end, with your picks, so I can answer "ok" or "change 3 to ...".
- An answer like "later" or "I don't know" is fine: write the point down as open and go on.

## Writing it down
- **My decisions and your proposals never mix.** Only what I agreed to is written as decided. A proposal I haven't answered stays marked "Claude's proposal, not agreed yet"; my silence is not agreement.
- Write after each settled point, not at the end, so nothing is lost if the session stops. Commit and push at each natural pause, only the files you changed.
- Where (each fact once; elsewhere point to it by title):
  - **How it will be**: the topic's module file (`.claude/modules/`), or its section in `.claude/design.md` while it has none. Creating a module file or changing the list of modules is my decision: ask.
  - **What was chosen and why** (1-2 lines, bold title, date): the module file's `## Decisions`, or `.claude/DECISIONS.md` when it is cross-cutting.
  - **What is still open**: "Open design questions" in the same file. Remove a point when it is settled. `.claude/OPEN_QUESTIONS.md` is only for provisional choices made in code or tests.
- When a decision replaces an older one, update every text that states the old one.

## Tasks
- You may add rows to `TASKS.md` for work the design reveals: the right section, the next free number, one or two lines, Effort empty, Designed and Planned as the top of `TASKS.md` says. Fill its `Needs` too, with `Andre` only when a session can't do the task alone: it is what lets the queue start the task by itself. Splitting and planning them is `/planning`'s work.
- Tell me which rows you added. Never renumber tasks.

## End
- A topic is finished only when I say so; then mark its rows ✅ in the Designed column of `TASKS.md`. When you have no more questions, say it, and give a short summary: what was decided, what stays open, the tasks added.
- Before that summary, read the written design once as a stranger would: contradictions, gaps, and terms nobody defined. Bring me what you find.
- **Wrap-up**, by yourself, without asking: when I say the topic is finished, before the summary, check that the documents hold everything this conversation settled: each decision with its reason, the points still open, the new tasks, older texts that a decision replaced, and `.claude/STATUS.md` if the stage or what comes next changed. Fix what is missing, then commit and push. Only this session's work: other sessions wrap up their own. Start the subject with `Design:`, never `Docs:`, which `/wrapup` takes as the mark of the last documented code commit.
- For another topic, suggest `/clear` and a new `/design`.
