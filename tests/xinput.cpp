// Scripted keyboard and mouse for the game window (tests): sends X events straight to it
// (XSendEvent), so no xdotool is needed. Run the game with PVC_DUMP_INPUT=1 (dump runs
// otherwise ignore input). The script comes on stdin, one command a line:
//   wait MS           sleep
//   down KEY | up KEY | tap KEY   a key by its X keysym name (w, space, F9, Shift_L...)
//   drag DX DY STEPS  hold the left button at the window's middle and move by DX,DY in STEPS moves
//   click X Y         move the pointer to X,Y (window pixels) and click the left button there
// Build: g++ -O2 tests/xinput.cpp -o /tmp/xinput -lX11
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <unistd.h>

static Window findWin(Display *d, Window w) {
  char *name = nullptr;
  if (XFetchName(d, w, &name) && name) {
    const bool hit = strncmp(name, "PVC", 3) == 0;
    XFree(name);
    if (hit) return w;
  }
  Window root, parent, *kids = nullptr; unsigned n = 0;
  if (!XQueryTree(d, w, &root, &parent, &kids, &n)) return 0;
  Window found = 0;
  for (unsigned k = 0; k < n && !found; ++k) found = findWin(d, kids[k]);
  if (kids) XFree(kids);
  return found;
}

int main() {
  Display *d = XOpenDisplay(nullptr);
  if (!d) { fprintf(stderr, "xinput: no display\n"); return 1; }
  Window w = 0;
  for (int t = 0; t < 600 && !w; ++t) { w = findWin(d, DefaultRootWindow(d)); if (!w) usleep(100000); }
  if (!w) { fprintf(stderr, "xinput: no PVC window\n"); return 1; }
  XWindowAttributes wa; XGetWindowAttributes(d, w, &wa);
  const int cx = wa.width / 2, cy = wa.height / 2;
  auto key = [&](const char *name, bool down) {
    KeySym ks = XStringToKeysym(name);
    XEvent e{}; e.xkey.type = down ? KeyPress : KeyRelease; e.xkey.display = d; e.xkey.window = w;
    e.xkey.root = DefaultRootWindow(d); e.xkey.same_screen = True; e.xkey.keycode = XKeysymToKeycode(d, ks);
    XSendEvent(d, w, True, down ? KeyPressMask : KeyReleaseMask, &e); XFlush(d);
  };
  auto button = [&](int x, int y, bool down) {
    XEvent e{}; e.xbutton.type = down ? ButtonPress : ButtonRelease; e.xbutton.display = d; e.xbutton.window = w;
    e.xbutton.root = DefaultRootWindow(d); e.xbutton.same_screen = True; e.xbutton.button = Button1; e.xbutton.x = x; e.xbutton.y = y;
    XSendEvent(d, w, True, down ? ButtonPressMask : ButtonReleaseMask, &e); XFlush(d);
  };
  auto motion = [&](int x, int y) {
    XEvent e{}; e.xmotion.type = MotionNotify; e.xmotion.display = d; e.xmotion.window = w;
    e.xmotion.root = DefaultRootWindow(d); e.xmotion.same_screen = True; e.xmotion.x = x; e.xmotion.y = y;
    XSendEvent(d, w, True, PointerMotionMask, &e); XFlush(d);
  };
  char line[256];
  while (fgets(line, sizeof line, stdin)) {
    char cmd[32] = {}, arg[64] = {}; int a = 0, b = 0, c = 1;
    if (sscanf(line, "%31s", cmd) != 1) continue;
    if (!strcmp(cmd, "wait") && sscanf(line, "%*s %d", &a) == 1) usleep(useconds_t(a) * 1000);
    else if (!strcmp(cmd, "down") && sscanf(line, "%*s %63s", arg) == 1) key(arg, true);
    else if (!strcmp(cmd, "up") && sscanf(line, "%*s %63s", arg) == 1) key(arg, false);
    else if (!strcmp(cmd, "tap") && sscanf(line, "%*s %63s", arg) == 1) { key(arg, true); usleep(60000); key(arg, false); }
    else if (!strcmp(cmd, "drag") && sscanf(line, "%*s %d %d %d", &a, &b, &c) >= 2) {
      button(cx, cy, true);
      for (int k = 1; k <= c; ++k) { motion(cx + a * k / c, cy + b * k / c); usleep(16000); }
      button(cx + a, cy + b, false);
    }
    else if (!strcmp(cmd, "click") && sscanf(line, "%*s %d %d", &a, &b) == 2) {
      motion(a, b); usleep(80000); button(a, b, true); usleep(80000); button(a, b, false);
    }
    printf("xinput: %s", line); fflush(stdout);
  }
  XCloseDisplay(d);
}
