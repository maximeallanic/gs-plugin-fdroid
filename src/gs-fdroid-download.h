#pragma once

#include <gnome-software.h>
#include <libsoup/soup.h>

#include "fdroid-install.h"

G_BEGIN_DECLS

/* An FdroidDownloader (see fdroid-install.h) built on GNOME Software's soup
 * session: blocking, for a worker thread. HTTPS on every hop (a redirect to
 * another scheme fails before that request is sent), HTTP 200 only, never more
 * than @max_bytes written, progress and cancellation. */
gboolean gs_fdroid_download (const char *url, const char *dest_path, guint64 max_bytes, FdroidProgressFunc progress,
                             gpointer progress_data, GCancellable *cancellable, GError **error);

/*
 * Copies @in to the new file @dest_path (mode 0600) and fails with
 * FDROID_ERROR_BAD_SIZE as soon as more than @max_bytes were read, or at once
 * when @expected_total (0 = unknown, from Content-Length) already exceeds it.
 * The partial file is left for the caller to remove. Exposed for tests.
 */
gboolean gs_fdroid_copy_limited (GInputStream *in, const char *dest_path, guint64 max_bytes, guint64 expected_total,
                                 FdroidProgressFunc progress, gpointer progress_data, GCancellable *cancellable,
                                 GError **error);

/* Connects the HTTPS-only rule to @message: when it is restarted (a redirect)
 * towards something that is not https, @cancellable is cancelled and
 * *@violated set, before the new request goes out. Exposed for tests. */
void gs_fdroid_guard_https (SoupMessage *message, GCancellable *cancellable, gboolean *violated);

G_END_DECLS
