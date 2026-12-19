# Interruptible motion and moving controls

Decide what a second tap should do before choosing an animation. A user might reverse a transition, operate a visible control early, or dismiss the view—each can require different hit regions even when they share a single spring.

## Keep motion continuous

Use [`SnapshotTransition`](api/core.md#5-physics-animators-snapshot-transitions--state-store) for a slide, fade, or scale between two fixed images; calling `Start()` again restarts the animation. For a reversible path, keep a `mcui::core::SpringState` in the host for the lifetime of the motion, including any closing animation.

- Process events in time order. Advance the spring to the input timestamp, then call `SetTarget()` on the same state to retain position and velocity (`SnapTo()` clears velocity). Advance only the remaining time before drawing. A moving spring may keep travelling briefly in its old direction after reversal.
- Derive shape, shadow, and hit geometry from the same sample. For a shape that bends with speed, using the new target alone to pick the leading edge can visibly flip the bend—blend the bend through zero velocity, and clamp opacity separately from geometric overshoot.
- Keep drawing free of time updates. A snapshot capture and a second replay of the same state should leave the next frame unchanged.

## Decide who owns a press

Hit-test the last displayed pose in front-to-back order. For overlapping panels, keep the chosen panel and control identity through release. A bounding box is only a first pass.

For example, a panel that opens horizontally can describe each vertical slice by its top and height. Reuse the drawing function for those edges when mapping a touch back to content. For a point at pixel center `(x, y)`, reject empty spans and test each axis before evaluating the next:

```text
reject if width <= 0
u = (x - left) / width
reject if u < 0 or u >= 1 or height(u) <= 0
v = (y - top(u)) / height(u)
reject if v < 0 or v >= 1
```

Exclude clipped corners, then map the accepted fractions to the fully open panel's local coordinates before testing its controls. For a tap, keep the mapping from press time and measure finger displacement in screen pixels—a button moving under a still finger must not steal the release. Cancel on drag, lost capture, or removal of the pressed control. On host cancellation, clear the press and reset any associated `GestureRecognizer`.

## Separate previews from live work

If a placeholder receives a press, consume the matching release even if real buttons appear in the meantime. For an interactive [snapshot](rendering-tricks.md#2-snapshot-page-transitions), refresh or discard it when an accepted action changes the displayed state.

Consider starting an expensive peripheral when the view settles or when an early tap needs it, whichever comes first. Route both through one idempotent start. On dismissal, stop only a session that started, ignore late results from an older session, and keep its buffers alive until their last reader releases them. See [sharing large buffers](performance-and-caching.md#sharing-large-buffers-across-phases).

## Replay the interruptions

Drive the host with a fixed clock and count device calls using a fake peripheral. Sample times below assume a panel is still opening at 150 ms; adapt them to the actual motion.

| Input sequence | What to check |
| --- | --- |
| Open at 0 ms, close at 150 ms, reopen at 190 ms, settle | Position and velocity are continuous at both retargets. With deferred startup, only the final opening starts the device. |
| Press a placeholder, wait for the button, release | No action. A fresh tap on the button works. |
| Press a visible moving switch, hold still as the panel moves, release within the tap interval | Only the pressed switch toggles, once. Repeat with cancellation and expect no toggle. |
| Show a notification above a moving panel, then remove it | Check both the overlap and the newly exposed area against a full redraw. |

Compare [incremental and full frames](simulator-and-hil-testing.md#3-verify-application-frames) at the interruptions and at rest—pixel parity alone cannot detect a duplicate hardware command. See the [Tab5 input replay](https://github.com/m5stack/M5Tab5-UserDemo/blob/5bff566f0166032a9c1c5a23644a7ae075028091/tests/views/panels/interrupt.cpp) for an example with two moving GPIO panels.
