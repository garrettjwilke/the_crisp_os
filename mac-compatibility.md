# Classic Mac application compatibility for the crisp OS

Status: exploratory design study  
Scope: running classic 68k Macintosh applications under the crisp OS  
Non-goals: PowerPC/Carbon, Mac OS 8/9 native ABIs, A/UX, and 68k Unix binaries

This document lays out the possible approaches to running classic Macintosh
applications on the crisp OS, from small experiments to full compatibility. It
is meant for comparing scope and cost, not as a commitment to build every
option.

## Summary

There are two fundamentally different ways to run a classic Mac application on
Crisp:

1. **Native compatibility layer.** Execute the application's 68k code directly
   and replace the Mac OS Toolbox underneath it with a Crisp implementation.
   This is the integrated, fast approach. The CPU is already 68k, so the work is
   an operating-system ABI and runtime, not CPU emulation.
2. **Hosted Mac virtual machine.** Run a software-emulated Macintosh with the
   real Mac ROM and Mac OS. Compatibility comes from running the real system
   software. This is slower, needs more RAM, and is less integrated, but it is
   the only realistic route to broad, unmodified Mac application compatibility.

A sensible middle ground is a **native compact-Mac compatibility layer for a
curated subset of System 6-era, 1-bit applications**, built behind a session
interface that could later gain an emulator fallback. Puffseed is a good first
target: it is a single-code-segment 68k application built with Retro68, uses
standard Toolbox facilities, and already matches Crisp's 1-bit 512x342 display.

A rough map of the routes:

| Route | Compatibility | Integration and speed | Work | Best role |
| --- | --- | --- | --- | --- |
| Dual boot or external emulator | High, in the emulator | None | Low for Crisp | Immediate fallback |
| Native subset (compact, 1-bit, System 6) | Curated apps | High | Medium to large | Recommended experiment |
| Native broad compatibility | Many System 6/7 apps, with holes | High | Very large, open-ended | Not recommended as the full goal |
| Hosted Mac VM | Broad | Medium to low | Large | Route to full compatibility |
| Hybrid native + VM | High, with a fast subset | Medium to high | Largest total | Long-term target |
| ROM-assisted native shim | Uncertain | Potentially high | Research | Optional investigation |

**Recommendation:** treat the native layer and the hosted VM as two engines
behind one "Classic session" concept. Build the native subset first to prove the
loader, trap model, filesystem, and user experience. Do not attempt a complete
native Toolbox. If broad compatibility becomes the primary goal, add or switch
to the VM engine rather than continuing to chase native coverage.

## What Crisp already provides

The existing OS is a strong foundation for the native route:

- A 68k CPU and compiled 68k code; no instruction emulation is needed for
  native execution.
- A preemptive scheduler, process model, file descriptors, pipes, and a small
  POSIX-like libc.
- A 1-bit 512x342 display, framebuffer blitting, graphics primitives, fonts,
  windows, input, and sound.
- HFS and HFS+ filesystem code, plus block devices and disk images in the build
  tooling.
- Mac ROM access for fonts and ROM inspection on real hardware.
- A 68020-capable target in addition to the 68000 machines.

## Hard constraints

These shape every native design decision.

- **No MMU.** Crisp runs processes in one flat address space, and 68000 Macs
  have no MMU. A native classic app can read or write any address. It cannot be
  truly sandboxed, a bad pointer can crash the OS, and classic pointers must
  remain valid physical addresses. A hosted VM gets isolation for free because
  all guest addresses are interpreted.
- **4 MB RAM on the baseline machines.** The kernel, screen, native runtime,
  guest heap, code segments, resources, and any other applications all share
  the same 4 MB. A full emulator plus guest RAM and Mac OS is a very tight fit.
- **512x342, usually 1-bit display.** Most System 6 compact-Mac software assumes
  this screen. A full-screen classic session is the natural baseline; hosting a
  512x342 virtual screen inside a decorated Crisp window only works well on
  larger displays.
- **No protection from direct hardware access.** Classic apps that poke VIA,
  ADB, sound, floppy, or framebuffer registers directly will hit Crisp's real
  hardware unless those accesses are emulated. Native execution cannot
  intercept arbitrary MMIO without an emulator.
- **Fixed 68k exception vector table.** Classic Mac low memory overlaps Crisp's
  vector table and boot information. Some sharing is possible, but not as two
  independent operating systems in the same address space.
- **Preemptive Crisp scheduling versus cooperative Mac OS expectations.**
  Classic apps expect 60 Hz ticks, vertical-blank callbacks, Time Manager tasks,
  and event-driven updates. Many are not reentrant or thread-safe.
- **The filesystem is data-fork-only right now.** The HFS driver explicitly
  ignores resource forks, and the VFS has no Mac type/creator, Finder info, or
  resource stream. Resource forks are required for classic executables.
- **A-line traps currently panic.** The kernel treats Line-A exceptions as
  fatal. Classic Toolbox calls are A-line instructions, so this vector must
  become a per-personality dispatcher.
- **Current process stacks and execution model are small and supervisor-only.**
  A classic guest needs its own stack, A5 world, memory arena, and fault
  recovery; the existing process stack is not sized for running a whole legacy
  application plus the compatibility runtime.

## What "running a classic Mac app" actually requires

A classic Mac application is not an ELF or CRX binary. It is a collection of
Macintosh conventions and OS services:

- **Container and metadata:** an `APPL` file with Finder type/creator, a data
  fork and a resource fork, or an equivalent MacBinary/AppleSingle container.
  Icons, version information, partition preferences, and document bindings live
  in resources.
- **Executable format:** executable code is normally in `CODE` resources. A
  `CODE` 0 resource is a jump table; additional `CODE` resources are code
  segments. The Segment Loader loads segments on demand and applies relocation
  records.
- **A5 world and globals:** the application and its Toolbox glue expect an A5
  world containing globals, the jump table, and pointers. Relocation and setup
  happen at launch.
- **Toolbox ABI:** calls are mostly A-line traps (`$Axxx`). Arguments and return
  values follow a mixed register/stack ABI specific to each trap. Some apps
  inspect or modify Toolbox structures directly: `GrafPort`, `WindowRecord`,
  `MenuInfo`, `DialogRecord`, `ControlRecord`, etc.
- **Low-memory globals:** apps read absolute addresses for `CurrentA5`, screen
  and port state, event state, trap dispatch, and many other globals. A
  complete enough low-memory environment is part of the ABI.
- **Event-driven lifecycle:** apps do not simply return from `main`. They call
  initialization traps, build menus and windows, then run an event loop. The
  runtime must deliver activate, update, mouse, keyboard, menu, suspend, and
  resume events with the right timing and ordering.
- **Peripheral and file conventions:** File Manager calls use volume references,
  directory IDs, and Mac paths rather than Unix paths. Preferences, resources,
  desktop files, and document types all assume Mac filesystem metadata.

For example, the Puffseed file in the current tree is MacBinary with an empty
data fork. Its resource fork contains a 24-byte jump-table `CODE` resource, an
86,001-byte code segment, menus, dialogs, icons, and 15 sounds. The executable
cannot be launched from the data fork alone.

## Compatibility levels

These levels are useful for comparing options. They are cumulative: each level
assumes the previous one.

| Level | What works | Typical requirements | Rough size |
| --- | --- | --- | --- |
| C0. Tooling | Inspect and extract classic files, mount Mac volumes, inspect resources/code, use external emulators | Container and resource parsers; image mounting | Small |
| C1. Classic process skeleton | A minimal custom 68k application loads, calls a few traps, and exits; no real GUI | Loader, core ABI, process personality, memory arena | Medium |
| C2. Compact-Mac GUI subset | Puffseed-class apps open windows and menus, draw, respond to input, and run a session | 1-bit QuickDraw, Event/Window/Menu/Dialog, Resource Manager, File Manager basics | Large |
| C3. Practical 1-bit subset | Several typical System 6-era 1-bit apps, including text editing, controls, files, sounds, and multi-segment binaries | Controls, TextEdit, List, Scrollbars, Font Manager, Sound Manager, better FS, segment loader | Very large |
| C4. Extended native | Color QuickDraw/GWorlds, 32-bit-clean System 7 apps, more managers | Color graphics, 68020/FPU, System 7 semantics, more memory | Product-scale |
| C5. Full compatibility | Broad System 6/7 software, including hardware-adjacent software | Hosted real Mac OS and virtual hardware | Emulator-scale |

"C2" and "C3" are the realistic native sweet spots. C4 is possible piecemeal
but open-ended. C5 is not a realistic native reimplementation goal; it belongs
to the VM route.

## Option 1: Dual boot or external emulator

Run the applications in an existing Mac emulator on a host, or reboot the Mac
into Mac OS when needed.

- **Strengths:** immediately gives real Mac OS and existing apps; no
  compatibility layer to write; useful as a compatibility oracle for testing.
- **Weaknesses:** not an OS layer, no coexistence or integration, and a reboot
  interrupts everything. A Crisp-side boot menu could make this smoother, but
  it still does not run Mac apps inside Crisp.
- **Use in this project:** keep an emulator available as the reference for
  expected behavior and screenshots. It is also the fallback when an app is out
  of scope for the native layer.

## Option 2: Native Toolbox compatibility layer

The CPU executes the application's instructions directly. Crisp replaces Mac OS:
a Classic process personality handles launch, traps, memory, and faults, and a
runtime implements the Mac Toolbox services.

Sub-options are just the compatibility levels above:

- **C0 only:** filesystem and tooling work, no in-Crisp execution. Useful, but
  not a compatibility layer.
- **C2 subset:** disciplined target; best experiment. Focus on one display mode,
  one system generation, and real applications you actually care about.
- **C3 subset:** a genuinely useful classic environment for a class of software.
- **C4 broad native:** much larger API surface; color, System 7, more
  applications, and more structure-level compatibility. Coverage remains
  uneven.
- **Complete native:** reimplement all documented and undocumented Toolbox
  behavior, System extensions, drivers, and hardware conventions. This is not
  realistically achievable as a small OS feature and still cannot match real
  Mac OS for software that installs system extensions or talks to hardware.

### Why this is attractive

- Full-speed native 68k execution and direct access to Crisp's graphics,
  scheduler, filesystem, and input.
- Applications can appear as Crisp sessions, with shared files, clipboard,
  sounds, and future drag/drop integration.
- A subset can be delivered incrementally; every supported manager makes more
  applications run.
- No ROM or Mac OS licensing is needed for a clean-room implementation.

### Why it becomes expensive

The cost is the Toolbox surface and exact compatibility, not the CPU. Each
manager has many calls, data structures, error conditions, and historical
quirks. Applications may depend on structures and trap behavior that are not
visible in the documented API. Games and utilities may bypass the Toolbox
entirely. The memory manager's relocatable handles, code-segment loading, event
ordering, and low-memory layout all have to be convincing enough for real
binaries.

### Native architecture

```text
Crisp desktop / launcher
        |
Classic session manager  (virtual Mac screen, input, sound, file access)
        |
Classic runtime  (Toolbox: QuickDraw, Window/Menu/Event/Dialog, FS, ...)
        |
Trap/ABI shims   <--- A-line traps from guest code
        |
Guest 68k application (CODE resources, A5 world, guest stack/heap)
        |
Crisp kernel hooks  (personality, trap vector, recoverable faults, memory)
```

Keep the runtime as a separate loadable/paged module or a section of a classic
process rather than growing the permanent kernel. The kernel needs only enough
awareness to recognize the personality, route traps and faults, schedule the
process, and reclaim memory when it exits. The compatibility implementation can
then be large, optional, and testable outside the core kernel.

Key design decisions for a native layer:

- **One Classic session per display at first.** The session owns a virtual
  classic screen, a menu bar, input focus, and one active guest. Multiple
  concurrently running Classic apps require a shared Mac desktop and a well-
  defined low-memory swapping policy; postpone that.
- **Virtual Mac screen, not native Crisp windows.** Classic apps expect a
  single 512x342 screen with a Mac menu bar and classic window chrome. Mapping
  QuickDraw windows onto Crisp's window manager would turn every app into a
  window-manager port. Presenting one virtual screen inside a Classic session is
  simpler and preserves compatibility. On compact Macs, make that session
  full-screen; on larger displays it can be shown in a window.
- **Guest arena below 16 MB.** Allocate a contiguous guest heap early and let a
  Mac Memory Manager implementation manage it. This preserves 24-bit-safe
  addresses for System 6-era software. Use a non-moving allocator first; add
  real handle movement only where an app requires it.
- **Separate guest and runtime stacks.** A guest stack overflow must not take
  out the trap handler. Blocking traps such as `WaitNextEvent` should yield the
  Crisp process cleanly.
- **Recoverable guest faults.** Address errors, bus errors, illegal
  instructions, unimplemented traps, and FPU faults need to terminate the guest
  and return to Crisp with diagnostics, not panic the kernel.
- **Shared low memory with explicit ownership.** Crisp's boot information and
  vectors overlap the classic low-memory area. Move any boot data Crisp needs
  out of the way, keep low-memory access in the Classic session, and swap
  low-memory state when sessions change.

### Native work packages

1. **Filesystem, containers, and metadata**
   - Extend the VFS with fork handles and Mac metadata. A normal file remains
     its data fork for Crisp tools; the resource fork is an additional stream.
   - Teach HFS and HFS+ to read and write resource-fork extents and Finder info.
     The current HFS code reads data forks only.
   - Give crispfs equivalent metadata: either new inode fields or sidecar
     records (AppleDouble-style) that travel with copies and preserve forks,
     type/creator, and Finder flags.
   - Parse MacBinary, BinHex, AppleSingle/AppleDouble, and optionally StuffIt.
     MacBinary is enough to load the supplied Puffseed file.
   - Mount disk images (`.dsk`, `.img`, `.hfv`, `.hda`) as block devices so the
     HFS driver can expose them like disks.
   - Implement a Mac path/volume layer for File Manager calls: volume references,
     directory IDs, MacRoman names, colon separators, case-insensitive lookup,
     and preferences locations. Keep this view separate from Unix path names.
   - Decide how a Classic volume is shared with Crisp. Never let Crisp and a
     classic runtime independently write the same HFS image; route both through
     one block/VFS layer with locking.

2. **Classic executable loader**
   - Parse resource maps and resources, including names, IDs, attributes, and
     compressed resource support.
   - Load `CODE` 0 jump tables and `CODE` segments, apply relocations, set up the
     A5 world, and invoke the correct entry point. Puffseed already uses Retro68
     relocation/constructor support.
   - Read `SIZE` flags and partition preferences, reject unsupported CPU/FPU
     requirements, and reserve a sensible heap.
   - Support single-segment load-all first; implement demand-loaded segments
     when a target app needs them.
   - Read `BNDL`, `FREF`, icons, `vers`, and document types for launcher
     integration.

3. **Kernel personality and trap dispatch**
   - Add a Classic process type alongside CRX1, with its own image description,
     trap vector route, A5, stacks, and exit path.
   - Turn Line-A exceptions into a trap dispatcher for the active Classic
     process. Decode the trap word, dispatch by named trap and target system
     version, and reproduce each trap's register/stack calling convention and
     result/condition codes.
   - Preserve Crisp's `TRAP #0-#2` system calls. Classic apps normally use
     A-line traps, but software or debuggers using those TRAP instructions are
     not compatible.
   - Handle Line-F/FPU instructions when an FPU is absent or unsupported, and
     save/restore FPU context when it is present.
   - Make guest exceptions recoverable and attribute faults to the guest.
     Validate untrusted guest pointers where practical, while accepting that
     native apps are trusted code in a shared address space.
   - Synthesize the classic environment: `TickCount`, 60 Hz timing, VBL/Time
     Manager services, Gestalt and `SysEnvirons` answers for the selected
     baseline.

4. **Toolbox runtime**
   - Build ABI shims and manager implementations. The table below is the main
     scope estimate.
   - Match important structure layouts as well as high-level drawing results.
     QuickDraw regions, ports, windows, controls, menus, and dialogs are often
     accessed directly by apps.
   - Implement Resource Manager semantics used by apps: current resource file,
     `GetResource`/`LoadResource`, resource attributes, release/detach, and
     string/type lists.
   - Map File Manager calls onto the Crisp VFS and resource-fork layer. A
     private per-app preferences area avoids scattering Mac preferences through
     the Unix home directory.

5. **Memory and resources**
   - Implement Mac-style pointer and handle allocation in a dedicated arena.
   - Start with non-moving blocks plus correct handle indirection, lock/purge
     flags, and resource/code unloading. Add relocation only if required.
   - Return plausible `CompactMem`, `MaxBlock`, `PurgeMem`, and low-memory
     results so apps' memory checks behave sensibly.
   - Keep guest memory accounting separate from Crisp's general heap so a
     Classic app cannot starve the rest of the system by accident.

6. **Events and timing**
   - Translate Crisp mouse, keyboard, modifier, and focus events into Mac event
     records and Mac virtual key codes. Handle auto-repeat, Command, menu
     tracking, and cursor changes.
   - Yield in blocking and modal traps: `WaitNextEvent`, `Delay`, menu tracking,
     modal dialogs, and control tracking. This keeps Crisp responsive without
     requiring classic apps to be thread-safe.
   - Deliver periodic tasks at safe points. True asynchronous Time Manager
     callbacks would require redirecting a preempted guest context into runtime
     code; treat that as a later enhancement with strict reentrancy rules.
   - Send update events when exposed; do not redraw over a guest's screen behind
     its back.

7. **Presentation and system integration**
   - One full-screen "Classic session" on 512x342 machines; a virtual Mac screen
     in a window on larger displays. Provide a reliable Crisp key/hotkey to leave
     the session.
   - Map sound output to Crisp's sound device. Start with beeps, then PCM and
     `snd ` resource playback; Sound Manager synthesis and compressed formats
     come later.
   - Integrate clipboard/Scrap, file launching, icons, and optionally shared
     folders.
   - Provide a visible "unsupported trap/resource/hardware" error instead of a
     machine hang, plus a way to attach diagnostics.

8. **Testing and diagnostics**
   - Trap tracer: record every A-line trap, count it, and report unimplemented
     calls with the guest PC and arguments.
   - Guest panic screen: registers, stack, PC, last trap, resource/segment state,
     and a way to return to Crisp.
   - Scripted input, screenshot capture, and deterministic time for tests.
   - Test on Snow and real hardware. Snow is useful for automation but does not
     reproduce real machine timing.
   - Compare rendering and event behavior with a reference Mac emulator.
   - Build a legal corpus: small Retro68 test apps, the user's Puffseed and other
     supplied files, and open-source or freely licensed classic applications.

### Toolbox scope by manager

This is deliberately grouped by compatibility level. Most managers need many
traps plus correct data structures; the relative sizes are more important than
any exact call count.

| Area | Needed for | Level | Notes |
| --- | --- | --- | --- |
| OS utilities, traps, `Gestalt`, `SysEnvirons`, `TickCount`, `Delay` | Every app | C1-C2 | Core environment and timing |
| Memory Manager | Every app | C1-C2 | Pointers, handles, locks, purge flags, arena growth |
| Resource Manager | Every app | C1-C2 | Resource forks, loading, attributes, current resource file |
| Segment Loader | Multi-segment apps | C2-C3 | Jump table and demand loading; single-segment first |
| QuickDraw, 1-bit | Every GUI app | C2 | Ports, pens, patterns, regions, clipping, text, BitBlt, pictures |
| Font Manager | Text UI | C2-C3 | Classic font resources/strikes, metrics, styles, truncation |
| Event Manager | Every interactive app | C2 | Event queue, mouse/keyboard, updates, suspend/resume |
| Window Manager | Windowed apps | C2 | Classic windows, dragging, zoom/close, update/activate, desktop |
| Menu Manager | Almost every GUI app | C2 | Menu bar, pull-down tracking, command keys, checkmarks |
| Dialog Manager and alerts | Most interactive apps | C2-C3 | `DITL`/`ALRT`, modal dialogs, default/cancel, item hit testing |
| Control Manager | Buttons, scroll bars, custom controls | C3 | Tracking, actions, appearance, embedding in windows/dialogs |
| TextEdit | Editable text fields and simple editors | C3 | Selection, clipping, styles, word wrap |
| List Manager | File pickers and list UIs | C3 | Scrolling lists, selection, drawing |
| File Manager | Opening/saving preferences and documents | C2-C3 | Mac volume/dir/file semantics and resource files |
| Sound Manager | Apps with sound | C3 | Beep first; then `snd ` playback and basic synthesis |
| Scrap Manager | Copy/paste | C3 | Bridge to Crisp clipboard in multiple formats |
| Icon/Desktop utilities | Launcher, standard dialogs | C3 | Icons, desktop database, file information |
| Color QuickDraw, GWorlds, Palettes | Color apps and games | C4 | Different drawing depth and offscreen graphics worlds |
| 32-bit addressing, System 7 UI managers | System 7 apps | C4 | More environment surface and structures |
| Printing Manager and printer drivers | Printing | C4+ | No native printer driver ecosystem; output to file or an emulated target |
| AppleTalk, MacTCP/Open Transport, AppleEvents, Drag Manager | Networked and integrated apps | C4+ | Large separate stacks; mostly VM territory |
| QuickTime, speech, exotic extensions | Media and system extensions | C4+ | Each is effectively a subsystem of its own |

### Native route assessment

**Best case:** a fast, well-integrated environment for a chosen family of
compact-Mac apps. Puffseed and similar single-display Toolbox applications are a
credible target. Once the loader, QuickDraw, and event/window/menu layer work,
additional apps that use the same managers become much cheaper to support.

**Limits:** coverage grows unevenly; each new application can expose another
manager or a direct-memory assumption. Full native compatibility is a
multi-person-year, open-ended reimplementation and still cannot cover installable
system extensions, drivers, or arbitrary hardware access.

## Option 3: Hosted Mac virtual machine

Crisp runs a software Macintosh emulator as one of its processes. A real Mac
ROM boots a real Mac OS from a virtual disk. Classic apps run unmodified inside
that guest, exactly as on a Macintosh.

### What the emulator needs

- **68k CPU core:** interpreter for 68000/68020 instructions, exception and
  interrupt handling, and optional FPU. A threaded interpreter is a reasonable
  start; dynamic translation on a 68k host is not a first-stage goal.
- **Virtual hardware:** RAM, ROM overlay, VIA timers and RTC, ADB or keyboard/
  mouse interfaces, SCC serial, SCSI, floppy controller, sound, video, and the
  interrupt controller behavior those devices depend on. The exact set depends
  on the chosen Macintosh model.
- **Firmware and system software:** a user-supplied Mac ROM and a Mac OS system
  disk matching the virtual model. These cannot be redistributed with Crisp.
- **Virtual storage:** disk images backed by files or dedicated block devices.
  Let the guest own a volume while it is running. For file exchange, expose a
  second virtual disk, import/export images while the VM is stopped, or later
  add a guest-side driver that bridges a shared folder through a virtual SCSI/
  serial device.
- **Display, input, and sound bridges:** present the guest framebuffer through
  the same Classic session surface as the native engine, translate host input to
  guest devices, and route guest sound to Crisp.
- **Process integration:** the emulator must periodically return control to
  Crisp, deliver pending host input, and respect Crisp's scheduler. Guest
  interrupts are generated by the emulator, not by taking over Crisp's real
  hardware.

The VM can reuse the same session UI, launcher, disk-image tools, and per-app
settings as a native engine. The guest sees virtual devices, so native Crisp
drivers, HFS code, and graphics code are not used inside the VM.

### Emulator choices

- **Port or reuse an existing CPU core:** avoids writing a 68k interpreter and
  lets effort go into hardware models, performance, and Crisp integration.
  Audit licensing and instruction correctness before choosing one.
- **Embed an existing Mac emulator design:** a compact-Mac emulator is the
  shortest path to System 6 compatibility. Color/68020 systems need a larger
  hardware model and more memory.
- **Write a CPU interpreter from scratch:** educational and controllable, but
  adds a large, bug-prone component before any Mac compatibility exists.

### Performance and memory reality

A 68k interpreter executing on the same 68k CPU is fundamentally slower than
native execution. Each guest instruction needs fetch, decode, and dispatch,
plus memory and device checks. An 8 MHz 68000 with 4 MB is a poor host for a full
Mac OS VM: guest RAM, Mac OS, the app, framebuffer, disk cache, and emulator
state all compete for memory, and UI responsiveness will be limited.

A 68020 accelerator with more RAM is a much better target. Start the VM track on
that configuration if broad compatibility matters. Keep expectations for the
baseline 68000/4 MB conservative until measured.

### Compatibility limits even with a VM

A VM is the broad-compatibility route, not a promise that every Macintosh
program runs. It still needs accurate timing and device emulation. Copy-
protected floppies, hardware dongles, accelerator-specific software, unusual
serial/printing hardware, and apps relying on exact timings may fail. Color Mac
models, networking, and printing substantially increase the virtual-hardware
work.

## Option 4: Hybrid native and VM engines

Expose a single "Classic" launch experience with two engines:

- **Native engine:** selected for supported, curated apps; fast and integrated.
- **VM engine:** selected for complex apps, color/System 7 software, direct
  hardware users, or as an explicit per-app choice.

Shared pieces: launcher and file/type detection, Classic session window and
input mapping, clipboard integration, diagnostics, disk image tools, and app
settings. The engines should not share live Mac OS state or write the same
volume simultaneously.

A native-first launcher can try to identify unsupported requirements from
`SIZE`, CPU/FPU flags, resources, and known-app settings, but it cannot reliably
detect every direct hardware access before running. Use explicit engine
preferences and clean failure diagnostics rather than silently migrating an app
mid-run.

A hybrid has the highest long-term compatibility and user experience, but its
total engineering cost is the native runtime plus the VM, not an average of the
two. It makes sense only if both goals matter: a polished native subset and
broad legacy compatibility.

## Option 5: ROM-assisted native layer or reuse of prior work

Two research tracks could reduce native work but should not be on the critical
path:

- **Use real Mac ROM Toolbox routines as a library.** The ROM contains QuickDraw
  and other managers. However, ROM code assumes Mac OS low memory, trap tables,
  interrupt behavior, and hardware, and much System 6/7 behavior comes from
  patches loaded from the System file. Isolating ROM routines is fragile and
  ROM-version-dependent. It may occasionally be useful for a pure algorithm or
  font data, but it is not a general shortcut to the Toolbox.
- **Port or borrow from an existing Toolbox reimplementation.** Compatibility
  projects such as Executor demonstrate that reimplementing the Toolbox without
  Mac OS is possible, but they targeted other host CPUs and older systems and
  are not drop-in 68k Crisp code. Their APIs and compatibility tests may still
  be valuable prior art. Check licenses before reusing anything.

## Suggested middle ground

The middle ground is not a reduced VM. It is a **native compact-Mac engine with
an explicit boundary where a VM can later plug in**:

1. Target System 6-era, 24-bit-clean, 1-bit applications at 512x342. Start with
   Puffseed. Defer color, System 7-only features, networking, printing, and
   general multi-app Mac desktops.
2. Treat the classic screen as a session, not as individual Crisp windows.
   Build the session/launcher/input layer so either engine can use it.
3. Keep the native compatibility runtime outside the mandatory kernel. Add only
   minimal kernel hooks for personality, traps, faults, memory, and scheduling.
4. Use MacBinary/container loading for the first milestone; add real resource-
   fork support when launching from HFS volumes and preserving files matter.
5. Do not build both engines at once. Finish a narrow native proof, measure the
   trap surface on a second app, and then decide whether to widen native
   compatibility or start a VM spike.

If the primary goal is "run my handful of apps well," stop after C2/C3 native
work and use an external emulator for anything outside the subset. If the
primary goal is "run as much classic software as possible inside Crisp," the VM
should become the main engine; native support is an optimization for selected
apps.

## Phased plan

The phases below assume one experienced systems developer and are intended as
order-of-magnitude planning. Reuse of an emulator core, existing parsers, and
open-source components can change them substantially.

### Phase 0: Measure before committing

Effort: small, roughly weeks.

- Write host-side inspectors for MacBinary, resource maps, `CODE` resources, and
  A-line trap usage. Enumerate the traps and resources in Puffseed and in the
  other supplied archives.
- Make a legal test corpus and record reference behavior in a Mac emulator.
- Choose a baseline: System 6-class environment, 1-bit 512x342, 24-bit-safe
  addressing, and a specific CPU/FPU floor.
- List which target apps use only Toolbox services versus direct hardware,
  system extensions, or unsupported system versions.

Gate: a trap/manager histogram and a clear statement of what C2 needs for the
first app. If the first app already requires color, System 7, printing, or
extensions, revise the target before building a runtime.

### Phase 1: Classic process and loader skeleton

Effort: medium, roughly 1-3 person-months.

- Add MacBinary/resource parsing and a `CODE` loader for a small Retro68 test app.
- Add a Classic process personality, trap dispatcher stub, guest stack, A5 setup,
  dedicated memory arena, and clean guest exit/fault path.
- Implement the minimal core traps needed for a no-window test app: startup,
  memory, resources, exit, and trap-address queries.
- Add trap tracing and a guest crash diagnostic.

Gate: a test app loads, calls traps, prints or draws something simple, and exits
or is killed without taking down Crisp.

### Phase 2: Virtual screen and first real application

Effort: large, roughly 3-7 person-months.

- Present a virtual 512x342 screen as a full-screen Classic session.
- Implement enough 1-bit QuickDraw, Font Manager, Event Manager, Window Manager,
  Menu Manager, Dialog Manager, Resource Manager, and basic File Manager for
  Puffseed to initialize and navigate.
- Translate Crisp keyboard/mouse input and deliver events through blocking
  traps. Add a reliable exit hotkey.
- Handle the app's resource-fork data without requiring write support to HFS.

Gate: Puffseed opens its interface and responds correctly to scripted input in
a repeated test. Sound, saving, and full gameplay can still be incomplete.

### Phase 3: Practical compact-Mac subset

Effort: very large, roughly several additional person-months.

- Add the managers that the next real apps need: controls, TextEdit, lists,
  scroll bars, Scrap, icons, Sound Manager, fuller File Manager/resource file
  semantics, multi-segment loading, and better font support.
- Add fork-aware HFS/HFS+/crispfs metadata and file copying, launch from mounted
  volumes, and per-app preferences.
- Support enough lifecycle behavior for suspend/resume and switching to Crisp.
- Build a second independent app into a regression suite and add a diagnostics/
  reporting UI for unimplemented traps.

Gate: Puffseed is fully usable for its intended purpose and at least two other
independent System 6-era apps run well enough to be useful. Decide whether the
next investment is more native managers or a VM engine.

### Phase V: Hosted VM track

This can run in parallel with native work only as a small spike; it is a
separate large project.

1. **V0:** choose a compact Mac model and legal test ROM/System media. Port or
   select a CPU core and confirm a CPU test program runs under Crisp.
2. **V1:** implement or integrate the minimum virtual hardware needed to boot a
   ROM to the point where it seeks a startup disk.
3. **V2:** attach a SCSI disk image, boot System 6, display video, and deliver
   keyboard/mouse input in a Classic session.
4. **V3:** sound, disk image import/export, launcher integration, clean shutdown,
   suspend/resume, and performance measurement on the 68020 target.
5. **V4:** optional color Mac model, networking, printing/shared-folder bridge,
   and per-app engine selection.

Gate for V2: a measurable boot-to-Finder time and interactive usability on the
intended minimum hardware. If neither the 68020 nor a higher-memory target is
usable, a full VM is not a practical feature on the current baseline.

### Long-term native extension (optional)

Only after C3 succeeds and real demand exists, add color QuickDraw/GWorlds,
System 7 environment answers, 32-bit-clean app support, and the managers needed
by the next specific target applications. Treat each manager as a separate
increment. Do not assume this converges to full compatibility; that remains the
VM's job.

## Rough effort comparison

These are order-of-magnitude guesses for planning, not schedules. They exclude
ongoing compatibility testing and bug fixing, which can dominate real projects.

| Deliverable | Relative size | Very rough cumulative effort |
| --- | --- | --- |
| C0 tools: MacBinary/resources/disk images/resource-fork read | Small to medium | 0.5-2 person-months |
| C1 skeleton and minimal loader/core | Medium | 2-5 person-months |
| C2 Puffseed-class interactive session | Large | 5-12 person-months |
| C3 useful 1-bit System 6 subset | Very large | 12-30 person-months |
| C4 broad native System 6/7 subset | Open-ended | Many person-years; still incomplete |
| Complete native Toolbox and system compatibility | Not realistic as a small project | Not recommended |
| Hosted VM, compact Mac/System 6 path | Large | 9-24 person-months including core integration; more from scratch |
| Hybrid native plus VM | Largest | Union of the above plus launcher/session integration |

## Major risks and mitigations

| Risk | Effect | Mitigation |
| --- | --- | --- |
| Toolbox trap surface is larger than expected | Schedule expands with every new app | Inventory traps first; target named apps; group by manager; fail visibly |
| Apps inspect or modify internal structures | High-level reimplementation draws incorrectly or crashes | Use documented layouts; conformance tests; compare against a reference emulator |
| Direct hardware or framebuffer poking | App bypasses the layer or corrupts Crisp hardware | Detect and reject for native; use VM for these apps |
| No MMU or memory protection | One bad app can crash the OS | Fault recovery, pointer checks in traps, save work often; accept that native apps are trusted |
| Low-memory and 24-bit assumptions | Address conflicts or corruption on larger 68020 machines | Dedicated guest arena below 16 MB; explicit session low-memory state; avoid >16 MB pointers |
| Memory exhaustion on 4 MB machines | Large apps cannot allocate or load | Fixed budgets, purgeable resources/code, one active app, clear failure; VM needs a larger target |
| Cooperative timing under preemptive Crisp | Event loops hang or callbacks run at wrong times | Deliver at yield/modal points first; add preemptive callback delivery only with strict safety rules |
| Filesystem metadata loss | Apps lose resources, icons, or documents when copied | Fork-aware VFS; round-trip tests across crispfs, HFS, HFS+, MacBinary, and host copies |
| VM performance is unusable | Broad compatibility never becomes practical | Spike CPU/memory early on 68020 and higher-memory target; measure before building device models |
| ROM/System/app licensing | Distribution or reuse problems | Require user-supplied firmware/media; clean-room native code; audit third-party licenses |
| Hardware variation | Works on SE, fails on Plus/68020/Radius or vice versa | Explicit support matrix; test on representative real machines and Snow |

## Legal and licensing notes

- Do not ship Apple Mac ROMs, Mac OS system disks, or copyrighted applications
  with Crisp. A VM requires user-supplied firmware and system software. Native
  compatibility work needs a legal source of documentation and test media.
- Reusing an emulator core, a StuffIt expander, font data, or a compatibility
  runtime requires a license audit. Prefer components with clear compatible
  licenses and keep attribution with the source.
- MacBinary, resource-map parsing, and clean-room Toolbox behavior can be
  implemented without Apple code, but avoid copying ROM disassembly or
  proprietary headers into the compatibility runtime.
- The files under `ignore/classic-mac-stuffs/` are useful local test material;
  they should not become part of a distributed image unless their licenses
  allow it.

## Decisions needed before implementation

1. **Goal:** a polished environment for a few chosen apps, or broad classic-Mac
   compatibility? This decides native-first versus VM-first.
2. **Hardware floor:** must it work on a stock 68000 with 4 MB, or may broad
   compatibility target a 68020 with more RAM? A full VM is far more plausible
   on the latter.
3. **Integration level:** is a full-screen Classic session acceptable, or must
   classic apps appear as individual Crisp windows? Native QuickDraw-in-Crisp-
   windows is substantially harder than a virtual Mac screen.
4. **User-supplied ROM/System:** is requiring these acceptable for a VM option?
5. **Licensing:** which existing emulator, decompressor, or compatibility code,
   if any, is acceptable to reuse?

## Recommended next step

Start with Phase 0 only: inspect Puffseed and the other supplied files, produce a
trap/resource inventory, and build a small reference test corpus. That answers
the main unknown - the actual size of the first target's Toolbox surface -
without committing to either a native runtime or a VM. Then choose one of:

- **C2/C3 native subset:** proceed with Phases 1-3 and keep an external emulator
  as fallback.
- **VM-first:** begin the compact-Mac VM spike on the highest-spec supported
  target.
- **Hybrid:** complete enough native work to validate the session layer, then
  add the VM engine for everything outside the native subset.
