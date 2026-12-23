/*
  [new file] [PS2] See image.h.

  ZSO and CSO are the same container. A header of 24 bytes: the name, four
  bytes ("ZISO" or, from some tools, "ZSO" and a zero; "CISO"), its size (32
  bits, often 0), the size of the disc (64), of a block (32), the version, the
  alignment. Then a table with where each block starts, 32 bits, one more than
  there are blocks; shifted left by the alignment it is a place in the file.
  The top bit marks a block stored as it is. Others are LZ4 (ZSO) or raw
  deflate (CSO). What follows a block up to the next may be padding.

  The table of a DVD is 9 MB, and of the disc only a few megabytes are read, so
  it is looked at block by block rather than loaded.
*/
#include "image.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "rc_consoles.h"
#include "rc_hash.h"

#ifdef _WIN32
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
#define fseek64 fseeko
#define ftell64 ftello
#endif

#define SECTOR    2048
#define HEADER    24
#define BLOCK_MAX (1u << 20)

struct image
{
    FILE *f;
    int kind;                   /* 0 plain, 'Z', 'C' */
    unsigned long long size;
    uint32_t block;
    unsigned align;
    unsigned char *raw, *data;  /* a block as it is in the file, and unpacked */
    size_t raw_size;
    unsigned long long have;    /* the block in data; ~0: none */
};

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- LZ4, one block ------------------------------------------------------

   Returns how many bytes came out; the caller knows how many it should be, and
   stopping there leaves any padding alone. 0 for what is not LZ4. */
static size_t unlz4(const unsigned char *in, size_t n, unsigned char *out, size_t cap)
{
    size_t i = 0, o = 0;

    while (i < n && o < cap) {
        unsigned token = in[i++];
        size_t len = token >> 4, from;

        if (len == 15) {
            unsigned b;

            do {
                if (i >= n)
                    return 0;
                b = in[i++];
                len += b;
            } while (b == 255);
        }
        if (len > n - i || len > cap - o)
            return 0;
        memcpy(out + o, in + i, len);
        i += len;
        o += len;
        if (o == cap || i >= n)
            break;                      /* a block ends with bytes as they are */

        if (n - i < 2)
            return 0;
        from = in[i] | (size_t)in[i + 1] << 8;
        i += 2;
        if (from == 0 || from > o)
            return 0;
        len = token & 15;
        if (len == 15) {
            unsigned b;

            do {
                if (i >= n)
                    return 0;
                b = in[i++];
                len += b;
            } while (b == 255);
        }
        len += 4;
        if (len > cap - o)
            return 0;
        for (; len > 0; len--, o++)     /* byte by byte: the two may overlap */
            out[o] = out[o - from];
    }
    return o;
}

/* ---- Deflate, raw (RFC 1951) ---------------------------------------------- */

struct bits
{
    const unsigned char *in;
    size_t n, at;
    uint32_t hold;
    int count, bad;
};

static unsigned take(struct bits *b, int want)
{
    unsigned v;

    while (b->count < want) {
        if (b->at >= b->n) {
            b->bad = 1;
            return 0;
        }
        b->hold |= (uint32_t)b->in[b->at++] << b->count;
        b->count += 8;
    }
    v = b->hold & ((1u << want) - 1);
    b->hold >>= want;
    b->count -= want;
    return v;
}

struct codes
{
    uint16_t count[16];         /* codes of each length */
    uint16_t symbol[288];       /* in order of their codes */
};

/* Returns 0 when the lengths ask for more codes than there are. */
static int make_codes(struct codes *c, const unsigned char *len, int n)
{
    int i, left = 1;
    uint16_t at[16];

    memset(c->count, 0, sizeof(c->count));
    for (i = 0; i < n; i++)
        c->count[len[i]]++;
    c->count[0] = 0;
    at[1] = 0;
    for (i = 1; i < 16; i++) {
        left = left * 2 - c->count[i];
        if (left < 0)
            return 0;
        if (i < 15)
            at[i + 1] = (uint16_t)(at[i] + c->count[i]);
    }
    for (i = 0; i < n; i++)
        if (len[i] != 0)
            c->symbol[at[len[i]]++] = (uint16_t)i;
    return 1;
}

static int next_symbol(struct bits *b, const struct codes *c)
{
    int code = 0, first = 0, index = 0, len;

    for (len = 1; len < 16; len++) {
        code |= (int)take(b, 1);
        if (b->bad)
            return -1;
        if (code - c->count[len] < first)
            return c->symbol[index + (code - first)];
        index += c->count[len];
        first = (first + c->count[len]) * 2;
        code *= 2;
    }
    return -1;
}

static size_t inflate_raw(const unsigned char *in, size_t n, unsigned char *out, size_t cap)
{
    static const uint16_t len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t len_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    struct bits b = {in, n, 0, 0, 0, 0};
    size_t o = 0;
    int last = 0;

    while (!last && o < cap) {
        struct codes lit, dist;
        unsigned char len[320];
        unsigned type;
        int i, nlit = 288, ndist = 30;

        last = (int)take(&b, 1);
        type = take(&b, 2);
        if (b.bad || type == 3)
            return 0;

        if (type == 0) {                /* stored */
            size_t k;

            b.at -= (size_t)(b.count / 8);
            b.hold = 0;
            b.count = 0;
            if (b.n - b.at < 4)
                return 0;
            k = b.in[b.at] | (size_t)b.in[b.at + 1] << 8;
            b.at += 4;
            if (k > b.n - b.at || k > cap - o)
                return 0;
            memcpy(out + o, b.in + b.at, k);
            b.at += k;
            o += k;
            continue;
        }

        if (type == 1) {                /* the codes everybody knows */
            memset(len, 8, 144);
            memset(len + 144, 9, 112);
            memset(len + 256, 7, 24);
            memset(len + 280, 8, 8);
            memset(len + 288, 5, 30);
        } else {
            struct codes c;
            int nlen;

            nlit = (int)take(&b, 5) + 257;
            ndist = (int)take(&b, 5) + 1;
            nlen = (int)take(&b, 4) + 4;
            if (b.bad || nlit > 286 || ndist > 30)
                return 0;
            memset(len, 0, 19);
            for (i = 0; i < nlen; i++)
                len[order[i]] = (unsigned char)take(&b, 3);
            if (b.bad || !make_codes(&c, len, 19))
                return 0;
            for (i = 0; i < nlit + ndist;) {
                int s = next_symbol(&b, &c), times = 1, what = s;

                if (s < 0)
                    return 0;
                if (s == 16) {
                    if (i == 0)
                        return 0;
                    what = len[i - 1];
                    times = 3 + (int)take(&b, 2);
                } else if (s == 17) {
                    what = 0;
                    times = 3 + (int)take(&b, 3);
                } else if (s == 18) {
                    what = 0;
                    times = 11 + (int)take(&b, 7);
                }
                if (b.bad || i + times > nlit + ndist)
                    return 0;
                while (times-- > 0)
                    len[i++] = (unsigned char)what;
            }
        }
        if (!make_codes(&lit, len, nlit) || !make_codes(&dist, len + nlit, ndist))
            return 0;

        while (o < cap) {
            int s = next_symbol(&b, &lit);
            size_t l, d;

            if (s < 0)
                return 0;
            if (s < 256) {
                out[o++] = (unsigned char)s;
                continue;
            }
            if (s == 256)
                break;
            s -= 257;
            if (s >= 29)
                return 0;
            l = len_base[s] + take(&b, len_more[s]);
            s = next_symbol(&b, &dist);
            if (s < 0 || s >= 30)
                return 0;
            d = dist_base[s] + (size_t)take(&b, s < 4 ? 0 : s / 2 - 1);
            if (b.bad || d > o || l > cap - o)
                return 0;
            for (; l > 0; l--, o++)
                out[o] = out[o - d];
        }
    }
    return o;
}

/* ---- The image ------------------------------------------------------------ */

struct image *image_open(const char *path)
{
    unsigned char h[HEADER];
    struct image *im = calloc(1, sizeof(*im));

    if (im == NULL)
        return NULL;
    im->have = ~0ULL;
    im->f = platform_fopen(path, "rb");
    if (im->f == NULL || fread(h, 1, sizeof(h), im->f) != sizeof(h))
        goto fail;

    if (memcmp(h, "ZISO", 4) == 0 || memcmp(h, "ZSO", 4) == 0)
        im->kind = 'Z';
    else if (memcmp(h, "CISO", 4) == 0)
        im->kind = 'C';
    if (im->kind == 0) {
        if (fseek64(im->f, 0, SEEK_END) != 0)
            goto fail;
        im->size = (unsigned long long)ftell64(im->f);
        return im;
    }

    im->size = le32(h + 8) | (unsigned long long)le32(h + 12) << 32;
    im->block = le32(h + 16);
    im->align = h[21];
    /* Version 2 of either means other things by the top bit. */
    if (h[20] > 1 || im->align > 16 || im->block < 512 || im->block > BLOCK_MAX || im->size == 0)
        goto fail;
    im->raw_size = im->block + (im->block >> 3) + 64 + ((size_t)1 << im->align);
    im->raw = malloc(im->raw_size);
    im->data = malloc(im->block);
    if (im->raw == NULL || im->data == NULL)
        goto fail;
    return im;

fail:
    image_close(im);
    return NULL;
}

void image_close(struct image *im)
{
    if (im == NULL)
        return;
    if (im->f != NULL)
        fclose(im->f);
    free(im->raw);
    free(im->data);
    free(im);
}

unsigned long long image_size(const struct image *im)
{
    return im->size;
}

int image_is_packed(const struct image *im)
{
    return im->kind != 0;
}

/* Puts block k into data. Returns its size, 0 when that fails. */
static size_t load_block(struct image *im, unsigned long long k)
{
    unsigned char e[8];
    unsigned long long left = im->size - k * im->block, from, to;
    size_t want = left < im->block ? (size_t)left : im->block, n;

    if (im->have == k)
        return want;
    im->have = ~0ULL;
    if (fseek64(im->f, (long long)(HEADER + k * 4), SEEK_SET) != 0 || fread(e, 1, 8, im->f) != 8)
        return 0;
    from = (unsigned long long)(le32(e) & 0x7FFFFFFFu) << im->align;
    to = (unsigned long long)(le32(e + 4) & 0x7FFFFFFFu) << im->align;
    if (to <= from || fseek64(im->f, (long long)from, SEEK_SET) != 0)
        return 0;
    n = to - from < im->raw_size ? (size_t)(to - from) : im->raw_size;
    n = fread(im->raw, 1, n, im->f);
    if (le32(e) & 0x80000000u) {
        if (n < want)
            return 0;
        memcpy(im->data, im->raw, want);
    } else if ((im->kind == 'Z' ? unlz4(im->raw, n, im->data, want) : inflate_raw(im->raw, n, im->data, want)) != want) {
        return 0;
    }
    im->have = k;
    return want;
}

size_t image_read(struct image *im, unsigned long long off, void *buf, size_t n)
{
    size_t done = 0;

    if (im->kind == 0)
        return fseek64(im->f, (long long)off, SEEK_SET) == 0 ? fread(buf, 1, n, im->f) : 0;

    while (done < n && off < im->size) {
        size_t at = (size_t)(off % im->block), have = load_block(im, off / im->block), take_now;

        if (have <= at)
            break;
        take_now = have - at < n - done ? have - at : n - done;
        memcpy((unsigned char *)buf + done, im->data + at, take_now);
        done += take_now;
        off += take_now;
    }
    return done;
}

/* ---- The hash: rcheevos reads the disc through these ----------------------- */

/* A part of the disc could not be read: rcheevos would hash what is there. One
   image is hashed at a time, on the thread of the folder scan. */
static int g_broken;

static void *RC_CCONV open_track(const char *path, uint32_t track)
{
    (void)track;                /* a PS2 image is one track */
    return image_open(path);
}

static size_t RC_CCONV read_sector(void *h, uint32_t sector, void *buf, size_t n)
{
    struct image *im = (struct image *)h;
    unsigned long long off = (unsigned long long)sector * SECTOR;
    size_t got = image_read(im, off, buf, n);

    if (got < n && off + got < im->size)
        g_broken = 1;
    return got;
}

static void RC_CCONV close_track(void *h)
{
    image_close((struct image *)h);
}

static uint32_t RC_CCONV first_sector(void *h)
{
    (void)h;
    return 0;
}

int image_hash_ps2(char hash[33], const char *path)
{
    rc_hash_iterator_t it;
    int ok;

    rc_hash_initialize_iterator(&it, path, NULL, 0);
    memset(&it.callbacks.cdreader, 0, sizeof(it.callbacks.cdreader));
    it.callbacks.cdreader.open_track = open_track;
    it.callbacks.cdreader.read_sector = read_sector;
    it.callbacks.cdreader.close_track = close_track;
    it.callbacks.cdreader.first_track_sector = first_sector;
    g_broken = 0;
    ok = rc_hash_generate(hash, RC_CONSOLE_PLAYSTATION_2, &it) && !g_broken;
    rc_hash_destroy_iterator(&it);
    return ok;
}
