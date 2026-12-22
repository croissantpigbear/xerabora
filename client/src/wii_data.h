/*
  [WII] New in this fork: the Wii side, built from wii/ and embedded by tools/embed-wii.py: the
  agent the client sends to the stub.
*/
#ifndef XERABORA_WII_DATA_H
#define XERABORA_WII_DATA_H

extern const unsigned char wii_agent[];
extern const unsigned int wii_agent_len;
extern const unsigned int wii_agent_prev;       /* its delta_prev, a word per delta table slot */
extern const unsigned char wii_watch[];         /* the one that watches a game that gets stuck */
extern const unsigned int wii_watch_len, wii_watch_entry;
extern const unsigned int wii_agent_entry; /* agent_frame, from the agent's start */

#endif
