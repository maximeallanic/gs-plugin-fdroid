#pragma once

#include <gio/gio.h>
#include "fdroid-repos.h"

G_BEGIN_DECLS

/* Downloads @url completely. Called from a worker thread, never the main one.
 * Returns NULL with @error set on failure. */
typedef GBytes *(*FdroidFetcher) (const char *url, GCancellable *cancellable, GError **error);

/* Where the cache of one repository lives: <cache_dir>/<sha256 of the URL>. */
char *fdroid_repo_cache_path (const char *cache_dir, const char *url);

/* gs-fdroid-convert: $GS_FDROID_CONVERT when set, else the installed helper. */
char *fdroid_convert_path (void);

/* Brings the cache of @repo up to date:
 *   cache_dir/<sha256(url)>/{entry.timestamp,index-v2.json,catalogue.xml.gz}
 * entry.jar is fetched and verified against the repository fingerprint; the
 * download is skipped when its timestamp equals the one in entry.timestamp;
 * otherwise the diff named in entry.json for the cached timestamp is applied to
 * the cached index, or the full index is fetched when there is none. Every
 * downloaded file is checked against the SHA-256 and size of the verified
 * entry.json before use. The index and the catalogue are written by the
 * converter (atomically) and entry.timestamp is written last, so a failure
 * leaves the previous cache untouched.
 *
 * @changed (nullable) is set to whether the catalogue was rewritten. */
gboolean fdroid_refresh_repo_changed (FdroidRepo *repo, const char *cache_dir, FdroidFetcher fetch,
                                      GCancellable *cancellable, gboolean *changed, GError **error);
gboolean fdroid_refresh_repo (FdroidRepo *repo, const char *cache_dir, FdroidFetcher fetch,
                              GCancellable *cancellable, GError **error);

/* refresh_metadata's cache_age_secs: a cache whose entry.timestamp was written
 * (or re-confirmed, see fdroid_refresh_repo_changed) less than @cache_age_secs
 * ago needs no download; 0 always refreshes. */
gboolean fdroid_cache_age_is_fresh (gint64 mtime_secs, gint64 now_secs, guint64 cache_age_secs);
gboolean fdroid_repo_cache_is_fresh (const FdroidRepo *repo, const char *cache_dir, guint64 cache_age_secs);

G_END_DECLS
