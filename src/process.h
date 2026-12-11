#pragma once

#include <gio/gio.h>

typedef struct {
    GSubprocess *child;
    GDataInputStream *output;
    GString *input;
    gboolean writing;
    gpointer data;
    void (*line)(char *, gpointer);
    void (*exit)(int, gpointer);
} Process;

gboolean process_start(Process *process, GSubprocessLauncher *launcher, const char *const *argv,
                       GError **error);
void process_send(Process *process, const char *text);
void process_kill(Process *process);
