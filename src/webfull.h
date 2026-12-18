/* The browser app over the whole TV, and the square button that switches it. See webfull.c. */
#ifndef PS5TM_WEBFULL_H
#define PS5TM_WEBFULL_H

#include <stddef.h>
#include <stdint.h>

/* Opens url (an address of this app's page that carries t=<token>) in the console's browser through the menu's own link: full 1 over the whole
   TV, 0 as the usual card with the browser's title bar. Where the menu allows it, the square button switches between the two. 0 = asked. When
   only the square button is missing, the window opens the console's own way (ps5tm_open_ui), and once the page is there the button is looked
   for again; found then, the page is opened anew with it. Below 0 nothing was opened and the menu is as before: -ENOTSUP the menu of this
   firmware looks different, -EBUSY the page is being opened right now, -EALREADY it is open and only the sizes are still to be put back (or
   the square button looked for), -EAGAIN another task of the app holds the lock it needs, anything else the console refused. */
int ps5tm_webfull_open(const char *url, unsigned long long token, int full);

/* The page was asked for with this query (assets.c): the menu has read the sizes by then, they are put back. */
void ps5tm_webfull_page_seen(const char *query);

/* The app is about to end: puts the sizes back now, starts no change any more, and waits: a second at most for the sizes, but always until
   the menu runs freely. The menu ends with a program that ends while it holds it. */
void ps5tm_webfull_shutdown(void);

/* 1 while the menu is held: whoever ends the process waits for it. For a signal handler, too. */
int ps5tm_webfull_held(void);

/* The process ends without ps5tm_webfull_shutdown (main.c on_stop_alarm, fan.c): from here on nothing takes the menu any more, not even to
   put the sizes back. Call it first, then ask ps5tm_webfull_held: who took the menu just before is seen there. For a signal handler, too. */
void ps5tm_webfull_forbid(void);

/* One place of the menu to change: len bytes at address at. */
typedef struct {
  uint64_t at;
  uint8_t  len, from[104], to[104];
} ps5tm_webfull_edit_t;

#ifdef PS5TM_HOST_TEST
/* the console, played by the test (test/webfull) */
int  webfull_menu_pid(void);
int  webfull_menu_heap(int pid, uint64_t *start, uint64_t *end);
int  webfull_menu_read(int pid, uint64_t at, void *out, size_t len);
int  webfull_lock(int wait_ms);
void webfull_unlock(void);
int  webfull_identity(int who);
int  webfull_trace_attach(int pid);
int  webfull_trace_continue(int pid, int sig);
int  webfull_trace_detach(int pid);
int  webfull_trace_wait(int pid, int *sig);
int  webfull_trace_copy(int write, int pid, uint64_t at, void *data, size_t len);
int  webfull_open_link(const char *uri);
int  webfull_open_plain(const char *url);
void webfull_test_reset(void);
void webfull_test_wait(void);          /* until the sizes are put back */
#endif

#endif
