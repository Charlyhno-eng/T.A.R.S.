#include "speech.h"
#include "audio.h"

#include <pango/pango.h>
#include <string.h>

enum { WINDOW_BYTES = INPUT_RATE * 2 / 50 };

void speech_measure(SpeechRange *range, const GByteArray *pcm)
{
    for (; range->measured + WINDOW_BYTES <= pcm->len; range->measured += WINDOW_BYTES) {
        gint64 energy = 0;
        for (guint i = range->measured; i < range->measured + WINDOW_BYTES; i += 2) {
            guint16 sample;
            memcpy(&sample, pcm->data + i, sizeof sample);
            int value = (gint16)GUINT16_FROM_LE(sample);
            energy += value * value;
        }
        if (energy >= (WINDOW_BYTES / 2) * 64 * 64) {
            if (!range->end)
                range->begin = MAX(range->measured, 8 * WINDOW_BYTES) - 8 * WINDOW_BYTES;
            range->end = range->measured + WINDOW_BYTES;
        }
    }
}

guint speech_padded_end(const SpeechRange *range, guint size)
{
    return MIN(size - size % 2, range->end + 11 * WINDOW_BYTES);
}

gsize speech_boundary(const char *text, int limit, gboolean first, gboolean complete)
{
    int length = g_utf8_strlen(text, -1);
    int minimum = first ? 10 : limit / 2;
    if (complete && length <= limit)
        return strlen(text);
    if (length <= minimum)
        return 0;

    g_autofree PangoLogAttr *boundaries = g_new0(PangoLogAttr, length + 1);
    pango_get_log_attrs(text, -1, -1, NULL, boundaries, length + 1);
    int last = MIN(limit, length - 1);
    int boundary = 0, space = 0, punctuation = 0;
    const char *character = g_utf8_offset_to_pointer(text, minimum);
    for (int i = minimum; i <= last; ++i, character = g_utf8_next_char(character)) {
        if (boundaries[i].is_sentence_boundary) {
            boundary = i;
            if (first)
                break;
        }
        if (*character == ' ')
            space = i;
        if (first && i > 40 && strchr(",;:", character[-1]) &&
            g_unichar_isspace(g_utf8_get_char(character)))
            punctuation = i;
    }
    if (!boundary)
        boundary = punctuation ? punctuation : length > limit ? (space ? space : limit) : 0;
    return g_utf8_offset_to_pointer(text, boundary) - text;
}

char *speech_encode_wav(const GByteArray *pcm)
{
    g_autofree guint8 *wave = g_malloc(44 + pcm->len);
    const guint8 header[] = {
        'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
        16, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 16, 0,
        'd', 'a', 't', 'a', 0, 0, 0, 0
    };
    memcpy(wave, header, sizeof header);
    guint32 riff_size = GUINT32_TO_LE(36 + pcm->len), data_size = GUINT32_TO_LE(pcm->len);
    guint32 rate = GUINT32_TO_LE(INPUT_RATE), byte_rate = GUINT32_TO_LE(INPUT_RATE * 2);
    memcpy(wave + 4, &riff_size, 4);
    memcpy(wave + 24, &rate, 4);
    memcpy(wave + 28, &byte_rate, 4);
    memcpy(wave + 40, &data_size, 4);
    memcpy(wave + 44, pcm->data, pcm->len);
    return g_base64_encode(wave, 44 + pcm->len);
}
