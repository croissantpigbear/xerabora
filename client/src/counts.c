/*
  [new file] [PS2] See counts.h.

  Which game a serial is: the images the client has scanned (games.c), and the
  serial = hash pairs of every game checked or played so far (console.c),
  looked up in RetroAchievements' list of hashes. How far the player is: the Web
  API's list of games played, and for the others the number of achievements
  from its list of all games. That is a handful of requests of some seconds,
  so a thread makes them, and the console is told to wait.
*/
#include "counts.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "console.h"
#include "games.h"
#include "log.h"
#include "platform.h"
#include "raweb.h"
#include "rc_consoles.h"

#define RECORD     16           /* bytes: the serial 12, got 2, total 2 */
#define PER_CHUNK  56           /* 896 bytes, as a chunk of a watch list */
#define ROWS_MAX   2048         /* the console's table */
#define PAGE       500          /* of the list of games played: the most the API gives */
#define PAGES_MAX  8
#define LIST_MAX   8192
#define FRESH_S    300
#define RETRY_S    30           /* after a failure */

struct row
{
    char serial[16];
    char hash[33];
    unsigned id, got, total;
};

/* The table in use, main thread only. */
static struct row *g_rows;
static int g_n;
static time_t g_at;             /* when it was made; 0: none, or out of date */
static volatile int g_changed;   /* counts_expire() since the thread began: what it makes is old too */
static time_t g_failed_at;
static const char *g_why = "";

/* The thread's: 0 idle, 1 running, 2 finished. While it is 1 the rest of this is
   the thread's alone. */
static volatile int g_state;
static struct row *g_new;
static int g_new_n, g_new_ok;
static const char *g_new_why;

static int by_serial(const void *a, const void *b)
{
    return strcmp(((const struct row *)a)->serial, ((const struct row *)b)->serial);
}

static int by_id(const void *a, const void *b)
{
    unsigned x = ((const struct raweb_game *)a)->id, y = ((const struct raweb_game *)b)->id;

    return x < y ? -1 : x > y;
}

static const struct raweb_game *find(const struct raweb_game *list, int n, unsigned id)
{
    struct raweb_game key;

    key.id = id;
    return n > 0 ? bsearch(&key, list, (size_t)n, sizeof(*list), by_id) : NULL;
}

static void work(void *arg)
{
    struct raweb_game *played = malloc(sizeof(*played) * PAGE * PAGES_MAX);
    struct raweb_game *all = malloc(sizeof(*all) * LIST_MAX);
    int nplayed = 0, nall = 0, page, i, n = 0;

    (void)arg;
    g_new_ok = 0;
    g_new_why = "RetroAchievements did not answer";
    if (played == NULL || all == NULL)
        goto done;

    if (!games_find_ids(g_new_n, &g_new[0].hash[0], &g_new[0].id, sizeof(*g_new)))
        goto done;
    for (page = 0; page < PAGES_MAX; page++) {
        int got = raweb_completion_page(played + nplayed, PAGE, page * PAGE);

        if (got < 0)
            goto done;          /* or games would show as not begun */
        nplayed += got;
        if (got < PAGE)
            break;
    }
    nall = raweb_console_games(RC_CONSOLE_PLAYSTATION_2, all, LIST_MAX);
    if (nall == 0)
        goto done;              /* or games not begun would be missing */
    qsort(played, (size_t)nplayed, sizeof(*played), by_id);
    qsort(all, (size_t)nall, sizeof(*all), by_id);

    for (i = 0; i < g_new_n; i++) {
        const struct raweb_game *p = find(played, nplayed, g_new[i].id), *a = find(all, nall, g_new[i].id);

        if (g_new[i].id == 0)
            continue;
        g_new[i].total = p != NULL && p->achievements > 0 ? p->achievements : a != NULL ? a->achievements : 0;
        g_new[i].got = p == NULL ? 0 : p->awarded > p->awarded_hardcore ? p->awarded : p->awarded_hardcore;
        if (g_new[i].total > 0)
            g_new[n++] = g_new[i];
    }
    qsort(g_new, (size_t)n, sizeof(*g_new), by_serial);
    for (i = 0, g_new_n = 0; i < n; i++)        /* a serial once */
        if (g_new_n == 0 || strcmp(g_new[g_new_n - 1].serial, g_new[i].serial) != 0)
            g_new[g_new_n++] = g_new[i];
    if (g_new_n > ROWS_MAX)
        g_new_n = ROWS_MAX;
    g_new_ok = 1;
done:
    free(played);
    free(all);
    g_state = 2;
}

static void add(void *arg, const char *serial, const char *hash, unsigned id)
{
    struct row *r;

    (void)arg;
    if (g_new == NULL || g_new_n >= LIST_MAX || serial[0] == '\0' || strlen(serial) > 11)
        return;
    r = &g_new[g_new_n++];
    memset(r, 0, sizeof(*r));
    snprintf(r->serial, sizeof(r->serial), "%s", serial);
    snprintf(r->hash, sizeof(r->hash), "%s", hash);
    r->id = id;
}

static void collect(void)
{
    if (g_state != 2)
        return;
    if (g_new_ok) {
        free(g_rows);
        g_rows = g_new;
        g_n = g_new_n;
        g_at = g_changed ? 0 : time(NULL);
        g_failed_at = 0;
        log_info("progress for the console's games list: %d games", g_n);
    } else {
        free(g_new);
        g_failed_at = time(NULL);
        g_why = g_new_why;
        log_warn("no progress for the console's games list: %s", g_why);
    }
    g_new = NULL;
    g_state = 0;
}

static void start(void)
{
    g_new = calloc(LIST_MAX, sizeof(*g_new));
    g_new_n = 0;
    g_changed = 0;
    games_each(add, NULL);              /* these first: their id is known */
    console_each_game(add, NULL);
    g_state = 1;
    if (g_new == NULL || platform_thread_spawn(work, NULL) != 0) {
        free(g_new);
        g_new = NULL;
        g_state = 0;
        g_failed_at = time(NULL);
        g_why = "out of memory";
    }
}

/* From the folder scan's thread as well: two words, each written whole. */
void counts_expire(void)
{
    g_changed = 1;
    g_at = 0;
}

int counts_busy(void)
{
    return g_state == 1;
}

size_t counts_answer(int index, char *buf, size_t size)
{
    int chunks, i, n;
    size_t at;

    collect();
    if (index == 0) {
        time_t now = time(NULL);

        if (!raweb_have_credentials())
            return (size_t)snprintf(buf, size, "RAN1 NO no Web API key");
        if (g_state == 0 && (g_at == 0 || now - g_at > FRESH_S) && (g_failed_at == 0 || now - g_failed_at > RETRY_S))
            start();
        if (g_state != 0)
            return (size_t)snprintf(buf, size, "RAN1 WAIT");
        if (g_rows == NULL)
            return (size_t)snprintf(buf, size, "RAN1 NO %s", g_why);
    }
    chunks = g_n > 0 ? (g_n + PER_CHUNK - 1) / PER_CHUNK : 1;
    if (g_rows == NULL || index < 0 || index >= chunks)
        return 0;
    n = g_n - index * PER_CHUNK < PER_CHUNK ? g_n - index * PER_CHUNK : PER_CHUNK;
    at = (size_t)snprintf(buf, size, "RAN1 OK %d %d %d\n", index, chunks, g_n);
    for (i = 0; i < n && at + RECORD <= size; i++, at += RECORD) {
        const struct row *r = &g_rows[index * PER_CHUNK + i];
        unsigned char *p = (unsigned char *)buf + at;

        memset(p, 0, RECORD);
        memcpy(p, r->serial, strlen(r->serial));
        p[12] = (unsigned char)r->got;
        p[13] = (unsigned char)(r->got >> 8);
        p[14] = (unsigned char)r->total;
        p[15] = (unsigned char)(r->total >> 8);
    }
    return at;
}
