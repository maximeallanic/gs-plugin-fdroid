/* refresh_metadata: bring every enabled repository's cache up to date. */

#include <glib/gi18n.h>
#include <gnome-software.h>

#include "fdroid-refresh.h"
#include "gs-fdroid-fetch.h"
#include "gs-plugin-fdroid-private.h"

typedef struct {
  GsPlugin *plugin;
  GsPluginEvent *event;
  GsPluginEventCallback event_callback;
  void *event_user_data;
} EventData;

static void
event_data_free (EventData *data)
{
  g_clear_object (&data->plugin);
  g_clear_object (&data->event);
  g_free (data);
}

static gboolean
event_idle_cb (gpointer user_data)
{
  EventData *data = user_data;

  data->event_callback (data->plugin, data->event, data->event_user_data);
  return G_SOURCE_REMOVE;
}

/* Reports "<repository>: <error>" on the caller's main context. The refresh of
 * the other repositories goes on. */
static void
report_repo_failure (GsPluginFdroid *self, GTask *task, const FdroidRepo *repo, const GError *failure)
{
  GsPluginRefreshMetadataData *data = g_task_get_task_data (task);
  g_autoptr(GError) error = NULL;
  g_autoptr(GsPluginEvent) event = NULL;
  EventData *event_data;

  error = g_error_new (GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_DOWNLOAD_FAILED,
                       _("Cannot update the %s repository: %s"), repo->name, failure->message);
  g_warning ("%s", error->message);
  if (data->event_callback == NULL)
    return;

  event = gs_plugin_event_new ("error", error, NULL);
  gs_plugin_event_add_flag (event, GS_PLUGIN_EVENT_FLAG_WARNING);
  if (data->flags & GS_PLUGIN_REFRESH_METADATA_FLAGS_INTERACTIVE)
    gs_plugin_event_add_flag (event, GS_PLUGIN_EVENT_FLAG_INTERACTIVE);

  event_data = g_new0 (EventData, 1);
  event_data->plugin = g_object_ref (GS_PLUGIN (self));
  event_data->event = g_steal_pointer (&event);
  event_data->event_callback = data->event_callback;
  event_data->event_user_data = data->event_user_data;
  g_main_context_invoke_full (g_task_get_context (task), G_PRIORITY_DEFAULT, event_idle_cb, event_data,
                              (GDestroyNotify) event_data_free);
}

/* Run in the worker. */
static void
refresh_metadata_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  GsPluginRefreshMetadataData *data = task_data;
  gboolean any_changed = FALSE;

  assert_in_worker (self);

  for (guint i = 0; i < self->repos->len; i++)
    {
      FdroidRepo *repo = g_ptr_array_index (self->repos, i);
      g_autoptr(GError) local_error = NULL;
      gboolean changed = FALSE;

      if (!repo->enabled)
        continue;
      if (fdroid_repo_cache_is_fresh (repo, self->cache_dir, data->cache_age_secs))
        continue;
      if (!fdroid_refresh_repo_changed (repo, self->cache_dir, gs_fdroid_fetch, cancellable, &changed, &local_error))
        {
          if (g_error_matches (local_error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            {
              g_task_return_new_error (task, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_CANCELLED, "%s",
                                       local_error->message);
              return;
            }
          report_repo_failure (self, task, repo, local_error);
          continue;
        }
      any_changed |= changed;
    }

  /* The silo is rebuilt lazily by the next query. */
  if (any_changed)
    gs_silo_wrapper_invalidate (self->silo_wrapper);
  g_task_return_boolean (task, TRUE);
}

void
gs_plugin_fdroid_refresh_metadata_async (GsPlugin *plugin, guint64 cache_age_secs,
                                         GsPluginRefreshMetadataFlags flags,
                                         GsPluginEventCallback event_callback, void *event_user_data,
                                         GCancellable *cancellable, GAsyncReadyCallback callback,
                                         gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = g_task_new (plugin, cancellable, callback, user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_refresh_metadata_async);
  g_task_set_task_data (task,
                        gs_plugin_refresh_metadata_data_new (cache_age_secs, flags, event_callback, event_user_data),
                        (GDestroyNotify) gs_plugin_refresh_metadata_data_free);
  gs_worker_thread_queue (self->worker,
                          gs_plugin_fdroid_priority (flags & GS_PLUGIN_REFRESH_METADATA_FLAGS_INTERACTIVE),
                          refresh_metadata_thread_cb, g_steal_pointer (&task));
}

gboolean
gs_plugin_fdroid_refresh_metadata_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}
