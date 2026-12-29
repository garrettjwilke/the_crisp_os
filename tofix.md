# App-wide performance audit & fix plan

This follows the Files app optimizations (`crisp-files` BSS 368 KB -> 15 KB,
single-read prefs, index sort, lazy table build, SCSI cache 64 KB, 68020
launch dispatch).

## How to measure

A launch pays for: `text + data` read from disk, `bss` zeroed, `stack` poisoned,
relocations processed, and startup syscalls/file opens. Idle/running cost comes
from event-loop timeouts, timers, and per-event helper work.

Add `scripts/app-audit.py` (`make audit`) to parse all built CRX1 binaries and
rank:
- `text+data`, `bss`, `relocs`, `stack`, and `cold work = text+data+bss+stack+reloc*4`
- optionally biggest BSS symbols from unstripped debug ELFs
- flags for large BSS / large images / high relocation counts

Baseline (68000 release, before the app-wide fixes):

| App | text+data | bss | relocs |
|---|---:|---:|---:|
| crisp-browser | 177 KB | 440 KB | 5352 |
| tcc | 250 KB | 87 KB | 7971 |
| crisp-book | 104 KB | 61 KB | 3133 |
| crisp-settings | 101 KB | 24 KB | 3583 |
| crisp-desktop | 79 KB | 39 KB | 3040 |
| make | 17 KB | 82 KB | 297 |
| crisp-ota | 18 KB | 42 KB | 438 |
| crisp-files | 62 KB | 15 KB | 1975 |

Median BSS across 68 binaries is ~2 KB, so big losses are in heavy apps plus
fixed libcrisp overhead that affects most GUI apps.

## Phase 1 — shared wins (every app)

- [x] **Kernel loader: skip release stack poison.** `proc_spawn` fills the
  whole stack with `0xA5` every launch (`src/kernel/proc/proc.c`). Keep it only
  under `CRISP_DEBUG`; release keeps the canary. Saves 8-64 KB write per launch.
- [x] **Kernel loader: larger relocation batches.** 64 -> 256 entries
  (1 KB buffer), fewer `vfs_read` calls on reloc-heavy apps.
- [x] **SCSI block cache: serve multi-sector reads.** `blk_read` only used the
  64 KB cache for `count == 1`; app binaries are read in 32-sector coalesced
  runs and bypassed it. Make reads up to 32 sectors cache-aware (hit copy,
  coalesce misses into one READ(10), populate cache). Repeated launches/reads
  hit RAM.
- [x] **Geometry watch polling filter.** `ui_poll_event`/`ui_wait_event`/timeout
  wrappers call `geom_poll_saves()` after every event, doing 2 TRAPs per watched
  window per mouse/key event and per 50 ms terminal timeout. Only poll on
  geometry-relevant events (`REDRAW`, `RESIZE`, focus/minimize/shade).
- [x] **Cache `getenv()` in libcrisp.** Currently every `getenv` is a
  `TRAP #0`; `crisp_config_path` calls it twice per path. Use the existing
  4-slot rotation buffer as a name-tagged cache; invalidate on `setenv`/`unsetenv`.
- [x] **`crisp_config_write`: lazy `mkdirs`.** Try open first; only create parent
  dirs if open fails. Avoids several `mkdir` syscalls per save (Settings saves
  on nearly every click).
- [x] **Single-read desktop prefs + themes.**
  `crisp_desk_prefs_load` opens the prefs file ~30 times (one per key via
  `parse_*`); `crisp_theme_load` opens a theme 8+ times. Use
  `crisp_config_read_file` + `crisp_config_buf_get`.
- [x] **Shrink libc stdio buffers.** `FILE` is 2,584 bytes
  (`rbuf[512] + wbuf[2048]`); every stdio-using app loads/links 2-3 of them.
  Reduce to `rbuf[256]`, `wbuf[512]` (~792 B each). Cuts `.data` loaded and BSS.
- [x] **Move dialog place tables off BSS.** `dialog_libc.c` statics
  `g_dlg_place_path[16][512]` (8 KB) + labels/items are linked into every app
  that uses a file dialog (browser, book, etc.). Move into the heap-allocated
  `dlg_dir_buf_t` used only while a dialog is open.

## Phase 2 — high-value app BSS / startup refactors

- [x] **crisp-browser: shrink/lazy-allocate `g_br` (419 KB).**
  Tabs, page struct, bookmarks, sessions, cache index and sidebar label buffers
  are now heap arrays/pointers; `g_br` no longer gets a whole-struct `memset` at
  startup and session/bookmark/cache loaders only set `n = 0` plus used entries.
  BSS 429.6 KB -> 14.6 KB; home page renders correctly in emulator.
- [x] **make: stop zeroing 82 KB at launch.** `Rule g_rules[24]` is 2.6 KB each
  (8 commands x 224 B + 12 deps x 64 B); `Var g_vars[32]` is 9 KB. Use dynamic
  arrays grown as rules/vars are parsed; initialize only used entries.
- [x] **crisp-ota: 32 KB `g_io_buf`** -> heap-allocate on startup (not zeroed
  by kernel malloc); BSS 41.9 KB -> 9.2 KB.
- [x] **edit / sh / wiki fixed line buffers**: `edit` and `sh` heap-allocate
  on use (BSS 36 KB -> 1.4 KB, 28.4 KB -> 6.2 KB). `crisp-wiki` heap-allocates
  its tab/search/toc/bookmark arrays and uses a tracked patch
  (`src/apps/crisp-wiki/patches/01-lazy-buffers.patch`) for nugwiki's
  session/bookmark buffers; wiki BSS 34.1 KB -> 6.6 KB.
- [x] **tcc `hash_ident` 64 KB**: now a pointer allocated in `tccpp_new()`
  via `tcc_mallocz` (patch appended to `ports/tcc/patches/01-m68k-crisp.patch`).
  tcc BSS 84.9 KB -> 19.4 KB.

## Phase 3 — event loops & persistence

- [x] **crisp-terminal idle polling.** Polls at 50 ms while there has been
  input/output in the last ~2 s, then backs off to 250 ms (4 Hz). Input events
  and output in any tab immediately re-arm fast polling. `pump_and_reap_all()`
  now reports bytes pumped so background tab output also keeps it fast.
- [x] **Settings save coalescing.** Visual `crisp_desk_prefs_apply()` still runs
  immediately, while `crisp_desk_prefs_save()` is debounced by a 180 ms window
  timer (`SETTINGS_SAVE_TIMER`); pending writes flush when the timer fires or
  the app exits. Multiple rapid toggles now produce one file write.
- [x] **Desktop timers**: saver idle query reduced 250 ms -> 1000 ms (saver
  delays are >=60 s), and the desktop prefs path is cached instead of rebuilt
  with `crisp_config_app_path()` every second. Remaining 1 s `stat()` check is
  needed for live Settings changes; netpoll only runs while `net` is starting.
- [x] Audited remaining `ui_wait_event_timeout` / `ui_poll_event` usages:
  browser/wiki/book/news `while (ui_poll_event())` loops only drain queued
  events during blocking fetches/draw coalescing (not idle spinners); Files is
  1 s idle check, progress dialogs 20 ms only while a modal progress box is up,
  and Terminal is now adaptive.

## Phase 4 — verify

- [x] `make` (68000 + 68020 release) and `make debug` pass.
- [x] `make audit` shows reduced cold-work totals for shared + app targets.
  (crisp-files BSS 15.0 KB -> 13.3 KB, text-edit 23.8 KB -> 13.3 KB,
  gui-lab BSS 25.1 KB -> 14.6 KB, make BSS 82 KB -> <16 KB, FILEs shrunk.)
- [x] Headless emulator: boot debug shell, launch `crisp-files` (list + icon
  view), desktop normal boot, shell scripts, `make --help`; screenshots sane.
- [x] Re-check libcrisp symbols: no per-app `g_dlg_place_path` / oversized FILE.

## Design lessons

1. Static BSS is not free: every launch zeroes it even when unused. Big/rare
   data belongs on the heap or behind a lazy init.
2. `libcrisp` statics and helper behaviour multiply across every app because it
   is statically linked; audit library-level statics and N+1 patterns centrally.
3. Persistence should avoid write/mkdir/sync per UI event; coalesce saves.
4. Block caches must match how the filesystem actually reads (coalesced chunks).
5. Event loops should block; short polling timeouts and per-event bookkeeping
   cost idle CPU and responsiveness.
6. SIMD-style ASM is not the lever for launch speed here; bytes loaded, zeroed,
   reread, and syscalls are.

# Unified fast drawing and scrolling plan

Fast drawing currently depends on which app or widget owns the scroll path. The
browser has deferred rapid scrolling plus 68k strip scrolling. Ebook content
copies that path, while its TOC uses the immediately repainting sidebar widget.
Standard lists, tables, text views, sidebars and window overflow scrolling each
have their own immediate paths. All Apps uses generic window overflow and
repaints every item, including offscreen items. Ebook dark mode also falls back
to a clean repaint because it inverts the finished viewport.

The goal is one input-to-paint pipeline for the desktop and every app.

```text
input / wheel / thumb / keys
              |
      shared scroll controller
       target offset + committed offset
          | preview             | commit once
   scrollbar / overlays     app paints visible content
                                  |
                     damage-aware compositor
                                  |
                    batched 1-bit primitives
                                  |
                       optimized 68k kernels
```

## Shared scrolling rules

- A single deliberate click, wheel notch, page key or keyboard step updates
  content immediately, using a strip shift when the movement is small.
- Rapid input, held arrow repeat and scrollbar-thumb dragging enter preview
  mode. Only the scrollbar and overlays reflect the target position. Content
  layout and pixels do not move yet.
- Releasing the thumb or the idle settle timer commits once. A short movement
  uses a strip shift. A large jump repaints only the visible region from cached
  layout.
- Each scrollable region owns an independent offset. Nested regions route input
  to the innermost surface under the pointer and do not scroll their parent at
  a boundary.
- Timing, thresholds, repeat behavior and commit rules live in the shared
  controller. Apps may provide content geometry and painting, but not their
  own scroll policy.

## Drawing model

1. **Damage-aware scroll transactions.** The toolkit shifts only currently
   visible, unoccluded pixels and reports the exposed pieces as damage. Overlapping
   windows, shadows, tooltips and dock chrome are restored without requiring a
   full-window clean repaint. Apps paint only the clipped damage.
2. **Cached geometry and visible-only painting.** Lists, tables, text views,
   sidebars and All Apps cache row/item geometry and visit only visible rows.
   Scrolling never reruns directory scans, label measurement, layout or icon
   lookup.
3. **Bounded primitive batches.** A paint pass can batch drawing primitives and
   replay them once in the kernel under a single lock. The kernel clips the batch
   to the update region. Avoid background fills followed by opaque glyph, icon
   or text-background fills that cover the same pixels.
4. **Themes are paint styles.** Dark mode must not require a final full-viewport
   inversion that defeats strip scrolling. Paint glyphs and backgrounds in the
   selected palette directly.
5. No full-screen backbuffer or heavy compositor by default. On a 7.83 MHz
   68000, the extra copies can cost more than direct damage-based drawing.

## 68k assembly

Assembly runs after redundant work is removed. Measure each kernel on 68000 and
68020 configurations, then optimize only the hot paths:

- aligned vertical strip moves;
- horizontal shifts without snapshot-plus-BitBlt per row;
- opaque and inverted glyph blits;
- clears, fills and inversion restricted to damaged spans.

Keep 68000 and 68020 variants where they differ usefully. Layout, hit testing,
scroll policy and change detection stay in C.

## Rollout

1. **Measure first.** Add counters for pixels painted, strip moves, full repaints,
   commits per gesture, layout passes and kernel drawing calls. Exercise the same
   gestures on 68000 and 68020 builds.
2. **Build the shared scroll controller and paint transaction API.** Validate
   long lists, sidebars, overlays, resizing, both axes and both themes in GUI Lab.
3. **Move standard controls onto it.** List, table, text view, sidebar and window
   overflow improve every app using those controls at once.
4. **Fix the visible outliers.** Virtualize All Apps on the shared controller.
   Use one controller for ebook TOC and chapter content, with direct theme-aware
   painting. Move the browser's bespoke scroll code onto the shared path while
   preserving its behavior.
5. **Migrate remaining custom surfaces.** Files, Settings, Wiki, editor, terminal,
   dialogs and the desktop. Remove per-app deferred-scroll helpers and policy
   duplication when unused.
6. **Optimize ASM kernels where counters show the remaining cost.**

## Acceptance

- During a thumb drag or rapid input sequence: zero content paints, zero layout
  passes, responsive scrollbar preview, and exactly one commit after settle.
- A small deliberate scroll uses a strip move and paints only the exposed strip.
  A large commit paints only the visible clipped region.
- Every scrollable surface—including ebook TOC, ebook content, browser, standard
  controls, dialogs and All Apps—follows the same policy.
- Overlapping windows and chrome do not force a clean full-window repaint when
  the exposed pieces can be shifted.
- Dark mode and both display sizes retain the fast paths.
- Audit checks reject new scroll handlers that perform full-window redraws or
  implement separate timing rules.
- `make`, `make debug`, GUI Lab checks, headless emulator tests and the release
  benchmarks pass with recorded before/after counters.

## Implementation status

- [x] Shared `ui_scroll_view_t` controller in libcrisp: rapid-input coalescing,
  drag preview, arrow-hold repeat, settle timer, strip/full commit split, wheel
  input, logical-unit support for line/row scrollbars, and a redraw fallback.
- [x] Browser, ebook chapter content, ebook TOC, wiki articles, All Apps, Files
  icon grid, Files sidebar/table, desktop list widgets and GUI Lab document /
  font / rich-text windows use the shared path. The old per-app deferred helper
  and app-side strip loops are gone.
- [x] Retained-lite list/table/sidebar/textview widgets share a kernel-side
  filter with the same rules, including independent per-widget timer IDs.
- [x] Ebook dark mode now strip-scrolls and inverts only the repainted band.
- [x] All Apps is a real scroll view that paints only visible cells and no
  longer uses generic window-overflow repainting.
- [x] `fb_copy_rect_asm` copies 16-byte groups before its longword/byte tails.
- [x] `make draw-audit` rejects app-local deferred state machines, raw scrollbar
  handling, app strip loops and generic window overflow in new code.
- [x] Bounded primitive batching: fills, h/v lines, simple/extended text (short
  strings copied inline so stack buffers are safe) and inversion queue inside a
  draw transaction and replay through one `API_GFX_BATCH` TRAP. Any non-batched
  API call flushes first, preserving clip/origin/widget/bitblt order.
- [x] Scroll/perf counters (`ui_perf_get`) cover API calls, batch count/primitives,
  fills/pixels, text calls, bitblts, strip moves/pixels, redraw-only scroll
  transactions and painted pieces. `bench --ui` runs fills/text/mixed phases
  with batching enabled and disabled.
- [x] Covered-window commits use `ui_win_begin_scroll_redraw`: the viewport is
  repainted once per visible piece through `ui_win_more_draw`; the compositor
  clips out every front window, so other windows and higher chrome are never
  overwritten and no full-window chrome redraw is needed.

### Measured baseline (68000 debug emulator / Snow, `bench --ui`)

| workload (30 frames) | unbatched ticks / TRAPs | batched ticks / TRAPs |
|---|---:|---:|
| 360 fills | 54 / 422 | 53 / 92 |
| 360 short texts | 422 / 422 | 428 / 92 |
| 720 mixed primitives | 417 / 782 | 422 / 122 |

TRAP count drops 74–88%. Wall-clock ticks in the debug emulator are flat for
text because glyph rasterization dominates and the emulator prices a TRAP much
lower than a real 68000; the counters make that visible instead of assuming
batching alone is a win. Strip-scroll and preview/commit counts are exposed by
the same counters for hardware runs.
