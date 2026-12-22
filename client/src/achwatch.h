/*
  [WII] New in this fork, for any console: --watch-ach. Prints one achievement's logic and, as it plays, every change of its
  state and hit counts with the values its conditions read.
*/
#ifndef XERABORA_ACHWATCH_H
#define XERABORA_ACHWATCH_H

#include "rc_client.h"

/* An achievement ID, or its title (any case). */
void achwatch_set(const char *id_or_title);
/* After each rc_client_do_frame. */
void achwatch_frame(rc_client_t *client);

/* A memref (rc_memref_t) as the watch writes it. */
void achwatch_describe(const void *memref, char *out, size_t n);

#endif
