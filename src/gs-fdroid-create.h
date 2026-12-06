#pragma once

#include <gnome-software.h>

G_BEGIN_DECLS

/*
 * The plugin creates every GsApp itself (ruling R17). GNOME Software 51
 * identifies an app by scope/bundle-kind/origin/id/branch
 * (gs_utils_build_unique_id ()), and gs_appstream_create_app () leaves the
 * bundle kind and the origin unset, so the same package offered by two
 * repositories would be one app. Here, before the unique id is computed:
 *   scope        user
 *   bundle kind  AS_BUNDLE_KIND_TARBALL. An APK is an archive that is unpacked
 *                and run, and nothing in GNOME Software treats a tarball
 *                specially. AS_BUNDLE_KIND_PACKAGE would make the app look like a
 *                distribution package to the core plugins (and PackageKit);
 *                UNKNOWN is read as a wildcard by the origin selector.
 *   origin       the repository's name
 *   id           the Android package name
 *   management   this plugin
 * and the app is looked up in / added to the plugin cache by its full unique
 * id, so the cache can never hand back another repository's app.
 */

/* The app of one catalogue @component, its repository being the origin of the
 * <components> it sits in. Refined to ID level. */
GsApp *gs_fdroid_create_app (GsPlugin *plugin, XbSilo *silo, XbNode *component, GError **error);

/* An app that has no catalogue entry (to be) refined: @origin is the
 * repository that installed it, or FDROID_REPO_LOCAL for one put into ATL by
 * hand (displayed as _("local")). */
GsApp *gs_fdroid_create_bare_app (GsPlugin *plugin, const char *package, const char *origin);

G_END_DECLS
