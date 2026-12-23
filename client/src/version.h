#ifndef XERABORA_VERSION_H
#define XERABORA_VERSION_H

#define XERABORA_NAME "xerabora"

#ifndef XERABORA_VERSION
/* [WII] "-wii": this fork, on the page, in the log and to the RA server. */
#define XERABORA_VERSION "2.8.0-wii.2"
#endif

#if defined(_WIN32)
#define XERABORA_OS "Windows"
#elif defined(__ANDROID__)
#define XERABORA_OS "Android"
#elif defined(__APPLE__)
#define XERABORA_OS "macOS"
#else
#define XERABORA_OS "Linux"
#endif

#endif
