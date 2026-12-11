#pragma once

#include <libsoup/soup.h>

typedef struct Transcription Transcription;

void transcription_start(Transcription **pending, SoupSession *session, int port, const char *key,
                         const char *language, void (*done)(const char *, gpointer), gpointer data);
gboolean transcription_send(Transcription *stream, const guint8 *pcm, guint size, gboolean final);
void transcription_cancel(Transcription **pending);
