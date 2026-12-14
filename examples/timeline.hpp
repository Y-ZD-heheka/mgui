// Timeline runner for scripted visual regression (driven by examples/demo.cpp
// with --timeline=<path> [--fixed-dt=<sec>]).
//
// DSL — one step per line; blank lines and lines starting with '#' are
// ignored. Coordinates are absolute client pixels.
//
//   t=<sec>                        Advance the virtual clock by t seconds
//                                  (delta; the runner's virtual clock starts
//                                  at 0). With --fixed-dt the wait is
//                                  tick-exact against
//                                  Application::ui_update_count(); without
//                                  it the runner sleeps wall-clock time and
//                                  animation phases are NOT reproducible.
//   input=click|x,y                Move + left-down + left-up at (x,y).
//   input=move|x,y                 Mouse move to (x,y).
//   input=key|K[|mods]             Key K (name, case-insensitive: escape,
//                                  enter, tab, space, arrows, ..., a/v/c/x/z/
//                                  y, f1..f12 as in the Key enum). Optional
//                                  third '|'-separated field: '+'-joined
//                                  modifiers ctrl/control, shift, alt (e.g.
//                                  input=key|a|ctrl). The event is a
//                                  Kind::Key down+up pair carrying the mods
//                                  in KeyEvent::mods — bare a/v/c/x/z/y do
//                                  NOT insert text; use input=text for that.
//   input=text|<chars>             Inject one Kind::Char event per UTF-8
//                                  codepoint of <chars> — the text-insertion
//                                  path (what WM_CHAR drives), the only way
//                                  to type into a focused TextBox. <chars> is
//                                  the literal rest of the line. Characters
//                                  are only consumed by the focused widget;
//                                  pair with a pixel check (capture +
//                                  check=diff) when the timeline must prove
//                                  the text arrived.
//   input=scroll|dy                Wheel scroll dy at the last mouse position
//                                  (positive = scroll up, same sign as
//                                  MouseEvent::scroll_delta).
//   capture=<name>                 Grab the current frame pixels on the
//                                  render thread (before swap, same
//                                  read_pixels_rgba path as screenshots) and
//                                  store them under <name>. The grab first
//                                  waits for the UI to go quiescent (no frame
//                                  publications for a few ticks) and drains
//                                  the render backlog, then forces exactly
//                                  one rebuild.
//   sync=blink                     Wait for the next frame publication —
//                                  used to phase-align captures with the
//                                  TextBox caret blink (each toggle
//                                  invalidates and publishes a frame). Only
//                                  meaningful while a caret-blinking TextBox
//                                  is focused; place it immediately before a
//                                  capture.
//   check=diff|A|B|min=<pct>       PASS when captures A and B differ on at
//                                  least min percent of pixels. A pixel
//                                  counts as changed when any RGB channel
//                                  differs by >= 5/255.
//   check=converged|A|B|max=<pct>  PASS when the difference between capture
//                                  A and baseline B has fallen back within
//                                  max percent (animation settled / state
//                                  restored).
//   check=order|scrim|panel        Draw-order pixel evidence for the demo
//                                  modal dialog, using the two most recent
//                                  captures (latest = current, previous =
//                                  baseline): every pixel outside the
//                                  centered dialog panel must equal the
//                                  baseline darkened by the uniform scrim
//                                  blend (scrim over the whole frame), and
//                                  every panel-local sample point must stay
//                                  at panel-surface brightness (panel drawn
//                                  over the scrim, not darkened by it).
//   check=focus|outside_dialog     The demo-provided focus snapshot (computed
//                                  on the UI thread each rebuilt frame) must
//                                  not be the dialog or a dialog descendant.
//
// Every passing step prints one "PASS [i/N] <line>" row. The first failing
// check prints "FAIL ...", writes the failing frame PNG plus a diff mask
// (changed pixels in white) into <fail_dir> (default "build/visual_fail",
// relative to the process CWD) and run_timeline() returns 1. Parse errors,
// timeouts and missing captures return 2. Timeouts cover every wait for
// UI-loop progress (cfg.wait_timeout, default 60 s): a stalled or exited UI
// loop fails the run with a diagnostic instead of hanging forever. On every exit path the application
// is NOT stopped by the runner itself — the caller stops it (demo.cpp does,
// right after run_timeline returns, from the same thread).
#pragma once

#include <chrono>
#include <functional>
#include <string>

namespace mgui {

class Application;

namespace demo_timeline {

struct TimelineConfig {
    // Virtual clock step in seconds; > 0 makes t= steps tick-exact against
    // Application::ui_update_count(). 0 = wall-clock waits (not
    // reproducible). Wire from --fixed-dt.
    float fixed_dt = 0.0f;

    // Demo-provided focus snapshot, called on the runner thread. The demo
    // computes it on the UI thread (each rebuilt frame) and stores it in an
    // atomic: 0 = no focus, 1 = focus outside the dialog, 2 = focus inside
    // the dialog subtree. Empty disables check=focus (it fails with a clear
    // message).
    std::function<int()> focus_state;

    // The demo dialog's centered panel size (Dialog::set_panel_size in
    // demo.cpp); check=order uses it to locate the panel rect in the client
    // area.
    float dialog_panel_w = 440.0f;
    float dialog_panel_h = 210.0f;

    // Failure-artifact directory (created on demand, relative to CWD).
    std::string fail_dir = "build/visual_fail";

    // Bound on any wait for UI-loop progress (tick waits and t= waits):
    // if the UI loop stalls or exits mid-timeline the runner must fail with
    // a diagnostic instead of hanging forever. Default 60 s.
    std::chrono::seconds wait_timeout = std::chrono::seconds(60);
};

// Parses and runs the timeline script at <path>. Blocks until the timeline
// finishes. Returns 0 (all steps passed), 1 (a check failed; artifacts
// written to cfg.fail_dir) or 2 (parse error / timeout / missing capture).
int run_timeline(Application& app, const std::string& path,
                 const TimelineConfig& cfg);

} // namespace demo_timeline
} // namespace mgui