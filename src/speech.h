#pragma once

#include <glib.h>

typedef struct {
    guint begin, end, measured;
} SpeechRange;

void speech_measure(SpeechRange *range, const GByteArray *pcm);
guint speech_padded_end(const SpeechRange *range, guint size);
gsize speech_boundary(const char *text, int limit, gboolean first, gboolean complete);
char *speech_encode_wav(const guint8 *pcm, guint size);
