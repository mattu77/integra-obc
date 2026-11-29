/*
 * obchost.exe - Win32 helper that owns the native windows the Viz Engine
 * renders into when the engine runs under Wine (see specs/arch/render-host.md).
 *
 * Line protocol
 *   stdin : NEW <id> <w> <h> [HIDDEN] | RESIZE <id> <w> <h> | CLOSE <id> | PERSIST | QUIT
 *           HIDDEN: the window is never shown (e.g. the parent of the on-air
 *           RENDERER editor that a fresh engine needs first); X11 may be 0.
 *   stdout: VIEW <id> HWND=0x<hwnd> X11=0x<x11 window id>     (reply to NEW)
 * Diagnostics go to stderr. EOF on stdin behaves like QUIT, except with
 * --persist: then the windows stay until the process is killed. OBC Editor
 * runs one persistent instance as the parent of the engine's on-air RENDERER
 * editor, which must outlive the editor session (an engine whose parent
 * window vanishes can stop answering).
 *
 * Build: x86_64-w64-mingw32-gcc -O2 -o obchost.exe obchost.c -luser32 -lgdi32
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WM_BCHOST_LINE (WM_APP + 1)
#define MAX_VIEWS 64
#define X11_PROP "__wine_x11_whole_window"

typedef struct {
    char id[64];
    HWND hwnd;
} View;

static View g_views[MAX_VIEWS];
static DWORD g_mainThread;
static int g_persist;
static const wchar_t *kClassName = L"BCHostView";

static void out_line(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fputc('\n', stdout);
    fflush(stdout);
}

static void err_line(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("obchost: ", stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

static View *find_view(const char *id)
{
    for (int i = 0; i < MAX_VIEWS; ++i) {
        if (g_views[i].hwnd && strcmp(g_views[i].id, id) == 0)
            return &g_views[i];
    }
    return NULL;
}

static View *free_slot(void)
{
    for (int i = 0; i < MAX_VIEWS; ++i) {
        if (!g_views[i].hwnd)
            return &g_views[i];
    }
    return NULL;
}

static LRESULT CALLBACK view_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wp, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE: {
        /* Keep engine child windows filling the host window. The engine is
         * also told via EDITOR*N WINDOW_RESIZE; this only covers the gap. */
        HWND child = GetWindow(hwnd, GW_CHILD);
        while (child) {
            SetWindowPos(child, NULL, 0, 0, LOWORD(lp), HIWORD(lp),
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
            child = GetWindow(child, GW_HWNDNEXT);
        }
        return 0;
    }
    case WM_MOUSEACTIVATE:
        return MA_ACTIVATE;
    case WM_CLOSE:
        /* Only the controlling process closes views. */
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

/* Pump messages until the Wine X11 driver has created the X window. */
static HANDLE wait_x11(HWND hwnd, DWORD timeout_ms)
{
    DWORD start = GetTickCount();
    for (;;) {
        HANDLE x11 = GetPropA(hwnd, X11_PROP);
        if (x11)
            return x11;
        if (GetTickCount() - start > timeout_ms)
            return NULL;
        /* Dispatch window messages but leave our command messages queued. */
        MSG m;
        while (PeekMessageW(&m, NULL, 0, WM_BCHOST_LINE - 1, PM_REMOVE)
               || PeekMessageW(&m, NULL, WM_BCHOST_LINE + 1, 0xFFFFFFFF, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(5);
    }
}

static void cmd_new(const char *id, int w, int h, int hidden)
{
    if (find_view(id)) {
        err_line("view %s already exists", id);
        View *v = find_view(id);
        out_line("VIEW %s HWND=0x%llx X11=0x%llx", id, (unsigned long long)(ULONG_PTR)v->hwnd,
                 (unsigned long long)(ULONG_PTR)GetPropA(v->hwnd, X11_PROP));
        return;
    }
    View *v = free_slot();
    if (!v) {
        err_line("too many views");
        return;
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    wchar_t title[96];
    _snwprintf(title, 96, L"obchost view %hs", id);
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClassName, title,
                                WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                0, 0, w, h, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!hwnd) {
        err_line("CreateWindowEx failed: %lu", GetLastError());
        return;
    }
    snprintf(v->id, sizeof v->id, "%s", id);
    v->hwnd = hwnd;
    HANDLE x11 = NULL;
    if (hidden) {
        /* Never mapped: only the HWND is needed. Report the X window if the
         * driver created one already. */
        x11 = GetPropA(hwnd, X11_PROP);
    } else {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
        x11 = wait_x11(hwnd, 3000);
        if (!x11)
            err_line("no %s property on view %s (is the Wine x11 driver in use?)", X11_PROP, id);
    }
    out_line("VIEW %s HWND=0x%llx X11=0x%llx", id, (unsigned long long)(ULONG_PTR)hwnd,
             (unsigned long long)(ULONG_PTR)x11);
}

static void cmd_resize(const char *id, int w, int h)
{
    View *v = find_view(id);
    if (!v) {
        err_line("RESIZE: unknown view %s", id);
        return;
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    SetWindowPos(v->hwnd, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void cmd_close(const char *id)
{
    View *v = find_view(id);
    if (!v) {
        err_line("CLOSE: unknown view %s", id);
        return;
    }
    DestroyWindow(v->hwnd);
    v->hwnd = NULL;
    v->id[0] = 0;
}

static void close_all(void)
{
    for (int i = 0; i < MAX_VIEWS; ++i) {
        if (g_views[i].hwnd) {
            DestroyWindow(g_views[i].hwnd);
            g_views[i].hwnd = NULL;
        }
    }
}

/* Returns 0 to quit. */
static int handle_line(char *line)
{
    char cmd[32] = {0}, id[64] = {0}, flag[16] = {0};
    int w = 0, h = 0;
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        line[--n] = 0;
    if (!n)
        return 1;
    int fields = sscanf(line, "%31s %63s %d %d %15s", cmd, id, &w, &h, flag);
    if (strcmp(cmd, "QUIT") == 0)
        return 0;
    if (strcmp(cmd, "PERSIST") == 0) {
        /* Keep the windows after stdin closes (the engine did not confirm
         * that it let go of them). */
        g_persist = 1;
        return 1;
    }
    if (strcmp(cmd, "NEW") == 0 && fields >= 4)
        cmd_new(id, w, h, fields == 5 && strcmp(flag, "HIDDEN") == 0);
    else if (strcmp(cmd, "RESIZE") == 0 && fields >= 4)
        cmd_resize(id, w, h);
    else if (strcmp(cmd, "CLOSE") == 0 && fields >= 2)
        cmd_close(id);
    else
        err_line("bad command: %s", line);
    return 1;
}

static DWORD WINAPI stdin_thread(LPVOID unused)
{
    (void)unused;
    char buf[512];
    while (fgets(buf, sizeof buf, stdin)) {
        char *copy = _strdup(buf);
        PostThreadMessageW(g_mainThread, WM_BCHOST_LINE, 0, (LPARAM)copy);
    }
    if (!g_persist)
        PostThreadMessageW(g_mainThread, WM_BCHOST_LINE, 0, (LPARAM)_strdup("QUIT"));
    return 0;
}

int main(int argc, char **argv)
{
    const char *initial_id = NULL;
    int initial_w = 100, initial_h = 30;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--persist") == 0)
            g_persist = 1;
        else if (strcmp(argv[i], "--hidden") == 0 && i + 3 < argc) {
            /* --hidden <id> <w> <h>: create a hidden view at start-up */
            initial_id = argv[i + 1];
            initial_w = atoi(argv[i + 2]);
            initial_h = atoi(argv[i + 3]);
            i += 3;
        }
    }
    g_mainThread = GetCurrentThreadId();
    /* Plain "\n" line endings on the pipe (the CRT would write "\r\n"). */
    _setmode(_fileno(stdout), _O_BINARY);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = view_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) {
        err_line("RegisterClassEx failed: %lu", GetLastError());
        return 1;
    }

    /* Make sure the thread has a message queue before the reader posts. */
    MSG m;
    PeekMessageW(&m, NULL, WM_USER, WM_USER, PM_NOREMOVE);

    if (initial_id)
        cmd_new(initial_id, initial_w, initial_h, 1);

    HANDLE th = CreateThread(NULL, 0, stdin_thread, NULL, 0, NULL);
    if (!th) {
        err_line("CreateThread failed");
        return 1;
    }

    int running = 1;
    while (running && GetMessageW(&m, NULL, 0, 0) > 0) {
        if (m.hwnd == NULL && m.message == WM_BCHOST_LINE) {
            char *line = (char *)m.lParam;
            running = handle_line(line);
            free(line);
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    close_all();
    return 0;
}
