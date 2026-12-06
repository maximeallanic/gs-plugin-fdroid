#pragma once

#include <gnome-software.h>

#include "fdroid-repos.h"

G_BEGIN_DECLS

/* GsSiloWrapperBuildFunc: one silo over the catalogue.xml.gz of every enabled
 * repository. @user_data is the GsPluginFdroid. */
XbSilo *gs_fdroid_silo_build (GsSiloWrapper *silo_wrapper, gboolean interactive, gpointer user_data,
                              GCancellable *cancellable, GError **error);

/* The same over an explicit list of repositories and their cache, compiled into
 * @blob_path. A repository that is disabled, or not downloaded yet, adds nothing. */
XbSilo *gs_fdroid_silo_build_for (GPtrArray *repos, const char *cache_dir, const char *blob_path,
                                  GCancellable *cancellable, GError **error);

G_END_DECLS
