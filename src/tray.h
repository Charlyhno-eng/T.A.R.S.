#pragma once

#include <gio/gio.h>

typedef struct Tray Tray;
Tray *tray_start(const char *icon_path, void (*activate)(gpointer), void (*menu)(gpointer), gpointer data);
void tray_free(Tray *tray);
