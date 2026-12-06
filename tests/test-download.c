/* The download limits and the HTTPS-only rule, without a network: the copy loop
 * is fed from memory, and the redirect guard is driven by emitting the
 * message's "restarted" signal. A real TLS server is out of reach of the test
 * harness (it would need a certificate the soup session trusts), so the
 * transport itself (HTTP 200 only, https first hop) is covered by reading. */
#include <glib/gstdio.h>
#include <gnome-software.h>

#include "fdroid-error.h"
#include "gs-fdroid-download.h"

static char *
scratch_file (void)
{
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_autofree char *tmpl = NULL;
  char *dir;

  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  tmpl = g_build_filename (base, "download-XXXXXX", NULL);
  dir = g_mkdtemp (tmpl);
  g_assert_nonnull (dir);
  return g_build_filename (dir, "out.part", NULL);
}

static void
remove_scratch (char *path)
{
  g_autofree char *dir = g_path_get_dirname (path);

  g_unlink (path);
  g_assert_cmpint (g_rmdir (dir), ==, 0);
  g_free (path);
}

static guint64 last_total;
static guint progress_calls;

static void
on_progress (guint64 done, guint64 total, gpointer data)
{
  last_total = done;
  progress_calls++;
}

static void
test_copy_exact_size (void)
{
  g_autofree char *path = scratch_file ();
  g_autoptr(GBytes) bytes = g_bytes_new_static ("0123456789", 10);
  g_autoptr(GInputStream) in = g_memory_input_stream_new_from_bytes (bytes);
  g_autoptr(GError) error = NULL;
  g_autofree char *data = NULL;
  gsize len;

  progress_calls = 0;
  g_assert_true (gs_fdroid_copy_limited (in, path, 10, 10, on_progress, NULL, NULL, &error));
  g_assert_no_error (error);
  g_assert_true (g_file_get_contents (path, &data, &len, &error));
  g_assert_cmpuint (len, ==, 10);
  g_assert_cmpuint (last_total, ==, 10);
  g_assert_cmpuint (progress_calls, >, 0);
  remove_scratch (g_steal_pointer (&path));
}

static void
test_copy_stops_over_limit (void)
{
  g_autofree char *path = scratch_file ();
  g_autoptr(GBytes) bytes = g_bytes_new_static ("0123456789", 10);
  g_autoptr(GInputStream) in = g_memory_input_stream_new_from_bytes (bytes);
  g_autoptr(GError) error = NULL;
  GStatBuf st;

  /* the body is longer than the index says and the server announced nothing */
  g_assert_false (gs_fdroid_copy_limited (in, path, 9, 0, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE);
  /* nothing beyond the limit was written */
  if (g_stat (path, &st) == 0)
    g_assert_cmpuint (st.st_size, ==, 0);
  remove_scratch (g_steal_pointer (&path));
}

static void
test_copy_refuses_announced_size (void)
{
  g_autofree char *path = scratch_file ();
  g_autoptr(GBytes) bytes = g_bytes_new_static ("0123456789", 10);
  g_autoptr(GInputStream) in = g_memory_input_stream_new_from_bytes (bytes);
  g_autoptr(GError) error = NULL;

  /* Content-Length alone is enough: not a byte is read or written */
  g_assert_false (gs_fdroid_copy_limited (in, path, 9, 1000000, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE);
  g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
  remove_scratch (g_steal_pointer (&path));
}

static void
test_guard_blocks_redirect_to_http (void)
{
  g_autoptr(SoupMessage) message = soup_message_new (SOUP_METHOD_GET, "https://example.invalid/a.apk");
  g_autoptr(GCancellable) cancellable = g_cancellable_new ();
  g_autoptr(GUri) plain = g_uri_parse ("http://example.invalid/a.apk", G_URI_FLAGS_NONE, NULL);
  g_autoptr(GUri) secure = g_uri_parse ("https://mirror.invalid/a.apk", G_URI_FLAGS_NONE, NULL);
  gboolean violated = FALSE;

  gs_fdroid_guard_https (message, cancellable, &violated);
  /* a redirect to another https host is fine */
  soup_message_set_uri (message, secure);
  g_signal_emit_by_name (message, "restarted");
  g_assert_false (violated);
  g_assert_false (g_cancellable_is_cancelled (cancellable));
  /* a downgrade cancels the request before it is sent */
  soup_message_set_uri (message, plain);
  g_signal_emit_by_name (message, "restarted");
  g_assert_true (violated);
  g_assert_true (g_cancellable_is_cancelled (cancellable));
}

static void
test_download_refuses_plain_http (void)
{
  g_autofree char *path = scratch_file ();
  g_autoptr(GError) error = NULL;

  g_assert_false (gs_fdroid_download ("http://example.invalid/a.apk", path, 100, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK);
  g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
  remove_scratch (g_steal_pointer (&path));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/download/copy-exact-size", test_copy_exact_size);
  g_test_add_func ("/download/copy-stops-over-limit", test_copy_stops_over_limit);
  g_test_add_func ("/download/copy-refuses-announced-size", test_copy_refuses_announced_size);
  g_test_add_func ("/download/guard-blocks-redirect-to-http", test_guard_blocks_redirect_to_http);
  g_test_add_func ("/download/refuses-plain-http", test_download_refuses_plain_http);
  return g_test_run ();
}
