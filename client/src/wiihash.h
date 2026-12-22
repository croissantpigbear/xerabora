/*
  [WII] New in this fork: RetroAchievements hashes of Wii disc images (ISO, WBFS).
*/
#ifndef XERABORA_WIIHASH_H
#define XERABORA_WIIHASH_H

/* The hash of one image and its game ID. 1 on success. */
int wii_hash_file(const char *path, char hash[33], char id[7]);

/* Hashes an image, or every image in a folder and its game folders,
   prints them and remembers each game ID's hash. 0 when any was
   hashed. web: the RA Web API is set up, so each hash is checked
   against RA's, and RA's hash for the same disc is taken when the
   image's is not one RA knows. */
int wii_hash_path(const char *path, int web);

#include <stddef.h>

/* A disc image (ISO, or WBFS with its .wbf1... parts) read as the disc
   it holds; blocks a WBFS left out read as zeros. */
void *wii_disc_open(const char *path);
void wii_disc_close(void *h);
size_t wii_disc_read(void *h, unsigned long long off, void *buf, size_t n);
/* 0 when [off, off+len) is all left out of a WBFS; 1 otherwise. */
int wii_disc_present(void *h, unsigned long long off, unsigned long long len);
int wii_disc_is_wbfs(void *h);

/* What RetroAchievements says about this disc. 2: its hash is one RA
   knows; 1: RA has a hash for the same disc (region, revision), put in
   out; 0: RA's set supports other versions (listed in supported);
   -2: RA has no Wii game of this title; -1: RA did not answer, or no
   Web API key. *game is RA's game ID when found. */
int wii_ra_check(const char *id, int rev, const char *title1, const char *title2, const char *hash,
                 char out[33], char label[96], unsigned *game, char *supported, size_t size);

/* RA's title of a Wii game wii_ra_check found. */
const char *wii_ra_title(unsigned game);

#include "rc_client.h"

/* Loads every Wii set on RetroAchievements (spectator mode: nothing is
   played or unlocked), builds its watch list as for a Wii, and prints
   one tab-separated line per game: what can be read, what cannot and
   why, and whether it fits the agent. Needs the login and a Web API key. */
int wii_survey(rc_client_t *client, const char *only_ids); /* only_ids: "1,2,3" or NULL for all */

/* RA's Wii game of that title (0: none, or RA did not answer). */
struct raweb_game;
int wii_ra_known(void); /* RA's list of Wii games came */
int wii_ra_find(const char *title, struct raweb_game *out);

#endif
