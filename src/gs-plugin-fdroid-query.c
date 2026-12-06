/* list_apps, refine and refine_categories over the catalogue silo. */

#include <glib/gi18n.h>
#include <gnome-software.h>

#include "fdroid-state.h"
#include "gs-fdroid-adopt.h"
#include "gs-appstream.h"
#include "gs-fdroid-listing.h"
#include "gs-fdroid-refine.h"
#include "gs-fdroid-repo-app.h"
#include "gs-fdroid-search.h"
#include "gs-plugin-fdroid-private.h"

static gboolean
refine_app (GsPluginFdroid *self, GsApp *app, GsPluginRefineRequireFlags require_flags, GsSiloWrapper *handle,
            GHashTable *installed_state, GError **error)
{
  const char *silo_filename = gs_silo_wrapper_get_filename (handle);

  return gs_fdroid_refine_app (GS_PLUGIN (self), app, require_flags, gs_silo_wrapper_get_silo (handle),
                               silo_filename != NULL ? silo_filename : "", gs_silo_wrapper_get_scope (handle),
                               gs_silo_wrapper_get_installed_by_desktopid (handle), installed_state, error);
}

GHashTable *
gs_plugin_fdroid_scan_installed (GsPluginFdroid *self, XbSilo *silo, GError **error)
{
  g_autoptr(GHashTable) installed = fdroid_state_scan (self->atl_data_base, self->state_path, error);

  if (installed == NULL ||
      !gs_fdroid_adopt_hand_installed (silo, self->atl_data_base, self->state_path, installed, error))
    return NULL;
  return g_steal_pointer (&installed);
}

/* Installed apps, or only those with an update. */
static gboolean
list_installed (GsPluginFdroid *self, GsSiloWrapper *handle, gboolean only_updates, GsAppList *list,
                GError **error)
{
  g_autoptr(GHashTable) installed = gs_plugin_fdroid_scan_installed (self, gs_silo_wrapper_get_silo (handle), error);
  const char *silo_filename = gs_silo_wrapper_get_filename (handle);

  if (installed == NULL)
    return FALSE;
  return gs_fdroid_list_installed (GS_PLUGIN (self), gs_silo_wrapper_get_silo (handle),
                                   silo_filename != NULL ? silo_filename : "", gs_silo_wrapper_get_scope (handle),
                                   gs_silo_wrapper_get_installed_by_desktopid (handle), installed, only_updates,
                                   list, error);
}

static void
list_apps_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  GsPluginListAppsData *data = task_data;
  g_autoptr(GsAppList) list = gs_app_list_new ();
  g_autoptr(GsSiloHandle) silo_handle = NULL;
  g_autoptr(GError) local_error = NULL;
  GsAppQueryTristate is_installed = GS_APP_QUERY_TRISTATE_UNSET;
  GsAppQueryTristate is_for_update = GS_APP_QUERY_TRISTATE_UNSET;
  GsCategory *category = NULL;
  const char *const *keywords = NULL;
  const AsComponentKind *component_kinds = NULL;

  assert_in_worker (self);

  if (data->query != NULL)
    {
      is_installed = gs_app_query_get_is_installed (data->query);
      is_for_update = gs_app_query_get_is_for_update (data->query);
      category = gs_app_query_get_category (data->query);
      keywords = gs_app_query_get_keywords (data->query);
      component_kinds = gs_app_query_get_component_kinds (data->query);
    }

  /* The Repositories dialog asks for component kind "repository", alone. */
  if (component_kinds != NULL)
    {
      if (gs_app_query_get_n_properties_set (data->query) != 1 ||
          !gs_component_kind_array_contains (component_kinds, AS_COMPONENT_KIND_REPOSITORY))
        {
          g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Unsupported query");
          return;
        }
      gs_fdroid_repo_apps_add_all (GS_PLUGIN (self), self->repos, list);
      gs_fdroid_repo_apps_add_suggested (GS_PLUGIN (self), self->repos, list);
      g_task_return_pointer (task, g_steal_pointer (&list), g_object_unref);
      return;
    }

  /* Exactly one supported property at a time, as GNOME Software's own plugins. */
  if (data->query == NULL || gs_app_query_get_n_properties_set (data->query) != 1 ||
      is_installed == GS_APP_QUERY_TRISTATE_FALSE || is_for_update == GS_APP_QUERY_TRISTATE_FALSE ||
      (category == NULL && keywords == NULL && is_installed == GS_APP_QUERY_TRISTATE_UNSET &&
       is_for_update == GS_APP_QUERY_TRISTATE_UNSET))
    {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Unsupported query");
      return;
    }

  silo_handle = gs_plugin_fdroid_acquire_silo (self, cancellable, &local_error);
  if (silo_handle == NULL)
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }

  if (is_installed == GS_APP_QUERY_TRISTATE_TRUE || is_for_update == GS_APP_QUERY_TRISTATE_TRUE)
    {
      if (!list_installed (self, silo_handle, is_for_update == GS_APP_QUERY_TRISTATE_TRUE, list, &local_error))
        {
          g_task_return_error (task, g_steal_pointer (&local_error));
          return;
        }
      g_task_return_pointer (task, g_steal_pointer (&list), g_object_unref);
      return;
    }

  if (keywords != NULL &&
      !gs_fdroid_search (GS_PLUGIN (self), gs_silo_wrapper_get_silo (silo_handle), keywords, list,
                         cancellable, &local_error))
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }
  if (category != NULL &&
      !gs_fdroid_add_category_apps (GS_PLUGIN (self), gs_silo_wrapper_get_silo (silo_handle), category, list,
                                    cancellable, &local_error))
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }

  g_task_return_pointer (task, g_steal_pointer (&list), g_object_unref);
}

void
gs_plugin_fdroid_list_apps_async (GsPlugin *plugin, GsAppQuery *query, GsPluginListAppsFlags flags,
                                  GsPluginEventCallback event_callback, void *event_user_data,
                                  GCancellable *cancellable, GAsyncReadyCallback callback, gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = gs_plugin_list_apps_data_new_task (plugin, query, flags, event_callback,
                                                             event_user_data, cancellable, callback, user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_list_apps_async);
  gs_worker_thread_queue (self->worker, gs_plugin_fdroid_priority (flags & GS_PLUGIN_LIST_APPS_FLAGS_INTERACTIVE),
                          list_apps_thread_cb, g_steal_pointer (&task));
}

GsAppList *
gs_plugin_fdroid_list_apps_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_pointer (G_TASK (result), error);
}

static void
refine_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  GsPluginRefineData *data = task_data;
  g_autoptr(GsSiloHandle) silo_handle = NULL;
  g_autoptr(GHashTable) installed = NULL;
  g_autoptr(GError) local_error = NULL;

  assert_in_worker (self);

  silo_handle = gs_plugin_fdroid_acquire_silo (self, cancellable, &local_error);
  if (silo_handle == NULL)
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }
  /* one scan per job: the same installed state for every app of the list */
  installed = gs_plugin_fdroid_scan_installed (self, gs_silo_wrapper_get_silo (silo_handle), &local_error);
  if (installed == NULL)
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }
  for (guint i = 0; i < gs_app_list_length (data->list); i++)
    {
      GsApp *app = gs_app_list_index (data->list, i);

      /* only our own apps; a repository is no catalogue entry (its data is complete) */
      if (!gs_app_has_management_plugin (app, GS_PLUGIN (self)) ||
          gs_app_get_kind (app) == AS_COMPONENT_KIND_REPOSITORY)
        continue;
      if (!refine_app (self, app, data->require_flags, silo_handle, installed, &local_error))
        {
          g_task_return_error (task, g_steal_pointer (&local_error));
          return;
        }
    }
  g_task_return_boolean (task, TRUE);
}

void
gs_plugin_fdroid_refine_async (GsPlugin *plugin, GsAppList *list, GsPluginRefineFlags job_flags,
                               GsPluginRefineRequireFlags require_flags, GsPluginEventCallback event_callback,
                               void *event_user_data, GCancellable *cancellable, GAsyncReadyCallback callback,
                               gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = gs_plugin_refine_data_new_task (plugin, list, job_flags, require_flags, event_callback,
                                                          event_user_data, cancellable, callback, user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_refine_async);
  gs_worker_thread_queue (self->worker, gs_plugin_fdroid_priority (job_flags & GS_PLUGIN_REFINE_FLAGS_INTERACTIVE),
                          refine_thread_cb, g_steal_pointer (&task));
}

gboolean
gs_plugin_fdroid_refine_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

static void
refine_categories_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  GsPluginRefineCategoriesData *data = task_data;
  g_autoptr(GsSiloHandle) silo_handle = NULL;
  g_autoptr(GError) local_error = NULL;

  assert_in_worker (self);

  silo_handle = gs_plugin_fdroid_acquire_silo (self, cancellable, &local_error);
  if (silo_handle == NULL ||
      !gs_appstream_refine_category_sizes (gs_silo_wrapper_get_silo (silo_handle), data->list, cancellable,
                                           &local_error))
    g_task_return_error (task, g_steal_pointer (&local_error));
  else
    g_task_return_boolean (task, TRUE);
}

void
gs_plugin_fdroid_refine_categories_async (GsPlugin *plugin, GPtrArray *list, GsPluginRefineCategoriesFlags flags,
                                          GsPluginEventCallback event_callback, void *event_user_data,
                                          GCancellable *cancellable, GAsyncReadyCallback callback,
                                          gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = gs_plugin_refine_categories_data_new_task (plugin, list, flags, event_callback,
                                                                     event_user_data, cancellable, callback,
                                                                     user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_refine_categories_async);
  /* Only the category sizes are added. */
  if (!(flags & GS_PLUGIN_REFINE_CATEGORIES_FLAGS_SIZE))
    {
      g_task_return_boolean (task, TRUE);
      return;
    }
  gs_worker_thread_queue (self->worker,
                          gs_plugin_fdroid_priority (flags & GS_PLUGIN_REFINE_CATEGORIES_FLAGS_INTERACTIVE),
                          refine_categories_thread_cb, g_steal_pointer (&task));
}

gboolean
gs_plugin_fdroid_refine_categories_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}
