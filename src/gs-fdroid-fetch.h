#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* An FdroidFetcher (see fdroid-refresh.h) built on GNOME Software's download
 * helpers. It blocks the calling thread, which must be a worker thread, and
 * honours @cancellable. */
GBytes *gs_fdroid_fetch (const char *url, GCancellable *cancellable, GError **error);

G_END_DECLS
