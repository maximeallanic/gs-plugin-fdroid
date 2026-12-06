#include <glib/gi18n.h>

#include "fdroid-error.h"
#include "gs-fdroid-download.h"

static gboolean
uri_is_https (GUri *uri)
{
  return uri != NULL && g_ascii_strcasecmp (g_uri_get_scheme (uri), "https") == 0;
}

typedef struct {
  GCancellable *cancellable;
  gboolean *violated;
} Guard;

static void
restarted_cb (SoupMessage *message, gpointer user_data)
{
  Guard *guard = user_data;

  if (!uri_is_https (soup_message_get_uri (message)))
    {
      *guard->violated = TRUE;
      g_cancellable_cancel (guard->cancellable);
    }
}

static void
guard_free (gpointer data, GClosure *closure)
{
  g_free (data);
}

void
gs_fdroid_guard_https (SoupMessage *message, GCancellable *cancellable, gboolean *violated)
{
  Guard *guard = g_new0 (Guard, 1);

  guard->cancellable = cancellable;
  guard->violated = violated;
  g_signal_connect_data (message, "restarted", G_CALLBACK (restarted_cb), guard, guard_free, 0);
}

gboolean
gs_fdroid_copy_limited (GInputStream *in, const char *dest_path, guint64 max_bytes, guint64 expected_total,
                        FdroidProgressFunc progress, gpointer progress_data, GCancellable *cancellable,
                        GError **error)
{
  g_autoptr(GFile) dest = g_file_new_for_path (dest_path);
  g_autoptr(GFileOutputStream) out = NULL;
  guchar buffer[65536];
  guint64 total = 0;
  gssize n;

  if (expected_total > max_bytes)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE,
                   _("The server announces %" G_GUINT64_FORMAT " bytes, more than the %" G_GUINT64_FORMAT
                     " the catalogue allows"), expected_total, max_bytes);
      return FALSE;
    }
  out = g_file_replace (dest, NULL, FALSE, G_FILE_CREATE_PRIVATE | G_FILE_CREATE_REPLACE_DESTINATION, cancellable,
                        error);
  if (out == NULL)
    return FALSE;
  while ((n = g_input_stream_read (in, buffer, sizeof buffer, cancellable, error)) > 0)
    {
      total += n;
      if (total > max_bytes)
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE,
                       _("The download is larger than the %" G_GUINT64_FORMAT " bytes the catalogue allows"),
                       max_bytes);
          return FALSE;
        }
      if (!g_output_stream_write_all (G_OUTPUT_STREAM (out), buffer, n, NULL, cancellable, error))
        return FALSE;
      if (progress != NULL)
        progress (total, expected_total, progress_data);
    }
  if (n < 0)
    return FALSE;
  return g_output_stream_close (G_OUTPUT_STREAM (out), cancellable, error);
}

gboolean
gs_fdroid_download (const char *url, const char *dest_path, guint64 max_bytes, FdroidProgressFunc progress,
                    gpointer progress_data, GCancellable *cancellable, GError **error)
{
  g_autoptr(SoupSession) session = NULL;
  g_autoptr(SoupMessage) message = NULL;
  g_autoptr(GInputStream) stream = NULL;
  g_autoptr(GCancellable) inner = g_cancellable_new ();
  g_autoptr(GError) local = NULL;
  gulong forward;
  gboolean violated = FALSE;
  gboolean ok = FALSE;

  message = soup_message_new (SOUP_METHOD_GET, url);
  if (message == NULL || !uri_is_https (soup_message_get_uri (message)))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK, _("Refusing to download %s: HTTPS only"), url);
      return FALSE;
    }
  gs_fdroid_guard_https (message, inner, &violated);
  /* the caller's cancellation reaches the request through @inner */
  forward = cancellable != NULL ? g_cancellable_connect (cancellable, G_CALLBACK (g_cancellable_cancel), inner, NULL)
                                : 0;

  session = gs_build_soup_session ();
  stream = soup_session_send (session, message, inner, &local);
  if (stream != NULL && !uri_is_https (soup_message_get_uri (message)))
    violated = TRUE;
  if (violated)
    g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK,
                 _("Refusing to download %s: it redirects away from HTTPS"), url);
  else if (stream == NULL)
    g_propagate_error (error, g_steal_pointer (&local));
  else if (soup_message_get_status (message) != SOUP_STATUS_OK)
    g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("Cannot download %s: HTTP %u %s"), url,
                 soup_message_get_status (message), soup_message_get_reason_phrase (message));
  else
    ok = gs_fdroid_copy_limited (stream, dest_path, max_bytes,
                                 soup_message_headers_get_content_length (soup_message_get_response_headers (message)),
                                 progress, progress_data, inner, &local);
  if (!ok && error != NULL && *error == NULL)
    {
      /* a redirect away from https was reported above; here only a real failure or the user's cancel */
      if (local != NULL)
        g_propagate_error (error, g_steal_pointer (&local));
    }
  if (forward != 0)
    g_cancellable_disconnect (cancellable, forward);
  return ok;
}
