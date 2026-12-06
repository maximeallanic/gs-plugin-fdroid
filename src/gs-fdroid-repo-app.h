#pragma once

#include <gnome-software.h>

#include "fdroid-repos.h"

G_BEGIN_DECLS

/* The GsApp that GNOME Software's Repositories dialog shows for a repository:
 * kind repository, managed by @plugin, named like the repository, its address
 * as homepage, and @state: INSTALLED (enabled), AVAILABLE (disabled) or
 * AVAILABLE_LOCAL (offered by a link, not added yet). Its id can never be a
 * package name. The fingerprint to trust is in its description. */
GsApp *gs_fdroid_repo_app_new (GsPlugin *plugin, const FdroidRepo *repo, GsAppState state);

/* INSTALLED or AVAILABLE, from the repository's enabled flag. */
GsAppState gs_fdroid_repo_app_state_for (const FdroidRepo *repo);

/* One app per repository of @repos, appended to @list. */
void gs_fdroid_repo_apps_add_all (GsPlugin *plugin, GPtrArray *repos, GsAppList *list);

/* One AVAILABLE app per suggested repository (fdroid-suggested.h) that @repos
 * does not hold, appended to @list; enabling it adds it. */
void gs_fdroid_repo_apps_add_suggested (GsPlugin *plugin, GPtrArray *repos, GsAppList *list);

/* The repository an app made by gs_fdroid_repo_app_new () stands for, every
 * field checked again; an error for any other app. */
FdroidRepo *gs_fdroid_repo_app_get_repo (GsApp *app, GError **error);

/* url_to_app: the repository app for an fdroidrepos:// link or an https:// link
 * with a fingerprint parameter. *@handled is FALSE (and nothing is returned, no
 * error) for any other URL, which other plugins answer. A repository already in
 * @repos is returned in its real state, a new one as AVAILABLE_LOCAL: nothing is
 * added, saved or downloaded here. */
GsApp *gs_fdroid_repo_app_for_link (GsPlugin *plugin, GPtrArray *repos, const char *link, gboolean *handled,
                                    GError **error);

G_END_DECLS
