#pragma once

#include <gnome-software.h>

G_BEGIN_DECLS

/* Search and category listing over the catalogue silo. Same matching as
 * gs_appstream_search () and gs_appstream_add_category_apps () (the same
 * weighted queries, every keyword must match), but every app is made by
 * gs_fdroid_create_app (), so that a package offered by two repositories gives
 * two apps. Categories list full apps, not wildcards: a wildcard has no origin
 * and could only be resolved to one of the repositories. */
gboolean gs_fdroid_search (GsPlugin *plugin, XbSilo *silo, const char *const *keywords, GsAppList *list,
                           GCancellable *cancellable, GError **error);
gboolean gs_fdroid_add_category_apps (GsPlugin *plugin, XbSilo *silo, GsCategory *category, GsAppList *list,
                                      GCancellable *cancellable, GError **error);

G_END_DECLS
