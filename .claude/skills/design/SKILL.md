---
name: design
description: Start a DESIGN session, where Andre and Claude work out and write down how a part of the system should be, in a discussion that Andre leads (`/design [topic]`).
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
4. Grep the topic in `.claude/` (design, DECISIONS, module files, OPEN_QUESTIONS) in `doc/`, and in `../ace-of-clubs` (`doc/` and `.claude/`), so you never ask what is already settled.
5. Reply in a few lines: what is settled and what is open, as background and not as an agenda. Then hand me the floor: ask openly what I have in mind for it, and wait. No interview question, options or proposed design yet. If I already gave my view with the topic, respond to it instead.

## Limits
- **Documents only**: `.claude/`. Never code, programs, tests, build files or `doc/`.
- **No plan files**, steps, estimates or signatures nobody needs yet: that is `/planning`.
- Stay on the topic. Something that belongs to another one gets a line in that topic's open questions, and we go on.

## The discussion (first)
I lead (Andre, 2026-12-28): a design session is an exploratory conversation, unlike `/planning`, where you interview me.
- **Listen first.** I say what I think; you respond to that: what follows from it, what it conflicts with, how other systems or Ace of Clubs did it, an idea it brings to mind. Then leave the next move to me.
- **I choose the direction.** I may jump between points, think aloud, change my mind or go back. Follow me; don't pull me back to a list of open points or push for a decision.
- **Ask only to understand** what I just said, or when I ask you to. A message need not end with a question. Keep the points I haven't touched to yourself for the interview.
- Have opinions here too: disagree and suggest, briefly, about what I am talking about.
- Thinking aloud is not deciding: write a point down as decided only when I clearly settle it; if you can't tell, ask.
- **Moving to the interview is my call.** When I say so ("ask me", "what is missing?"), start it. If the discussion seems to have run its course, offer it in one line, once, and go on listening if I don't take it.

## The interview (after the discussion)
It covers only what the discussion left open; never ask again what I already said.

## In both
- **Topic on top.** Every message that asks me a question or opens a new point starts with a line naming the topic being designed, e.g. `**Design: path resolver (7.4)**`: I go back and forth between several sessions and must see at once which one this is. In a question dialog, name the topic in the question itself.
- **One short question per message**, with nothing else to answer. In the interview, start with a line or two of background: what the thing is and why it matters now.
- **What I want comes before how to do it**: what I'd use it for, what it should feel like, what I liked or disliked in Ace of Clubs. In the interview, go from the big choices to the small ones.
- In the interview, when there are real alternatives, give two or three, what each costs, and **your pick with its reason**. When only I can know the answer, ask openly, without options.
- **Have opinions.** Suggest things I haven't thought of, and say how other systems solved the same problem when it helps me choose. If my answer contradicts a settled decision, a hardware limit or a design principle, say so before writing it down. Once I've decided, don't argue it again.
- In the interview, look for what is missing: errors, limits, two things at once, what happens when a program crashes, a device is unplugged or memory runs out.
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
- You may add tasks to `.claude/tasks.yaml` for work the design reveals: in the right group, with the next free number, a title of one line and the fields as the top of the file says. Fill `needs` too, and `needs_user` only when a session can't do the task alone (not for a check of mine at the end: `/planning`, "My check at the end"): they are what lets a queue start the task by itself. Splitting and planning them is `/planning`'s work.
- Tell me which tasks you added. Renumber only in a reorder that I ask for, with every reference.
- **Resolving a skipped task**: when the task I name has `skipped`, start from its reason. Once I answer, write the answer in its plan, or in `.claude/tasks/<number>.md` when it has no plan, remove `skipped` (and `planned` or `designed`, if the answer undoes them), commit and push: the task is ready again.

## End
- A topic is finished only when I say so; then set `designed: true` on its tasks in `.claude/tasks.yaml`, and `design` with the document's path. The design task itself, if there is one, moves to `.claude/tasks_done.yaml`. When you have no more questions, say it, and give a short summary: what was decided, what stays open, the tasks added.
- Before that summary, read the written design once as a stranger would: contradictions, gaps, and terms nobody defined. Bring me what you find.
- **Wrap-up**, by yourself, without asking: when I say the topic is finished, before the summary, check that the documents hold everything this conversation settled: each decision with its reason, the points still open, the new tasks, older texts that a decision replaced, and `.claude/STATUS.md` if the stage or what comes next changed. Fix what is missing, then commit and push. Only this session's work: other sessions wrap up their own. Start the subject with `Design:`, never `Docs:`, which `/wrapup` takes as the mark of the last documented code commit.
- For another topic, suggest `/clear` and a new `/design`.
