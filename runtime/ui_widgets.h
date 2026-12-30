// Shared helpers for calling XCX DE 2.0.0's native layout widgets from entry hooks.
//
// Contract:
// - Verified XCX DE 2.0.0 build only (caller hooks are build-ID/SHA256/word verified).
// - Call on the guest UI thread from an entry hook with the active guest Cpu.
// - Layout handles ({layout_obj, part_idx}) and resolved widget/pane pointers are distinct objects;
//   use ui_handle_set_visible for a layout handle (such as a menu row whose handle sits at +0x0) and
//   ui_pane_set_visible for a resolved pane pointer. Non-null pane pointers must reference valid, live
//   guest objects.
// - Borrowed UTF-8 paths and strings are consumed synchronously during the call and never retained.
// - Setting text does not change visibility; call ui_pane_set_visible explicitly when needed.
// - Every helper preserves the caller's full Cpu state and guest FPCR/FPSR, and raises
//   kern_host_depth across rt_call so async preemption (ap_try in kernel.c) does not treat a
//   nested entry-hook call with live host frames and borrowed stack strings as top-level game
//   code; kern_host_left yields on return to depth 0.
#pragma once

#include <stdint.h>

struct Cpu;

// Resolves a named child widget of a layout handle (main+0x55f16c) and casts it to a text pane
// (main+0x915110). Returns 0 if handle or path is null, the child is missing, or it is not a text pane.
uint64_t ui_find_text(struct Cpu *c, uint64_t handle, const char *path);

// Sets a resolved text pane's UTF-8 string (main+0x91720c), supporting [ST:icon ...] and [ST:col ...].
// No-op if widget or utf8 is null.
void ui_text_set(struct Cpu *c, uint64_t widget, const char *utf8);

// Shows (show != 0) or hides (show == 0) a resolved pane via its virtual visibility method (+0x20).
// No-op if pane, its vtable, or the virtual slot is null.
void ui_pane_set_visible(struct Cpu *c, uint64_t pane, int show);

// Shows (show != 0) or hides (show == 0) a layout handle ({layout_obj, part_idx}) via main+0x560464
// (part visibility when part_idx != -1, or layout_obj virtual +0x20 otherwise). No-op if handle is null.
void ui_handle_set_visible(struct Cpu *c, uint64_t handle, int show);
