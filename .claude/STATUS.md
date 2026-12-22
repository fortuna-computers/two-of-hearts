# Status

Short on purpose: it is read at the start of every session. Add only what the next session needs.

## Where we are
- 2026-12-22: project started. Only the workflow is in place (carried over from Ace of Clubs); no code yet.

- Settled so far: VGA from the P4's pins with a 12-bit palette (`modules/kernel/video.md`), a new kernel in layers (`design.md` "Architecture").

- Hardware design finished 2026-12-22 (`design.md`, `pinout.md`). Nothing built or tested.

## Next
- Design first (Andre, 2026-12-22): discuss and document, in this order: hardware, kernel, window manager, applications. Andre says when a stage is finished; don't start the next one before. No task planning yet, bring-up included. **Now: the kernel** (`design.md` "Open design questions", 3): the big questions are decided, including the 14 additions POSIX needed (`modules/kernel/posix.md`). Left: small details ("To define" in both files) and what only the board can answer ("To test").
