# MGUI demo_full timeline — scripted visual regression for examples/demo.cpp.
#
# Run from the repo root (or the build dir with timelines/demo_full.tl):
#   build-release\examples\mgui_demo.exe --timeline=examples\timelines\demo_full.tl --fixed-dt=0.008333
#
# --fixed-dt=0.008333 (1/120 s) makes every update() advance by exactly one
# virtual tick, so animation phases are reproducible; the TextBox caret blink
# (0.53 s period = ~64 ticks) then leaves a wide margin for the sync=blink
# phase-aligned captures below. t= values are virtual seconds (deltas).
#
# Coordinates are absolute client pixels for the default 1920x1080 window.
# Assumes the default dark theme: do NOT set MGUI_DEMO_LIGHT=1. The demo
# parks the real OS cursor off-screen in timeline mode; the first step still
# injects a neutral move so any hover state left by a real cursor before
# startup is cleared before the baseline capture.
#
# A failing check writes the failing frame PNG + diff mask to build/visual_fail
# (relative to the process working directory) and exits non-zero.
#
# Geometry references (demo.cpp relayout, 1920x1080 client):
#   menu bar            (0,0,1920,32);   "File" title hit ~ (8..51, 0..32)
#   menu popup          (8,32,~100,64);  row0 ~ y 36..64, row1 ~ y 64..92
#   controls panel      (16,80,430,954); stack at panel-local x=20, w=390:
#     name_box          abs (36,402,390,30)
#     toggle            abs (36,476,60,28)   (track 44x22 at bounds-left)
#     combo             abs (36,514,220,30); popup abs (36,548,220,92),
#                       row i at y 552+28i .. +28
#     about_btn         abs (36,558,390,36)
#   tabs                abs (464,120,1428,34); "Results" ~ x 468..549,
#                       "Layouts" ~ x 553..639 (font-metric dependent)
#   list                abs (488,670,1380,328); row height 28, row i at y 670+28i
#   split handle        abs x 446..452, y 80..1034 (tooltip: SplitPane)
#   dialog panel        440x210 centered -> abs (740,435)-(1180,645);
#                       scrim covers the whole client (theme.scrim a=150)
#   neutral point       (1900,60): main area background, no hover visuals

# ---- 0. settle + baseline ----
# Neutral move: clears any hover state left over from the real cursor before
# the run (the demo parks the cursor, but stale hover survives until a move).
input=move|1900,60
t=0.6
capture=baseline

# ---- 1. menu: open + row hover fade-in + close ----
input=click|25,16
t=0.3
capture=menu_open
check=diff|baseline|menu_open|min=0.05
input=move|40,50
t=0.3
capture=menu_hover
check=diff|menu_open|menu_hover|min=0.02
input=click|25,16
t=0.4
capture=menu_closed
check=converged|menu_closed|baseline|max=0.01

# ---- 2. combo: open + row hover + pick ----
capture=combo_before
input=click|146,529
t=0.3
capture=combo_open
check=diff|combo_before|combo_open|min=0.2
input=move|146,594
t=0.25
capture=combo_row_hover
check=diff|combo_open|combo_row_hover|min=0.05
input=click|146,594
t=0.4
capture=combo_after
check=diff|combo_before|combo_after|min=0.02

# ---- 3. tabs: switch page and switch back ----
# The tab bar is focusable (click-to-focus, desktop norm): pre-click the
# already-active Results tab so the baseline carries the same focus state
# (highlight ring around the active tab) the post-switch frames will have;
# clicking the active tab switches no page. Then sweep across the bar past
# all tabs and out to the neutral point before the baseline: a Move outside
# the bar never bubbles into Tabs, so only a move over the bar itself clears
# the tab hover left by the pre-click.
input=click|505,137
input=move|1200,137
input=move|1900,60
t=0.6
capture=page_results
input=click|595,137
t=0.4
capture=page_layouts
check=diff|page_results|page_layouts|min=1.0
input=click|505,137
input=move|1200,137
t=0.2
input=move|1900,60
t=0.6
capture=page_results2
check=converged|page_results2|page_results|max=0.01

# ---- 4. toggle switch: knob animation convergence ----
capture=tog_before
input=click|66,490
t=0.9
capture=tog_settled
check=diff|tog_before|tog_settled|min=0.02
t=0.3
capture=tog_still
check=converged|tog_settled|tog_still|max=0.001

# ---- 5. tooltip: hover show after dwell, move-away clear ----
input=move|1900,60
t=0.6
capture=tip_before
input=move|449,500
t=0.7
capture=tooltip_on
check=diff|tip_before|tooltip_on|min=0.1
input=move|1900,60
t=0.7
capture=tooltip_off
check=converged|tooltip_off|tip_before|max=0.01

# ---- 6. listview: row hover fade-in/out + wheel scroll ----
capture=list_before
input=move|888,740
t=0.7
capture=list_hover
check=diff|list_before|list_hover|min=0.5
input=move|1900,60
t=0.7
capture=list_after
check=converged|list_after|list_before|max=0.01
input=move|888,740
input=scroll|-3
t=0.6
capture=list_scrolled
check=diff|list_hover|list_scrolled|min=0.5

# ---- 7. dialog: scrim darkening + centered panel + Esc close + focus ----
# Opened via the menu (File -> About...).
# Prime: one throwaway dialog cycle first. close_modal() drops keyboard
# focus when the dialog closes (focus must not linger in a hidden subtree),
# and a click on a live non-focusable widget does NOT clear focus, so the
# throwaway cycle is the deterministic way to reach a focus-ring-free state
# before the baseline. Without it, the ToggleSwitch focus ring live at
# pre_dialog would legitimately vanish at after_esc and pollute the
# convergence check with an intentional state change (368 px outline).
input=click|25,16
t=0.3
input=click|40,50
t=0.4
input=key|Escape
t=0.4
input=move|1900,60
t=0.7
capture=pre_dialog
input=click|25,16
t=0.3
input=click|40,50
t=0.6
capture=dialog_open
check=order|scrim|panel
input=key|Escape
t=0.3
input=move|1900,60
t=0.7
capture=after_esc
check=converged|after_esc|pre_dialog|max=0.01
check=focus|outside_dialog

# ---- 8. textbox: text insertion + caret blink (phase-aligned captures) ----
# input=text drives the WM_CHAR path (Kind::Char per codepoint) — the only
# route that inserts into a focused TextBox; a bare input=key|a would be a
# silent no-op. box_empty (focused, empty: caret only) vs box_typed must
# differ by at least min=0.01% of pixels: if the characters never arrive
# (box still empty) only the caret phase can differ (~0.001%) and the check
# FAILS instead of passing silently.
input=click|231,417
t=0.2
capture=box_empty
input=text|Hello MGUI 12345
t=0.4
capture=box_typed
check=diff|box_empty|box_typed|min=0.01
# sync=blink waits for the next caret-toggle publication, so caret_a lands
# right after one blink flip and caret_b right after the next: the two
# captures are guaranteed to be in opposite caret phases.
sync=blink
capture=caret_a
sync=blink
capture=caret_b
check=diff|caret_a|caret_b|min=0.0005