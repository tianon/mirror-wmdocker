#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <glib.h>
#include <assert.h>
#include <signal.h>
#include <stdlib.h>
#include "version.h"

char *display_string = NULL;
Window win = None, root = None;
Display *display = NULL;
int width = 0, height = 0; /* excluding the border. sum of all child apps */
GSList *windows = NULL;
Atom systray_prop = None;
int border = 1; /* blank area around icons. must be > 0 */
gboolean exit_app = FALSE;
int ignore_configure = 0; /* number of config events i generated, ignore em */
gboolean horizontal = TRUE; /* layout direction */

typedef struct
{
  Window id;
  int x, y;
  guint w, h;
} TrayWindow;

gboolean error;
int window_error_handler(Display *d, XErrorEvent *e)
{
  d=d;e=e;
  if (e->error_code == BadWindow)
    error = TRUE;
  else {
    g_printerr("X ERROR NOT BAD WINDOW!\n");
    abort();
  }
  return 0;
}


void signal_handler(int signal)
{
  switch (signal)
  {
  case SIGSEGV:
  case SIGPIPE:
  case SIGFPE:
    abort();
    
  case SIGTERM:
  case SIGINT:
  case SIGHUP:
    exit_app = TRUE;
  }
}


void parseCmdLine(int argc, char **argv)
{
  int i;
  gboolean help = FALSE;
  
  for (i = 1; i < argc; i++) {
    if (0 == strcasecmp(argv[i], "-display")) {
      ++i;
      if (i < argc) {
        display_string = argv[i];
      } else { /* argument doesn't exist */
        g_printerr("-display requires a parameter\n");
        help = TRUE;
      }
    } else if (0 == strcasecmp(argv[i], "-vertical")) {
      horizontal = FALSE;
    } else if (0 == strcasecmp(argv[i], "-border")) {
      ++i;
      if (i < argc) {
        int b = atoi(argv[i]);
        if (b > 0) {
          border = b;
        } else {
          g_printerr("-border must be a value greater than 0\n");
          help = TRUE;
        }
      } else { /* argument doesn't exist */
        g_printerr("-border requires a parameter\n");
        help = TRUE;
      }
    } else {
      if (argv[i][0] == '-')
        help = TRUE;
    }


    if (help) {
      /* show usage help */
      g_print("%s - version %s\n", argv[0], VERSION);
      g_print("Copyright 2003, Ben Jansens <ben@orodu.net>\n\n");
      g_print("Usage: %s [OPTIONS]\n\n", argv[0]);
      g_print("Options:\n");
      g_print("  -help         Show this help.\n");
      g_print("  -display      The X display to connect to.\n");
      g_print("  -border       The width of the border to put around the\n"
              "                system tray icons. Defaults to 1.\n");
      g_print("  -vertical     Line up the icons vertically. Defaults to\n"
              "                horizontally.\n");
      exit(1);
    }
  }
}

void createWindow()
{
  XWMHints hints;

  assert(border > 0); /* the border must be > 0 ! */
  
  win = XCreateSimpleWindow(display, root, -1, -1,
                            border * 2, border * 2, 0, 0, 0);
  assert(win);

  hints.flags = StateHint;
  hints.initial_state = WithdrawnState;
  XSetWMHints(display, win, &hints);

  XMapWindow(display, win);
  XSync(display, False);
  XSetWindowBackgroundPixmap(display, win, ParentRelative);
  XClearWindow(display, win);
}


void configureSystrayWindow(TrayWindow *traywin)
{
    XEvent e;

    e.type = ConfigureNotify;
    e.xconfigure.display = display;
    e.xconfigure.event = traywin->id;
    e.xconfigure.window = traywin->id;
    e.xconfigure.x = traywin->x;
    e.xconfigure.y = traywin->y;
    e.xconfigure.width = traywin->w;
    e.xconfigure.height = traywin->h;
    e.xconfigure.border_width = 0;
    e.xconfigure.above = win;
    e.xconfigure.override_redirect = False;

    XSendEvent(display, traywin->id, False, StructureNotifyMask, &e);
}


void configureSystrayWindows()
{
  GSList *it;
  
  for (it = windows; it != NULL; it = g_slist_next(it))
    configureSystrayWindow(it->data);
}


void resetSystrayWindows()
{
  GSList *it;
  
  for (it = windows; it != NULL; it = g_slist_next(it)) {
    TrayWindow *traywin = it->data;
    XUnmapWindow(display, traywin->id);
    XMapWindow(display, traywin->id);
    ignore_configure+=2;
  }
}


void repositionSystrayWindows()
{
  int x = border, y = border;
  GSList *it;
  
  for (it = windows; it != NULL; it = g_slist_next(it)) {
    TrayWindow *traywin = it->data;
    traywin->x = x;
    traywin->y = y;
    XMoveWindow(display, traywin->id, x, y);
    x += traywin->w;
  }
  configureSystrayWindows();
}


void fixGeometry()
{
  GSList *it;
  
  /* find the proper width and height */
  width = 0;
  height = 0;
  for (it = windows; it != NULL; it = g_slist_next(it)) {
    TrayWindow *traywin = it->data;
    if (horizontal) {
      width += traywin->w;
      if (traywin->h > height)
        height = traywin->h;
    } else {
      height += traywin->h;
      if (traywin->w > width)
        width = traywin->w;
    }
  }

  XResizeWindow(display, win, width + border * 2, height + border * 2);
  /* flush before clearing, otherwise the clear isn't effective. */
  XFlush(display);
  /* make sure the new child will get the right stuff in its background for
     ParentRelative. */
  XClearWindow(display, win);
  ignore_configure++;
}


void addSystrayWindow(Window traywin_id)
{
  TrayWindow *traywin = NULL;
  XErrorHandler old;
  XEvent e;
  int trayx = border + (horizontal ? width : 0),
      trayy = border + (horizontal ? 0 : height);
  
  /* reparent it to us (if it exists) */
  error = FALSE;
  old = XSetErrorHandler(window_error_handler);
  XReparentWindow(display, traywin_id, win, trayx, trayy);
  XSync(display, False);
  XSetErrorHandler(old);
  if (error) /* the window doesn't exist */
    return;

  /* add it to our list */
  traywin = g_new0(TrayWindow, 1);
  traywin->id = traywin_id;
  traywin->x = trayx;
  traywin->y = trayy;
  traywin->w = 24;
  traywin->h = 24;
  windows = g_slist_append(windows, traywin);

  /* size the systray app window */
  XResizeWindow(display, traywin_id, traywin->w, traywin->h);

  /* resize our window so that the new window can fit in it */
  fixGeometry();

  /* show the window */
  XMapRaised(display, traywin_id);
  ignore_configure++;
}


void removeSystrayWindow(GSList *node)
{
  XErrorHandler old;
  TrayWindow *traywin = node->data;
  Window traywin_id = traywin->id;

  /* remove it from our list */
  g_free(node->data);
  windows = g_slist_remove_link(windows, node);

  /* reparent it to root */
  error = FALSE;
  old = XSetErrorHandler(window_error_handler);
  XReparentWindow(display, traywin_id, root, 0, 0);
  XSync(display, False);
  XSetErrorHandler(old);
  if (!error)
    ignore_configure++;
}

/*
  the Returned value must be XFree'd!!
*/
unsigned char *updateSystrayWindows()
{
  Window *val = NULL;      /* value alloc'd in Xlib, must be XFree()d */
  Atom ret_type;
  int ret_size;
  unsigned long ret_bytes;
  int result;
  unsigned long nelements = (unsigned) -1; /* read as many as we can */
  unsigned long maxread = nelements;

  /* try get the first element */
  result = XGetWindowProperty(display, root, systray_prop, 0l, 1l, False,
                              AnyPropertyType, &ret_type, &ret_size,
                              &nelements, &ret_bytes, (guchar **)&val);
  if (! (result == Success && ret_type == XA_WINDOW &&
         ret_size == sizeof(Window)*8 && nelements > 0)) {
    XFree(val);
    nelements = 0;
  } else {
    /* we didn't the whole property's value, more to get */
    if (! (ret_bytes == 0 || maxread <= nelements)) {
      int remain;
      
      /* get the entire property since it is larger than one element long */
      XFree(val);
      /*
        the number of longs that need to be retreived to get the property's
        entire value. The last + 1 is the first long that we retrieved above.
      */
      remain = (ret_bytes - 1)/sizeof(long) + 1 + 1;
      /* dont get more than the max */
      if (remain > sizeof(Window) * (signed)maxread)
        remain = sizeof(Window) * (signed)maxread;
      result = XGetWindowProperty(display, root, systray_prop, 0l, remain,
                                  False, XA_WINDOW, &ret_type, &ret_size,
                                  &nelements, &ret_bytes, (guchar **)&val);
      /*
        If the property has changed type/size, or has grown since our first
        read of it, then stop here and try again. If it shrank, then this will
        still work.
      */
      if (!(result == Success && ret_type == XA_WINDOW &&
            ret_size == sizeof(Window)*8 && ret_bytes == 0))
        return updateSystrayWindows();
    }
  }

  /*
    val is now a list of windows, and nelements is how many windows are in
    the list.
  */

  /* add new windows to our list */
  {
    int i;
    GSList *it;
    for (i = 0; i < nelements; ++i) {
      for (it = windows; it != NULL; it = g_slist_next(it)) {
        TrayWindow *traywin = it->data;
        if (traywin->id == val[i])
          break;
      }
      if (!it)
        addSystrayWindow(val[i]);
    }
  }

  /* remove windows from our list that no longer exist in the property */
  {
    int i;
    GSList *it, *next;
    gboolean removed = FALSE; /* were any removed? */
    
    for (it = windows; it != NULL;) {
      gboolean exists = FALSE;
      for (i = 0; i < nelements; ++i) {
        TrayWindow *traywin = it->data;
        if (traywin->id == val[i]) {
          exists = TRUE;
          break;
        }
      }
      next = g_slist_next(it);
      if (!exists) {
        removeSystrayWindow(it);
        removed =TRUE;
      }
      it = next;
    }

    if (removed) {
      /* at least one tray app was removed, so reorganize 'em all and resize*/
      repositionSystrayWindows();
      fixGeometry();
    }
  }
}

void eventLoop()
{
  XEvent e;
  
  while (!exit_app) {
    while (XPending(display)) {
      XNextEvent(display, &e);
      switch (e.type)
      {
      case PropertyNotify:
        /* systray window list has changed? */
        if (e.xproperty.atom == systray_prop)
          updateSystrayWindows();
        break;
      case ConfigureNotify:
        if (ignore_configure) {
          ignore_configure--;
          break;
        }
        resetSystrayWindows();
        break;
      default:
        break;
      }
    }
    usleep(500000);
  }

  /* remove/unparent all the windows */
  while (windows) {
    /* do the remove here explicitly, cuz the event handler isn't going to
       happen anymore. */
    removeSystrayWindow(windows);
  }
}

int main(int argc, char **argv)
{
  struct sigaction act;
  
  parseCmdLine(argc, argv);

  display = XOpenDisplay(display_string);
  if (!display) {
    g_printerr("Unable to open Display %s. Exiting.\n",
               DisplayString(display_string));
  }

  systray_prop = XInternAtom(display, "_KDE_NET_SYSTEM_TRAY_WINDOWS", False);
  assert(systray_prop);

  root = RootWindow(display, DefaultScreen(display));
  assert(root);

  createWindow();

  act.sa_handler = signal_handler;
/*  act.sa_mask = sigset_t();*/
  act.sa_flags = 0;
  sigaction(SIGSEGV, &act, NULL);
  sigaction(SIGPIPE, &act, NULL);
  sigaction(SIGFPE, &act, NULL);
  sigaction(SIGTERM, &act, NULL);
  sigaction(SIGINT, &act, NULL);
  sigaction(SIGHUP, &act, NULL);

  XSelectInput(display, root, PropertyChangeMask);
  updateSystrayWindows();

  ignore_configure = 0;
  XSelectInput(display, win, StructureNotifyMask);
  
  eventLoop();

  XCloseDisplay(display);
}
