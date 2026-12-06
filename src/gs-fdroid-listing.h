#pragma once

#include <gnome-software.h>

G_BEGIN_DECLS

/*
 * The installed apps of @installed_state (fdroid_state_scan ()), refined, or
 * only those that have an update. Each package is the app of the repository
 * that installed it (the same object a search of that repository returns), a
 * bare one when that repository no longer lists it, and one with the origin
 * "local" for what was put into ATL by hand: each has its own unique id.
 */
gboolean gs_fdroid_list_installed (GsPlugin *plugin, XbSilo *silo, const char *silo_filename,
                                   AsComponentScope scope, GHashTable *installed_by_desktopid,
                                   GHashTable *installed_state, gboolean only_updates, GsAppList *list,
                                   GError **error);

G_END_DECLS
