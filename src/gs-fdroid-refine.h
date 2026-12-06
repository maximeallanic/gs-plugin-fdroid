#pragma once

#include <gnome-software.h>

G_BEGIN_DECLS

/* Fills @app from the catalogue component with the same id: everything
 * gs_appstream_refine_app () reads, plus what it does not (version from the
 * newest <release>, download size from fdroid::apk-size) and the origin, which
 * is the repository name. An id absent from the silo leaves @app untouched.
 * Needs no plugin instance beyond what gs_appstream_refine_app () uses.
 *
 * @installed_state is the result of fdroid_state_scan () (package ->
 * FdroidInstalled), or NULL: an app in it is installed, takes its metadata from
 * the repository that installed it, and is updatable when a catalogue entry is
 * an update for it (see gs-fdroid-installed.h). */
gboolean gs_fdroid_refine_app (GsPlugin *plugin, GsApp *app, GsPluginRefineRequireFlags require_flags,
                               XbSilo *silo, const char *silo_filename, AsComponentScope scope,
                               GHashTable *installed_by_desktopid, GHashTable *installed_state,
                               GError **error);

/* The <component> of @id, NULL when there is none (not an error). With @repo,
 * only the one of the repository with that name. */
XbNode *gs_fdroid_find_component (XbSilo *silo, const char *id, const char *repo, GError **error);

G_END_DECLS
