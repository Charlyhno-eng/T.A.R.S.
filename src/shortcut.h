#pragma once

#include "shortcut-default.h"

#include <glib.h>

typedef struct Shortcut Shortcut;
Shortcut *shortcut_grab(const char *binding, void (*event)(gboolean pressed, gpointer), gpointer data);
void shortcut_free(Shortcut *shortcut);
