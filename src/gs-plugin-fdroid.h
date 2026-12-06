#pragma once

#include <gnome-software.h>

G_BEGIN_DECLS

#define GS_TYPE_PLUGIN_FDROID (gs_plugin_fdroid_get_type ())

G_DECLARE_FINAL_TYPE (GsPluginFdroid, gs_plugin_fdroid, GS, PLUGIN_FDROID, GsPlugin)

G_END_DECLS
