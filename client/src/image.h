/*
  [new file] [PS2] A disc image to read from, plain (ISO) or compressed (ZSO, CSO):
  for the games folder, whose images are often packed for UDPFS Server.
*/
#ifndef XERABORA_IMAGE_H
#define XERABORA_IMAGE_H

#include <stddef.h>

struct image;

/* NULL when the file cannot be opened or is packed in a way not known here. */
struct image *image_open(const char *path);
void image_close(struct image *im);

/* The size of the disc, not of the file. */
unsigned long long image_size(const struct image *im);
int image_is_packed(const struct image *im);

/* Reads up to n bytes from off on. Returns how many. */
size_t image_read(struct image *im, unsigned long long off, void *buf, size_t n);

/* RetroAchievements' hash of a PS2 image. Returns 0 when it has none. */
int image_hash_ps2(char hash[33], const char *path);

#endif
