/*
  [new file] [PS2] "RA 12/76" in OPL's games list: for each serial this client
  knows, how many achievements the player has and how many there are. Asked for
  with "RAN1"; the format is in protocol/PROTOCOL.md, "Progress for the menu".
*/
#ifndef XERABORA_COUNTS_H
#define XERABORA_COUNTS_H

#include <stddef.h>

/* The answer to "RAN1 <index>", into buf. Returns its length. Main thread. */
size_t counts_answer(int index, char *buf, size_t size);

/* The player unlocked something, or more games are known: the numbers are worked out anew the next time. */
void counts_expire(void);

/* Whether the thread that asks the server is running. */
int counts_busy(void);

#endif
