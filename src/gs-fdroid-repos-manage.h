#pragma once

#include <gnome-software.h>

#include "fdroid-refresh.h"
#include "fdroid-repos.h"

G_BEGIN_DECLS

/* Everything a change to the list of repositories touches. Used from the
 * plugin's worker thread only. */
typedef struct {
  GPtrArray *repos;        /* (owned by the caller) replaced by every successful change */
  const char *repos_path;  /* repos.conf */
  const char *cache_dir;   /* <cache>/<sha256(url)> per repository below */
  FdroidFetcher fetch;
  gboolean changed;        /* out: set by every call below, TRUE once repos.conf and the list changed,
                              even when the call then fails (e.g. only the cache could not be deleted) */
} GsFdroidRepoStore;

/* Every function either changes both repos.conf (written atomically) and
 * store->repos (loaded back from the file), or neither; a later failure (the
 * cache directory of a removed repository, the reload) is an error with
 * store->changed TRUE, and the list is still in step with the file. Errors are
 * in the GS_PLUGIN_ERROR domain, with a message for the user. */

/* Adds @repo after a first refresh: entry.jar verified against its fingerprint,
 * the index fetched, checked and converted. Only a successful refresh persists
 * the repository; a failed one leaves no trace (no cache directory either). A
 * name or an address already taken is refused before any network access. */
gboolean gs_fdroid_repos_add (GsFdroidRepoStore *store, const FdroidRepo *repo, GCancellable *cancellable,
                              GError **error);

/* Removes the repository at @url and deletes its cache directory. Apps installed
 * from it stay installed (ATL keeps them, state.conf keeps who installed them);
 * with no catalogue left for that repository they are offered no update.
 * GS_PLUGIN_ERROR_NOT_SUPPORTED for a built-in repository (F-Droid). */
gboolean gs_fdroid_repos_remove (GsFdroidRepoStore *store, const char *url, GError **error);

/* Enables or disables the repository at @url; its cache is kept. */
gboolean gs_fdroid_repos_set_enabled (GsFdroidRepoStore *store, const char *url, gboolean enabled, GError **error);

G_END_DECLS
