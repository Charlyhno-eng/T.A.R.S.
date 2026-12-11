#pragma once

#include <libsoup/soup.h>

typedef struct Http Http;
typedef gboolean (*HttpRead)(SoupMessage *, const guint8 *, gsize, gpointer);
typedef void (*HttpDone)(const GError *, gpointer);

// NULL callbacks discard the response body or the completion status, respectively.
void http_start(Http **pending, SoupSession *session, SoupMessage *message,
                HttpRead read, HttpDone done, gpointer data);
void http_cancel(Http **pending);
