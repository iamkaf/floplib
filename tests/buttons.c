/* tests/buttons.c: drive the Windows shell's own window procedure without
   showing the window: its buttons, and the pointer a pad's use hides. Run
   build/example/buttons.exe on Windows; the exit code is zero on success,
   the failing line otherwise. */
#include "../windows/main.c"

API HANDLE GetCapture(void);

#define CHECK(c) do { if (!(c)) TerminateProcess((HANDLE)-1, __LINE__); } while (0)

void probe(void)
{
    WNDCLASSA c = { 0, proc, 0, 0, &__ImageBase, 0, 0, 0, 0, GAME_ID };
    CHECK(RegisterClassA(&c));
    win = CreateWindowExA(0, GAME_ID, GAME_NAME, 0, 0, 0, 100, 100, 0, 0, &__ImageBase, 0);
    CHECK(win);
    want = FLOP_WANT_POINTER;
    CHECK(SendMessageA(win, 0x020B, 1 << 16, 0));  /* Back, then left, then left up outside */
    CHECK(GetCapture() == win && button == FLOP_MOUSE_BACK);
    SendMessageA(win, 0x0201, 0, 0);
    SendMessageA(win, 0x0202, 0, -1);
    CHECK(GetCapture() == win && button == FLOP_MOUSE_BACK);
    CHECK(SendMessageA(win, 0x020C, 1 << 16, -1));
    CHECK(!GetCapture() && !button && btapped == (FLOP_MOUSE_BACK | FLOP_MOUSE_LEFT));

    SendMessageA(win, 0x0207, 0, 0);              /* middle, then Forward; capture lost */
    CHECK(GetCapture() == win && button == FLOP_MOUSE_MIDDLE);
    CHECK(SendMessageA(win, 0x020B, 2 << 16, 0));
    CHECK(button == (FLOP_MOUSE_MIDDLE | FLOP_MOUSE_FORWARD));
    CHECK(ReleaseCapture() && !button);
    SendMessageA(win, 0x0204, 0, 0);              /* right, then focus lost */
    CHECK(GetCapture() == win);
    SendMessageA(win, 0x0008, 0, 0);
    CHECK(!GetCapture() && !button && !btapped);

    SetCursor(LoadCursorA(0, 32512));             /* a pad's use hides the pointer over the picture, */
    mouse.hidden = 1, want = 0;                   /* whatever the core wants */
    CHECK(SendMessageA(win, 0x0020, (WPARAM)win, 1 | 0x0200 << 16));
    CHECK(!SetCursor(0));
    SendMessageA(win, 0x0008, 0, 0);              /* focus lost: the desktop's mouse again */
    CHECK(!mouse.hidden);
    TerminateProcess((HANDLE)-1, 0);
}
