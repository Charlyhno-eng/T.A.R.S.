#pragma once

#include <glib.h>

typedef struct Shortcut Shortcut;
Shortcut *shortcut_grab(void (*event)(gboolean pressed, gpointer), gpointer data);
void shortcut_free(Shortcut *shortcut);
