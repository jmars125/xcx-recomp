// The Win32 half of the hidden cursor: runtime/input_win.c's window messages on a window nobody sees, with what it asks
// Windows about the screen (the cursor's place, the window in front) answered here (tests/cursor_idle_test.py).
#include <windows.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

static HWND wnd, front;
static HCURSOR shown;         // the last SetCursor
static int sets;
static int other_front, background, hidden, used, places;
static BOOL t_GetCursorPos(POINT *p) { *p = (POINT){50, 50}; return TRUE; }
static HWND t_WindowFromPoint(POINT p) { (void)p; return wnd; }
static HWND t_GetForegroundWindow(void) { return front; }
static HCURSOR t_SetCursor(HCURSOR c) { sets++; return shown = c; }
static LRESULT t_SendMessageW(HWND h, UINT m, WPARAM w, LPARAM l) { (void)h; (void)w; (void)l; return m == WM_NCHITTEST ? HTCLIENT : 0; }
static BOOL t_ClipCursor(const RECT *r) { (void)r; return TRUE; }   // never the mouse of who runs this
#define ClipCursor t_ClipCursor
#define GetCursorPos t_GetCursorPos
#define WindowFromPoint t_WindowFromPoint
#define GetForegroundWindow t_GetForegroundWindow
#define SetCursor t_SetCursor
#undef SendMessageW
#define SendMessageW t_SendMessageW
int menu_is_open(void);
int gfx_window_other_half(void);
void gfx_window_give_focus(void);
#include "input_win_alone.c"

HWND gfx_window_handle(void) { return wnd; }
int gfx_window_other_half(void) { return other_front ? 2 : 0; }
void gfx_window_give_focus(void) {}
int menu_is_open(void) { return 0; }
int input_keys_off(void) { return 0; }
static int camera;
int input_cursor_allowed(void) { return camera; }
int input_cursor_hidden(void) { return hidden; }
void input_cursor_used(void) { used++; }
void input_cursor_at(int x, int y) { (void)x; (void)y; places++; }
int gfx_window_background(void) { return background; }
const char *cfg_get(const char *name) { (void)name; return NULL; }
static int logs;
void rt_log(const char *fmt, ...) { (void)fmt; logs++; }

static int bad, checks;
static void is(const char *what, int got, int want) {
    checks++;
    if (got != want) printf("FAIL %s: %d, not %d\n", what, got, want), bad = 1;
}
static int msg(UINT m, WPARAM w, LPARAM l) { LRESULT r = 0; return input_window_msg(wnd, m, w, l, &r); }
static int off_at_rest(void) { sets = 0; shown = (HCURSOR)1; msg(WM_APP_CURSOR, 0, 0); return sets == 1 && !shown; }
static int off_moving(void) { return msg(WM_SETCURSOR, 0, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE)); }

int main(void) {
    wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 100, 100, NULL, NULL, NULL, NULL);   // never shown
    if (!wnd) return printf("FAIL no window\n"), 1;
    front = wnd;
    is("keyboard and mouse: shown at rest", off_at_rest(), 0);
    is("keyboard and mouse: shown moving", off_moving(), 0);
    hidden = 1;
    is("controller: hidden at rest", off_at_rest(), 1);
    is("controller: hidden when Windows asks", off_moving(), 1);
    is("controller: the frame keeps its cursors", msg(WM_SETCURSOR, 0, MAKELPARAM(HTCAPTION, WM_MOUSEMOVE)), 0);
    is("controller: the mouse is not taken", ikb_captured(), 0);
    front = NULL;
    is("another program in front: shown", off_at_rest(), 0);
    other_front = 1;
    is("the other half in front: hidden", off_at_rest(), 1);
    other_front = 0, front = wnd, background = 1;
    is("a test run's window: shown", off_at_rest(), 0);
    background = 0;
    msg(WM_ENTERSIZEMOVE, 0, 0);
    is("window being dragged: shown", off_at_rest(), 0);
    msg(WM_EXITSIZEMOVE, 0, 0);
    is("drag over: hidden", off_at_rest(), 1);
    used = places = 0;
    msg(WM_MOUSEMOVE, 0, MAKELPARAM(5, 5));
    is("a move gives the place", places, 1);
    is("a move alone is not a use", used, 0);
    msg(WM_KEYDOWN, 'W', 0), msg(WM_LBUTTONDOWN, 0, 0), msg(WM_MOUSEWHEEL, 0, 0);
    is("key, button and wheel are", used, 3);
    // the mouse camera's capture (this message is what a click in the window comes to)
    hidden = 0;
    msg(WM_APP_CURSOR, 0, 0);
    logs = 0, camera = 1;
    msg(WM_ACTIVATEAPP, 1, 0), msg(WM_LBUTTONDOWN, 0, 0);
    is("captured", ikb_captured(), 1);
    is("captured: hidden without a controller", off_at_rest(), 1);
    camera = 0, ikb_cursor_update();
    is("capture over: shown", off_at_rest(), 0);
    is("the capture is not in the log", logs, 0);
    DestroyWindow(wnd);
    if (!bad) printf("cursor idle, Win32: %d checks ok\n", checks);
    return bad;
}
