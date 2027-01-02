// The Win32 window's input seams: gfx_window_win.c's window procedure calls these first. Windows only.
#pragma once
#include <windows.h>

#define WM_APP_CURSOR (WM_APP + 5)   // input_win.c: the cursor over the window hides or shows; the others are in gfx_window_win.c

HWND gfx_window_handle(void);   // gfx_window_win.c; NULL before gfx_window_start
int gfx_window_background(void);   // gfx_window_win.c; XCX_BACKGROUND_WINDOW: the window stays behind the user's windows
int input_window_msg(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT *res);
// The menu's Win32 adapter (ui/menu_win.cpp), called next: F1 / Esc open or close the menu; while it is open, keys,
// mouse and focus go to it. Returns 1 with *res set when the message is fully handled.
int menu_window_msg(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT *res);
