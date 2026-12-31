#ifndef _WIN32
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#endif
#include "term.h"

#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <conio.h>
#include <fcntl.h>
#include <io.h>
#include <windows.h>

static HANDLE in, out;
static DWORD  old_in, old_out;
static int    tty, out_tty;

static void restore(void) {
    if (tty) SetConsoleMode(in, old_in);
    if (out_tty) SetConsoleMode(out, old_out);
}

void term_open(void) {
    in = GetStdHandle(STD_INPUT_HANDLE);
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    tty = GetConsoleMode(in, &old_in) != 0;
    out_tty = GetConsoleMode(out, &old_out) != 0;
    atexit(restore);
    _setmode(_fileno(stdout), _O_BINARY);
    if (tty) SetConsoleMode(in, 0);
    if (out_tty)
        SetConsoleMode(out, ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT |
                            ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}

int term_is_tty(void) { return tty; }

int term_read(int wait_ms) {
    if (tty) {
        if (!_kbhit() && wait_ms > 0) WaitForSingleObject(in, (DWORD)wait_ms);
        if (!_kbhit()) {
            /* Drop focus and mouse events, or the wait above never sleeps. */
            INPUT_RECORD r;
            DWORD n;
            if (PeekConsoleInputA(in, &r, 1, &n) && n) ReadConsoleInputA(in, &r, 1, &n);
            return -1;
        }
        int c = _getch();
        if (c == 0 || c == 0xe0) { /* arrow and function keys */
            _getch();
            return -1;
        }
        return c;
    }
    DWORD n = 0;
    if (GetFileType(in) == FILE_TYPE_PIPE) {
        if (!PeekNamedPipe(in, NULL, 0, NULL, &n, NULL)) return -2;
        if (n == 0) {
            if (wait_ms > 0) Sleep(1);
            return -1;
        }
    }
    unsigned char c;
    if (!ReadFile(in, &c, 1, &n, NULL) || n == 0) return -2;
    return c;
}

uint64_t term_now_us(void) {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (uint64_t)(t.QuadPart / f.QuadPart) * 1000000 +
           (uint64_t)(t.QuadPart % f.QuadPart) * 1000000 / (uint64_t)f.QuadPart;
}

#else
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static struct termios old;
static int tty;

static void restore(void) { tcsetattr(0, TCSANOW, &old); }

void term_open(void) {
    tty = isatty(0) && tcgetattr(0, &old) == 0;
    if (!tty) return;
    atexit(restore);
    struct termios raw = old;
    raw.c_iflag &= ~(tcflag_t)(ICRNL | IXON);
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(0, TCSANOW, &raw);
}

int term_is_tty(void) { return tty; }

int term_read(int wait_ms) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(0, &set);
    struct timeval tv = {wait_ms / 1000, wait_ms % 1000 * 1000};
    if (select(1, &set, NULL, NULL, &tv) <= 0) return -1;
    unsigned char c;
    return read(0, &c, 1) == 1 ? c : -2;
}

uint64_t term_now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}
#endif
