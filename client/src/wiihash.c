/*
  [WII] New in this fork: RetroAchievements hashes of Wii disc images: ISO, and WBFS (split
  into .wbfs, .wbf1, .wbf2... when over 4 GB), the way USB Loader GX
  keeps them. rcheevos hashes the disc; this presents a WBFS file to it
  as the disc it holds, reading blocks the file left out as zeros.

  A WBFS file can leave out parts of the disc that the hash covers (the
  update partition, unless the loader was told to install every
  partition), so its hash may not be one RetroAchievements knows. The
  client says so when it asks.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wiihash.h"
#include "console.h"
#include "platform.h"
#include "rc_consoles.h"
#include "rc_hash.h"
#include "raweb.h"

#define MAX_PARTS 10
#define WII_SECTORS_PER_DISC (143432u * 2) /* dual layer, 0x8000 each */

struct vdisc
{
    FILE *f[MAX_PARTS];
    unsigned long long start[MAX_PARTS + 1]; /* each part's place in the file */
    int parts;
    int wbfs;
    unsigned int hd_shift, wbfs_shift;
    unsigned long long info_at; /* the disc's info: header copy, then the block table */
    unsigned short *table;
    unsigned int table_n;
    long long pos;
};

static unsigned int be32(const unsigned char *p)
{
    return (unsigned int)p[0] << 24 | (unsigned int)p[1] << 16 | (unsigned int)p[2] << 8 | p[3];
}

static int ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    size_t i;

    if (n < e)
        return 0;
    for (i = 0; i < e; i++) {
        char c = s[n - e + i];

        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        if (c != ext[i])
            return 0;
    }
    return 1;
}

/* Reads n bytes at off of the whole (all parts together) file. */
static size_t raw_read(struct vdisc *d, unsigned long long off, void *buf, size_t n)
{
    size_t done = 0;
    int i;

    while (done < n) {
        for (i = 0; i < d->parts && off >= d->start[i + 1]; i++)
            ;
        if (i == d->parts)
            break;
        {
            size_t want = n - done;
            size_t got;

            if (off + want > d->start[i + 1])
                want = (size_t)(d->start[i + 1] - off);
#ifdef _WIN32
            _fseeki64(d->f[i], (long long)(off - d->start[i]), SEEK_SET);
#else
            fseeko(d->f[i], (off_t)(off - d->start[i]), SEEK_SET);
#endif
            got = fread((char *)buf + done, 1, want, d->f[i]);
            done += got;
            off += got;
            if (got < want)
                break;
        }
    }
    return done;
}

static unsigned long long file_size(FILE *f)
{
    long long n;

#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    n = _ftelli64(f);
#else
    fseeko(f, 0, SEEK_END);
    n = (long long)ftello(f);
#endif
    return n > 0 ? (unsigned long long)n : 0;
}

static void vclose(void *h)
{
    struct vdisc *d = (struct vdisc *)h;
    int i;

    if (d == NULL)
        return;
    for (i = 0; i < d->parts; i++)
        fclose(d->f[i]);
    free(d->table);
    free(d);
}

static void *vopen(const char *path)
{
    struct vdisc *d = (struct vdisc *)calloc(1, sizeof(*d));
    unsigned char h[12];
    char part[1100];
    int i;

    if (d == NULL)
        return NULL;
    d->f[0] = platform_fopen(path, "rb");
    if (d->f[0] == NULL) {
        free(d);
        return NULL;
    }
    d->parts = 1;
    d->start[1] = file_size(d->f[0]);

    if (!ends_with(path, ".wbfs"))
        return d;

    /* GAMEID.wbfs, GAMEID.wbf1, GAMEID.wbf2... */
    for (i = 1; i < MAX_PARTS; i++) {
        FILE *f;

        snprintf(part, sizeof(part), "%.*swbf%d", (int)(strlen(path) - 4), path, i);
        f = platform_fopen(part, "rb");
        if (f == NULL)
            break;
        d->f[d->parts] = f;
        d->start[d->parts + 1] = d->start[d->parts] + file_size(f);
        d->parts++;
    }

    if (raw_read(d, 0, h, sizeof(h)) != sizeof(h) || memcmp(h, "WBFS", 4) != 0 ||
        h[8] < 9 || h[8] > 16 || h[9] < 15 || h[9] > 30) {
        vclose(d);
        return NULL;
    }
    d->wbfs = 1;
    d->hd_shift = h[8];
    d->wbfs_shift = h[9];
    d->info_at = 1ull << d->hd_shift;
    d->table_n = (unsigned int)(((unsigned long long)WII_SECTORS_PER_DISC << 15) >> d->wbfs_shift);
    d->table = (unsigned short *)malloc((size_t)d->table_n * 2);
    if (d->table == NULL || raw_read(d, d->info_at + 0x100, d->table, (size_t)d->table_n * 2) != (size_t)d->table_n * 2) {
        vclose(d);
        return NULL;
    }
    for (i = 0; i < (int)d->table_n; i++) {
        const unsigned char *b = (const unsigned char *)&d->table[i];

        d->table[i] = (unsigned short)(b[0] << 8 | b[1]);
    }
    return d;
}

static void vseek(void *h, int64_t offset, int origin)
{
    struct vdisc *d = (struct vdisc *)h;
    long long size = d->wbfs ? (long long)d->table_n << d->wbfs_shift : (long long)d->start[d->parts];

    if (origin == SEEK_SET)
        d->pos = offset;
    else if (origin == SEEK_CUR)
        d->pos += offset;
    else
        d->pos = size + offset;
}

static int64_t vtell(void *h)
{
    return ((struct vdisc *)h)->pos;
}

static size_t vread(void *h, void *buffer, size_t n)
{
    struct vdisc *d = (struct vdisc *)h;
    size_t done = 0;

    if (d->pos < 0)
        return 0;
    if (!d->wbfs) {
        done = raw_read(d, (unsigned long long)d->pos, buffer, n);
        d->pos += (long long)done;
        return done;
    }
    while (done < n) {
        unsigned long long blk_size = 1ull << d->wbfs_shift;
        unsigned long long at = (unsigned long long)d->pos;
        unsigned long long blk = at >> d->wbfs_shift, in = at & (blk_size - 1);
        size_t want = n - done;

        if (blk >= d->table_n)
            break;
        if (want > blk_size - in)
            want = (size_t)(blk_size - in);
        if (d->table[blk] == 0)
            memset((char *)buffer + done, 0, want); /* left out of the file */
        else if (raw_read(d, ((unsigned long long)d->table[blk] << d->wbfs_shift) + in, (char *)buffer + done, want) != want)
            break;
        done += want;
        d->pos += (long long)want;
    }
    return done;
}

int wii_hash_file(const char *path, char hash[33], char id[7])
{
    rc_hash_iterator_t it;
    void *h;
    unsigned char hdr[8];
    int ok;

    hash[0] = '\0';
    id[0] = '\0';
    h = vopen(path);
    if (h == NULL)
        return 0;
    vseek(h, 0, SEEK_SET);
    ok = vread(h, hdr, 8) == 8;
    vclose(h);
    if (!ok)
        return 0;
    memcpy(id, hdr, 6);
    id[6] = '\0';
    if (be32(hdr) == 0)
        return 0;

    rc_hash_initialize_iterator(&it, path, NULL, 0);
    it.callbacks.filereader.open = vopen;
    it.callbacks.filereader.seek = vseek;
    it.callbacks.filereader.tell = vtell;
    it.callbacks.filereader.read = vread;
    it.callbacks.filereader.close = vclose;
    ok = rc_hash_generate(hash, RC_CONSOLE_WII, &it);
    rc_hash_destroy_iterator(&it);
    return ok;
}

/* ---- What RetroAchievements knows ------------------------------------- */

#define RA_WII 19
#define MAX_RA_GAMES 4000
#define MAX_HASHES 64

static struct raweb_game *g_ra_games;
static int g_ra_count = -1;

/* A title reduced to its words, lowercase, without "the", accents or
   punctuation, "&" as "and": "SUPER MARIO GALAXY" == "Super Mario
   Galaxy", "Last Story, The" == "The Last Story", "Pokémon" == "Pokemon". */
static void squash(const char *in, char *out, size_t size)
{
    char word[64];
    size_t n = 0, w = 0;
    const unsigned char *p = (const unsigned char *)in;

    for (;; p++) {
        int c = *p;

        if (c == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF) {       /* Latin-1 letters in UTF-8 */
            static const char base[] = "aaaaaaaceeeeiiiidnooooo/ouuuuyps"; /* for 0xE0..0xFF */
            int l = (p[1] & 0x3F) | 0x40;                       /* 0xC0..0xFF -> 0x40..0x7F */

            c = base[(l & 0x1F)];
            p++;
        } else if (c >= 'A' && c <= 'Z') {
            c += 32;
        } else if (c == '&') {
            c = 0;
            if (w == 0 && n + 3 < size) {
                memcpy(out + n, "and", 3);
                n += 3;
            }
        }
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            if (w + 1 < sizeof(word))
                word[w++] = (char)c;
            continue;
        }
        if (w > 0) {
            word[w] = '\0';
            if (strcmp(word, "the") != 0 && n + w < size) {
                memcpy(out + n, word, w);
                n += w;
            }
            w = 0;
        }
        if (*p == '\0')
            break;
    }
    out[n < size ? n : size - 1] = '\0';
}

/* A plain disc dump in RA's list: "Title (Region) (Languages) (Rev N)",
   not a translation, a patch or another file kind. */
static int plain_dump(const char *name)
{
    const char *p = strchr(name, '(');
    int group = 0;

    if (p == NULL)
        return 0;
    for (; p != NULL; p = strchr(p + 1, '(')) {
        const char *e = strchr(p, ')');
        size_t n;

        if (e == NULL)
            return 0;
        n = (size_t)(e - p - 1);
        if (group == 0) {
            group++;
            continue;                                   /* the region */
        }
        group++;
        if (n > 4 && strncmp(p + 1, "Rev ", 4) == 0)
            continue;
        {
            /* Languages: "En,Fr,Es" -- two letters each, commas between;
               more than one, so "(Pt)" on a translation does not pass. */
            size_t i;
            int ok = n >= 5 && (n + 1) % 3 == 0;

            for (i = 0; ok && i < n; i++) {
                char c = p[1 + i];

                if (i % 3 == 2)
                    ok = c == ',';
                else if (i % 3 == 0)
                    ok = c >= 'A' && c <= 'Z';
                else
                    ok = c >= 'a' && c <= 'z';
            }
            if (!ok)
                return 0;
        }
        if (strchr(e, '.') != NULL)
            return 0;
    }
    return strstr(name, ".wbfs") == NULL && strstr(name, ".iso") == NULL;
}

/* The list, asked for again when it did not come (raweb.c waits five
   minutes between tries). */
static int ra_games(void)
{
    if (g_ra_count <= 0) {
        if (g_ra_games == NULL)
            g_ra_games = (struct raweb_game *)calloc(MAX_RA_GAMES, sizeof(*g_ra_games));
        g_ra_count = g_ra_games != NULL ? raweb_console_games(RA_WII, g_ra_games, MAX_RA_GAMES) : 0;
    }
    return g_ra_count;
}

/* The game itself, not a subset or a hack, by any name RA joins with
   " | " (its regional titles). */
int wii_ra_find(const char *title, struct raweb_game *out)
{
    char want[128], have[128], part[96];
    int i;

    if (title == NULL || title[0] == '\0' || ra_games() <= 0)
        return 0;
    squash(title, want, sizeof(want));
    if (want[0] == '\0')
        return 0;
    for (i = 0; i < g_ra_count; i++) {
        const char *t = g_ra_games[i].title;

        if (t[0] == '~' || strstr(t, "[Subset") != NULL)
            continue;
        squash(t, have, sizeof(have));
        while (strcmp(have, want) != 0 && t != NULL) {
            const char *bar = strstr(t, " | ");

            snprintf(part, sizeof(part), "%.*s", bar != NULL ? (int)(bar - t) : (int)strlen(t), t);
            squash(part, have, sizeof(have));
            t = bar != NULL ? bar + 3 : NULL;
        }
        if (strcmp(have, want) == 0) {
            *out = g_ra_games[i];
            return 1;
        }
    }
    return 0;
}

int wii_ra_known(void)
{
    return g_ra_count > 0;
}

static unsigned ra_game_for(const char *title)
{
    char want[128], have[128];
    struct raweb_game g;
    int i;

    if (title == NULL || title[0] == '\0')
        return 0;
    if (wii_ra_find(title, &g))
        return g.id;
    ra_games();
    squash(title, want, sizeof(want));
    if (want[0] == '\0')
        return 0;
    for (i = 0; i < g_ra_count; i++) {
        squash(g_ra_games[i].title, have, sizeof(have));
        if (strcmp(have, want) == 0)
            return g_ra_games[i].id;
    }
    return 0;
}

static const char *region_of(char c)
{
    switch (c) {
        case 'E': case 'N': return "(USA";
        case 'J': return "(Japan";
        case 'K': case 'Q': case 'T': return "(Korea";
        case 'W': return "(Taiwan";
        default:  return "(Europe";
    }
}

/* RA's hash for this disc, found by title, region and revision when the
   image's own hash is not one RA knows (a WBFS without the update
   partition). 2: the image's hash is RA's; 1: picked; 0: no such game or
   no hash for this region; -1: RA did not answer (it limits how fast it
   is asked). */
static int ra_pick(const char *id, int rev, const char *title1, const char *title2,
                   const char *hash, char out[33], char label[96], char *why, size_t why_size)
{
    static char hashes[MAX_HASHES][33];
    static char names[MAX_HASHES][96];
    unsigned game = ra_game_for(title1);
    const char *region = region_of(id[3]);
    char want_rev[16];
    int n, i, pick = -1, picks = 0;

    if (game == 0)
        game = ra_game_for(title2);
    if (game == 0) {
        snprintf(why, why_size, "        RA has no Wii game titled \"%s\"%s%s%s\n", title2,
                 title1[0] ? " or \"" : "", title1, title1[0] ? "\"" : "");
        return 0;
    }
    /* RA answers 429 to more than a few requests a second: pace them,
       and wait longer after a refusal. */
    {
        int tries;

        n = 0;
        for (tries = 0; tries < 5 && n == 0; tries++) {
            platform_sleep_ms(tries == 0 ? 400 : 3000u * (unsigned)tries);
            n = raweb_game_hashes(game, hashes, names, MAX_HASHES);
        }
        if (n == 0)
            return -1;
    }
    for (i = 0; i < n; i++)
        if (strcmp(hashes[i], hash) == 0) {
            snprintf(label, 96, "%s", names[i]);
            return 2;
        }
    snprintf(want_rev, sizeof(want_rev), "(Rev %d)", rev);
    for (i = 0; i < n; i++) {
        int has_rev = strstr(names[i], "(Rev ") != NULL;

        if (strstr(names[i], region) == NULL || !plain_dump(names[i]))
            continue;
        if (rev == 0 ? has_rev : strstr(names[i], want_rev) == NULL)
            continue;
        pick = i;
        picks++;
    }
    if (picks != 1) {
        size_t at = (size_t)snprintf(why, why_size,
                                     "        RA's set (game %u) supports %s, not your disc (%s, revision %d):\n",
                                     game, picks ? "more than one disc like it" : "other versions", region + 1, rev);

        for (i = 0; i < n && at < why_size; i++)
            at += (size_t)snprintf(why + at, why_size - at, "          %s\n", names[i]);
        return 0;
    }
    snprintf(out, 33, "%s", hashes[pick]);
    snprintf(label, 96, "%s", names[pick]);
    return 1;
}

/* ---- Folders ---------------------------------------------------------- */

struct walk
{
    char dir[1100];
    int depth;
    int found;
    int web;
    char title[128]; /* from the game's folder, "Title [ID6]" */
};

/* The disc's own title and version, from its header. */
static void disc_title(const char *path, char *title, size_t size, int *rev)
{
    void *h = vopen(path);
    unsigned char b[0x60];

    title[0] = '\0';
    *rev = 0;
    if (h == NULL)
        return;
    vseek(h, 0, SEEK_SET);
    if (vread(h, b, sizeof(b)) == sizeof(b)) {
        *rev = b[7];
        snprintf(title, size, "%.64s", (const char *)b + 0x20);
    }
    vclose(h);
}

static void walk_entry(const char *name, void *arg)
{
    struct walk *w = (struct walk *)arg;
    char path[1200], hash[33], id[7];
    int is_dir = 0;
    unsigned long long size;
    long long mtime;

    if (name[0] == '.')
        return;
    snprintf(path, sizeof(path), "%.1000s/%.190s", w->dir, name);
    if (platform_stat(path, &is_dir, &size, &mtime) != 1)
        return;
    if (is_dir) {
        struct walk sub;
        const char *b = strrchr(name, '[');

        if (w->depth >= 2)
            return;
        sub = *w;
        snprintf(sub.dir, sizeof(sub.dir), "%.1090s", path);
        if (b != NULL && b > name) {
            snprintf(sub.title, sizeof(sub.title), "%.*s", (int)(b - name), name);
        }
        sub.depth++;
        sub.found = 0;
        platform_list_dir(sub.dir, walk_entry, &sub);
        w->found += sub.found;
        return;
    }
    if (!ends_with(name, ".wbfs") && !ends_with(name, ".iso"))
        return;
    if (wii_hash_file(path, hash, id)) {
        char title[96], ra[33], label[96], why[2048] = "";
        int rev, r = 0;

        disc_title(path, title, sizeof(title), &rev);
        if (w->web)
            r = ra_pick(id, rev, w->title, title, hash, ra, label, why, sizeof(why));
        if (r == 2) {
            printf("%s  %s  %s: RetroAchievements knows it (%s)\n", id, hash, name, label);
        } else if (r == 1) {
            printf("%s  %s  %s: not a hash RetroAchievements knows (the update partition\n"
                   "        is left out of the file, as USB Loader GX does by default); using RA's\n"
                   "        %s for %s\n", id, hash, name, ra, label);
            snprintf(hash, 33, "%s", ra);
        } else if (r < 0) {
            printf("%s  %s  %s: RetroAchievements did not answer; not checked (run again later)\n",
                   id, hash, name);
        } else {
            printf("%s  %s  %s%s\n%s", id, hash, name, w->web ? ": not matched" : "", why);
        }
        console_remember_game(id, hash);
        w->found++;
    } else {
        printf("%-6s  (no hash)                         %s\n", id[0] ? id : "?", name);
    }
}

int wii_hash_path(const char *path, int web)
{
    struct walk w;
    int is_dir = 0;
    unsigned long long size;
    long long mtime;

    if (platform_stat(path, &is_dir, &size, &mtime) != 1) {
        printf("not found: %s\n", path);
        return 1;
    }
    memset(&w, 0, sizeof(w));
    w.web = web;
    if (!web)
        printf("(no Web API key saved: hashes are not checked against RetroAchievements;\n"
               " pass --api-key KEY once to have them checked and fixed where they can be)\n");
    if (!is_dir) {
        const char *slash = strrchr(path, '/');
#ifdef _WIN32
        const char *bs = strrchr(path, '\\');

        if (bs != NULL && (slash == NULL || bs > slash))
            slash = bs;
#endif
        snprintf(w.dir, sizeof(w.dir), "%.*s", slash ? (int)(slash - path) : 1, slash ? path : ".");
        walk_entry(slash ? slash + 1 : path, &w);
    } else {
        snprintf(w.dir, sizeof(w.dir), "%s", path);
        platform_list_dir(path, walk_entry, &w);
    }
    printf("%d game%s hashed; the client remembers which hash goes with which game ID\n",
           w.found, w.found == 1 ? "" : "s");
    return w.found > 0 ? 0 : 1;
}

/* ---- Every Wii set, without a Wii -------------------------------------- */

#include "ra.h"
#include "watchlist.h"
#include "achwatch.h"


/* "USA, Europe, Japan (Rev 1)": the discs RA's plain dumps are of. */
static void regions(char (*names)[96], int n, char *out, size_t size)
{
    size_t at = 0;
    int i;

    out[0] = '\0';
    for (i = 0; i < n; i++) {
        const char *p = strchr(names[i], '('), *e;
        const char *rev = strstr(names[i], "(Rev ");
        char one[64];

        if (!plain_dump(names[i]) || p == NULL || (e = strchr(p, ')')) == NULL)
            continue;
        snprintf(one, sizeof(one), "%.*s%s%.*s", (int)(e - p - 1), p + 1, rev ? " " : "",
                 rev ? (int)(strchr(rev, ')') - rev + 1) : 0, rev ? rev : "");
        if (strstr(out, one) != NULL)
            continue;
        at += (size_t)snprintf(out + at, size - at, "%s%s", at ? "; " : "", one);
        if (at >= size)
            break;
    }
}

static int in_list(const char *ids, unsigned id)
{
    char one[16];

    if (ids == NULL)
        return 1;
    snprintf(one, sizeof(one), "%u", id);
    while (*ids) {
        size_t n = strcspn(ids, ",");

        if (n == strlen(one) && strncmp(ids, one, n) == 0)
            return 1;
        ids += n + (ids[n] == ',');
    }
    return 0;
}

int wii_survey(rc_client_t *client, const char *only_ids)
{
    static struct raweb_game rows[2048];
    static char hashes[MAX_HASHES][33], names[MAX_HASHES][96];
    static unsigned char list[64 * 1024];
    int n, i, done = 0;

    rc_client_set_spectator_mode_enabled(client, 1);
    n = raweb_console_games(RA_WII, rows, 2048);
    printf("id\ttitle\tachievements\treadable\tcannot\treasons\taddresses\tchains\tbytes_a_frame\tpackets\t"
           "list_bytes\tfits_agent\toutside_memory\tdiscs_supported\thash_used\texample\n");
    fflush(stdout);
    for (i = 0; i < n; i++) {
        struct watch_survey s;
        unsigned ids[512];
        const char *why[512];
        char reg[400], reasons[600] = "", fits[120] = "yes", example[800];
        int h, pick = -1, k, bad, compact, listlen, outside = 0;
        size_t at = 0;

        if (strstr(rows[i].title, "[Subset - ") != NULL || rows[i].achievements == 0 || !in_list(only_ids, rows[i].id))
            continue;
        h = 0;
        for (k = 0; k < 5 && h == 0; k++) {
            platform_sleep_ms(k == 0 ? 400 : 3000u * (unsigned)k);
            h = raweb_game_hashes(rows[i].id, hashes, names, MAX_HASHES);
        }
        if (h <= 0) {
            printf("%u\t%s\t%u\t\t\t(RA did not answer)\n", rows[i].id, rows[i].title, rows[i].achievements);
            fflush(stdout);
            continue;
        }
        for (k = 0; k < h && pick < 0; k++)
            if (plain_dump(names[k]) && strstr(names[k], "(USA") != NULL)
                pick = k;
        for (k = 0; k < h && pick < 0; k++)
            if (plain_dump(names[k]))
                pick = k;
        if (pick < 0)
            pick = 0;
        regions(names, h, reg, sizeof(reg));

        if (!ra_load_game(client, hashes[pick])) {
            printf("%u\t%s\t%u\t\t\t(set would not load)\t\t\t\t\t\t\t\t%s\t%s\n", rows[i].id, rows[i].title,
                   rows[i].achievements, reg, hashes[pick]);
            fflush(stdout);
            continue;
        }
        if (!watchlist_build(client)) {
            printf("%u\t%s\t%u\t\t\t(no watch list: %s)\t\t\t\t\t\t\t\t%s\t%s\n", rows[i].id, rows[i].title,
                   rows[i].achievements, watchlist_last_error(), reg, hashes[pick]);
            ra_unload_game(client);
            fflush(stdout);
            continue;
        }
        watchlist_survey(client, &s);
        bad = watchlist_unreadable(ids, why, 512);
        /* The reasons, each with how many achievements it stops. */
        for (k = 0; k < bad && k < 512; k++) {
            int j, seen = 0, count = 0;

            for (j = 0; j < k; j++)
                seen |= why[j] == why[k];
            if (seen)
                continue;
            for (j = k; j < bad && j < 512; j++)
                count += why[j] == why[k];
            at += (size_t)snprintf(reasons + at, sizeof(reasons) - at, "%s%s x%d", at ? "; " : "", why[k], count);
            if (at >= sizeof(reasons))
                break;
        }
        for (k = 0; k < watchlist_count(); k++) {
            unsigned a, sz, off;

            watchlist_entry_info(k, &a, &sz, &off);
            if (!((a + sz <= 0x01800000u) || (a >= 0x10000000u && a + sz <= 0x13600000u)))
                outside++;
        }
        {
            char ex[700] = "";

            if (bad > 0) {
                achwatch_describe(watchlist_unreadable_memref(0), ex, sizeof(ex));
                for (k = 0; ex[k]; k++)
                    if (ex[k] == '\t' || ex[k] == '\n')
                        ex[k] = ' ';
            }
            snprintf(example, sizeof(example), "%s%s%s", bad ? why[0] : "", bad ? ": " : "", ex);
        }
        compact = watchlist_compact_bytes();
        listlen = watchlist_serialize_wii(list, sizeof(list));
        if (watchlist_count() > WII_AGENT_ENTRIES)
            snprintf(fits, sizeof(fits), "no: %d addresses (max %d)", watchlist_count(), WII_AGENT_ENTRIES);
        else if (watchlist_node_count() > WII_AGENT_NODES)
            snprintf(fits, sizeof(fits), "no: %d chains (max %d)", watchlist_node_count(), WII_AGENT_NODES);
        else if (compact > WII_AGENT_SNAP)
            snprintf(fits, sizeof(fits), "no: %d bytes a frame (max %d)", compact, WII_AGENT_SNAP);
        else if (listlen <= 0 || WII_AGENT_NEEDS(listlen, watchlist_node_count(), watchlist_count()) > WII_AGENT_ROOM)
            snprintf(fits, sizeof(fits), "no: list %d bytes (max %d)", listlen, WII_AGENT_ROOM);
        printf("%u\t%s\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%d\t%d\t%s\t%d\t%s\t%s\t%s\n", rows[i].id, rows[i].title,
               s.achievements, s.achievements - bad, bad, reasons, watchlist_count(), watchlist_node_count(),
               compact, (compact + 1427) / 1428, listlen, fits, outside, reg, hashes[pick], example);
        fflush(stdout);
        ra_unload_game(client);
        done++;
    }
    fprintf(stderr, "%d Wii sets surveyed\n", done);
    return done > 0 ? 0 : 1;
}

/* ---- For the setup page ------------------------------------------------ */

void *wii_disc_open(const char *path)
{
    return vopen(path);
}

void wii_disc_close(void *h)
{
    vclose(h);
}

size_t wii_disc_read(void *h, unsigned long long off, void *buf, size_t n)
{
    vseek(h, (int64_t)off, SEEK_SET);
    return vread(h, buf, n);
}

int wii_disc_present(void *h, unsigned long long off, unsigned long long len)
{
    struct vdisc *d = (struct vdisc *)h;
    unsigned long long b, last;

    if (!d->wbfs)
        return off < d->start[d->parts];
    if (len == 0)
        return 0;
    last = (off + len - 1) >> d->wbfs_shift;
    for (b = off >> d->wbfs_shift; b <= last && b < d->table_n; b++)
        if (d->table[b] != 0)
            return 1;
    return 0;
}

int wii_disc_is_wbfs(void *h)
{
    return ((struct vdisc *)h)->wbfs;
}

int wii_ra_check(const char *id, int rev, const char *title1, const char *title2, const char *hash,
                 char out[33], char label[96], unsigned *game, char *supported, size_t size)
{
    static char hashes[MAX_HASHES][33];
    static char names[MAX_HASHES][96];
    const char *region = region_of(id[3]);
    char want_rev[16];
    int n = 0, i, tries, pick = -1, picks = 0;

    supported[0] = '\0';
    label[0] = '\0';
    out[0] = '\0';
    *game = ra_game_for(title1);
    if (*game == 0)
        *game = ra_game_for(title2);
    if (*game == 0)
        return g_ra_count <= 0 ? -1 : -2;
    for (tries = 0; tries < 5 && n == 0; tries++) {
        platform_sleep_ms(tries == 0 ? 400 : 3000u * (unsigned)tries);
        n = raweb_game_hashes(*game, hashes, names, MAX_HASHES);
    }
    if (n == 0)
        return -1;
    regions(names, n, supported, size);
    for (i = 0; i < n; i++)
        if (strcmp(hashes[i], hash) == 0) {
            snprintf(out, 33, "%.32s", hashes[i]);
            snprintf(label, 96, "%s", names[i]);
            return 2;
        }
    snprintf(want_rev, sizeof(want_rev), "(Rev %d)", rev);
    for (i = 0; i < n; i++) {
        int has_rev = strstr(names[i], "(Rev ") != NULL;

        if (strstr(names[i], region) == NULL || !plain_dump(names[i]))
            continue;
        if (rev == 0 ? has_rev : strstr(names[i], want_rev) == NULL)
            continue;
        pick = i;
        picks++;
    }
    if (picks != 1)
        return 0;
    snprintf(out, 33, "%s", hashes[pick]);
    snprintf(label, 96, "%s", names[pick]);
    return 1;
}

const char *wii_ra_title(unsigned game)
{
    int i;

    for (i = 0; i < g_ra_count; i++)
        if (g_ra_games[i].id == game)
            return g_ra_games[i].title;
    return "";
}
