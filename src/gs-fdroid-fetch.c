#include "gs-fdroid-fetch.h"
#include <gnome-software.h>

typedef struct {
  GMainLoop *loop;
  GAsyncResult *result;
} FetchState;

static void
download_done_cb (GObject *source, GAsyncResult *result, gpointer user_data)
{
  FetchState *state = user_data;

  state->result = g_object_ref (result);
  g_main_loop_quit (state->loop);
}

GBytes *
gs_fdroid_fetch (const char *url, GCancellable *cancellable, GError **error)
{
  /* The download helpers are asynchronous and need a main context: give this
   * worker thread a private one for the duration of the call. */
  g_autoptr(GMainContext) context = g_main_context_new ();
  g_autoptr(GMainLoop) loop = g_main_loop_new (context, FALSE);
  g_autoptr(SoupSession) session = NULL;
  g_autoptr(GOutputStream) out = g_memory_output_stream_new_resizable ();
  g_autoptr(GAsyncResult) result = NULL;
  FetchState state = { loop, NULL };
  gboolean ok;

  g_main_context_push_thread_default (context);
  session = gs_build_soup_session ();
  gs_download_stream_async (session, url, out, NULL, NULL, G_PRIORITY_LOW, NULL, NULL,
                            cancellable, download_done_cb, &state);
  g_main_loop_run (loop);
  result = state.result;
  ok = gs_download_stream_finish (session, result, NULL, NULL, error);
  g_main_context_pop_thread_default (context);

  if (!ok)
    return NULL;
  return g_memory_output_stream_steal_as_bytes (G_MEMORY_OUTPUT_STREAM (out));
}
