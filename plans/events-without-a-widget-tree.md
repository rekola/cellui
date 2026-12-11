# Events without a widget tree

Split out of `concurrent-planes-notes.md`. A separate project from concurrent
drawing; nothing in that work depends on it.

## The idea

The question: does anything need the widget tree, if the plane tree is the
scene? A plane could name a **listener** (a mailbox, a FIFO) and the dispatcher
could do the rest from the scene:

- a press or wheel on a plane is posted to that plane's listener, in the
  plane's *own* cells (the dispatcher converts at dispatch, so a widget never
  subtracts a position: `screenPosition()` has no use for a listener that is
  handed local coordinates);
- keyboard focus is a plane; its listener gets the keys;
- destroying a plane (a dialog closing) walks its subtree and posts a
  termination request, last in line after what is already queued, to every
  listener found, whoever owns it and on whichever thread. The listener's
  handle to the plane is weak: a late write or a late `publish()` does
  nothing.

This is the detached case above (a scope that wants clicks, a raytracer that
wants to be stopped) and it needs no tree of widgets: the plane tree is the one
tree, and a listener is whatever drains a FIFO, on the UI thread or its own.

What the widget tree does today, and what takes it over:

| Today (widget tree) | In the plane model |
|---|---|
| Hit target: `Plane::owner()` is a `Widget`, found by `inTree()` | The owner is a `Listener*` (any, in any thread); hit areas come out of the compositor as now |
| Focus and Tab order | A `focusable` flag per plane; the order is the plane tree's (creation order, or an explicit key); focus is one plane |
| Capture and bubble (`Phase`, `Handled`): a modal swallows everything, the root keymap takes what the focused widget declines | Capture is scene state, not code: a plane flagged `modal` (and its scrim) takes every event, a **grab** keeps a press with its plane until the release, both decided by the dispatcher. Bubbling a declined event is the hard part: see below |
| `postToRoot()` registry (Resize and similar broadcasts) | A subscription list on the root: planes (listeners) that asked for `Resize` get it |
| `deleteLater()` for widgets freed inside a nested loop | The termination request is the same idea, and a nested loop (`showModal()`) becomes a wait on the dialog's own FIFO |

**What the synchronous model gives that a FIFO does not**, and has to be
replaced on purpose:

1. **Declining.** A handler returns `Handled::no` and the event goes on to
   the parent, then the keymap. With a FIFO the dispatcher has moved on. Either
   the listener forwards the event itself (a message to the next listener:
   the parent plane's, then the application's keymap), which is fine for keys
   and wheel, or the question is answered ahead of time by a declared property
   on the plane (below).
2. **Questions that need an answer now.** The drag target says in its handler
   whether it accepts (`DragOver` returns `Handled::yes`), and the cursor shape
   depends on it; a key that is only a prefix has to know whether a command
   follows. These become properties the owner sets in advance (the kinds of
   drag a plane accepts; the pointer shape, which a plane already declares),
   and the keymap stays a dispatcher service, not a listener.
3. **Ordering across planes.** Two listeners on two threads see their events
   in order each, but not relative to each other. Only the UI thread's
   dispatcher sees the whole order, which is where it is decided (a press goes
   to one plane; focus changes are made there).
4. **Latency and reentrancy.** An event is handled a turn later and never
   inside the dispatcher's call, which removes a class of reentrancy bugs
   (`Signal`'s notes on handlers that destroy their owner) and adds the one
   that the state a listener sees may be a frame old. A press carries the
   plane-local position as it was, so a plane that has moved since is still
   answered correctly.

**Two kinds of listener make this a migration, not a rewrite.** An *inline*
listener runs on the UI thread, in the dispatcher's call, and may return
`Handled`: that is every widget today, unchanged, with the widget tree as its
bubbling path. A *FIFO* listener gets a copy of the event, answers nothing and
may be on any thread: that is the detached case. The dispatcher routes to a
`Listener` interface; `Widget` is its inline implementation. Widgets can move
to FIFOs one at a time if there is ever a reason, and the tree shrinks as they
do, but nothing forces it: the widgets that are UI-thread documents (a table,
a form) lose nothing by staying inline.

So: the widget tree is not needed for **detached** writers and listeners, and
this plan should not need it. Removing it altogether is a separate and much
larger change (every widget's event code, the keymap fallbacks, the modal
loops), with gains only where concurrency or single-threaded determinism
(testing a FIFO is easier than a call chain) pays for it, and it can be
decided after the first detached widget exists.

## Open question

- Is `Listener` one interface with inline and FIFO implementations, or are
  the two kept apart (a FIFO listener only ever gets copies)? What does a
  termination request carry, and may a listener refuse it for a while (a
  raytracer finishing a scanline), or is it a request the plane's destruction
  does not wait for?
