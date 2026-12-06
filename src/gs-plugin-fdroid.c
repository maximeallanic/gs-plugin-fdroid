/* GNOME Software plugin: F-Droid repositories.
 *
 * Catalogue: gs-fdroid-convert (a separate process) turns each repository's
 * index into an AppStream catalogue.xml.gz; this plugin only ever loads those,
 * through one GsSiloWrapper, and never parses an index itself.
 *
 * Every vfunc runs in the plugin's worker thread, which owns the repository
 * list and the cache.
 *
 * Methods:     | Search, Category, Refresh, Installed, Updates, Install, Update, Uninstall, Launch,
 *              | Repositories (list, add, remove, enable, disable), UrlToApp (fdroidrepos://)
 * Refines:     | [id,name,summary,description,icon,screenshots,origin,...]
 */

#include <glib/gi18n.h>
#include <gnome-software.h>

#include "fdroid-atl.h"
#include "fdroid-repos.h"
#include "fdroid-state.h"
#include "gs-fdroid-silo.h"
#include "gs-plugin-fdroid-private.h"

G_DEFINE_FINAL_TYPE (GsPluginFdroid, gs_plugin_fdroid, GS_TYPE_PLUGIN)

static void
gs_plugin_fdroid_dispose (GObject *object)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (object);

  g_clear_object (&self->silo_wrapper);
  g_clear_object (&self->worker);

  G_OBJECT_CLASS (gs_plugin_fdroid_parent_class)->dispose (object);
}

static void
gs_plugin_fdroid_finalize (GObject *object)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (object);

  g_clear_pointer (&self->repos, g_ptr_array_unref);
  g_clear_pointer (&self->cache_dir, g_free);
  g_clear_pointer (&self->atl_data_base, g_free);
  g_clear_pointer (&self->state_path, g_free);
  g_clear_pointer (&self->apk_dir, g_free);
  g_clear_pointer (&self->atl_conf_path, g_free);
  g_clear_pointer (&self->repos_path, g_free);

  G_OBJECT_CLASS (gs_plugin_fdroid_parent_class)->finalize (object);
}

static void
gs_plugin_fdroid_init (GsPluginFdroid *self)
{
  self->silo_wrapper = gs_silo_wrapper_new (gs_fdroid_silo_build, self, NULL);
  self->atl_data_base = fdroid_state_default_atl_base ();
  self->state_path = fdroid_state_default_path ();
  self->atl_conf_path = fdroid_atl_default_conf_path ();
}

GsSiloWrapper *
gs_plugin_fdroid_acquire_silo (GsPluginFdroid *self, GCancellable *cancellable, GError **error)
{
  if (!gs_silo_wrapper_acquire (self->silo_wrapper, FALSE, cancellable, error))
    return NULL;
  return self->silo_wrapper;
}

static void
gs_plugin_fdroid_reload (GsPlugin *plugin)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);

  gs_silo_wrapper_invalidate (self->silo_wrapper);
}

static void
setup_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  g_autofree char *cache_file = NULL;
  g_autoptr(GsSiloHandle) silo_handle = NULL;
  g_autoptr(GError) local_error = NULL;

  assert_in_worker (self);

  /* <user cache>/gnome-software/fdroid/repos holds one directory per repository */
  cache_file = gs_utils_get_cache_filename ("fdroid", "repos",
                                            GS_UTILS_CACHE_FLAG_WRITEABLE | GS_UTILS_CACHE_FLAG_CREATE_DIRECTORY,
                                            &local_error);
  if (cache_file == NULL)
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }
  g_free (self->cache_dir);
  self->cache_dir = g_steal_pointer (&cache_file);

  /* downloaded APKs wait here while ATL installs them (made private by the install) */
  cache_file = gs_utils_get_cache_filename ("fdroid", "apk",
                                            GS_UTILS_CACHE_FLAG_WRITEABLE | GS_UTILS_CACHE_FLAG_CREATE_DIRECTORY,
                                            &local_error);
  if (cache_file == NULL)
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }
  g_free (self->apk_dir);
  self->apk_dir = g_steal_pointer (&cache_file);

  g_free (self->repos_path);
  self->repos_path = g_build_filename (g_get_user_config_dir (), "gnome-software-fdroid", "repos.conf", NULL);
  g_clear_pointer (&self->repos, g_ptr_array_unref);
  self->repos = fdroid_repos_load (self->repos_path, &local_error);
  if (self->repos == NULL)
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }

  /* Building the silo now surfaces a broken catalogue at start-up. */
  silo_handle = gs_plugin_fdroid_acquire_silo (self, cancellable, &local_error);
  if (silo_handle == NULL)
    g_task_return_error (task, g_steal_pointer (&local_error));
  else
    g_task_return_boolean (task, TRUE);
}

static void
gs_plugin_fdroid_setup_async (GsPlugin *plugin, GCancellable *cancellable, GAsyncReadyCallback callback,
                              gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = g_task_new (plugin, cancellable, callback, user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_setup_async);
  self->worker = gs_worker_thread_new ("gs-plugin-fdroid");
  gs_worker_thread_queue (self->worker, G_PRIORITY_DEFAULT, setup_thread_cb, g_steal_pointer (&task));
}

static gboolean
gs_plugin_fdroid_setup_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

static void
shutdown_cb (GObject *source_object, GAsyncResult *result, gpointer user_data)
{
  g_autoptr(GTask) task = G_TASK (user_data);
  GsPluginFdroid *self = g_task_get_source_object (task);
  g_autoptr(GsWorkerThread) worker = g_steal_pointer (&self->worker);
  g_autoptr(GError) local_error = NULL;

  if (!gs_worker_thread_shutdown_finish (worker, result, &local_error))
    g_task_return_error (task, g_steal_pointer (&local_error));
  else
    g_task_return_boolean (task, TRUE);
}

static void
gs_plugin_fdroid_shutdown_async (GsPlugin *plugin, GCancellable *cancellable, GAsyncReadyCallback callback,
                                 gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = g_task_new (self, cancellable, callback, user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_shutdown_async);
  gs_worker_thread_shutdown_async (self->worker, cancellable, shutdown_cb, g_steal_pointer (&task));
}

static gboolean
gs_plugin_fdroid_shutdown_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

static void
gs_plugin_fdroid_class_init (GsPluginFdroidClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GsPluginClass *plugin_class = GS_PLUGIN_CLASS (klass);

  object_class->dispose = gs_plugin_fdroid_dispose;
  object_class->finalize = gs_plugin_fdroid_finalize;

  plugin_class->reload = gs_plugin_fdroid_reload;
  plugin_class->setup_async = gs_plugin_fdroid_setup_async;
  plugin_class->setup_finish = gs_plugin_fdroid_setup_finish;
  plugin_class->shutdown_async = gs_plugin_fdroid_shutdown_async;
  plugin_class->shutdown_finish = gs_plugin_fdroid_shutdown_finish;
  plugin_class->refresh_metadata_async = gs_plugin_fdroid_refresh_metadata_async;
  plugin_class->refresh_metadata_finish = gs_plugin_fdroid_refresh_metadata_finish;
  plugin_class->list_apps_async = gs_plugin_fdroid_list_apps_async;
  plugin_class->list_apps_finish = gs_plugin_fdroid_list_apps_finish;
  plugin_class->refine_async = gs_plugin_fdroid_refine_async;
  plugin_class->refine_finish = gs_plugin_fdroid_refine_finish;
  plugin_class->refine_categories_async = gs_plugin_fdroid_refine_categories_async;
  plugin_class->refine_categories_finish = gs_plugin_fdroid_refine_categories_finish;
  plugin_class->install_apps_async = gs_plugin_fdroid_install_apps_async;
  plugin_class->install_apps_finish = gs_plugin_fdroid_install_apps_finish;
  plugin_class->update_apps_async = gs_plugin_fdroid_update_apps_async;
  plugin_class->update_apps_finish = gs_plugin_fdroid_update_apps_finish;
  plugin_class->uninstall_apps_async = gs_plugin_fdroid_uninstall_apps_async;
  plugin_class->uninstall_apps_finish = gs_plugin_fdroid_uninstall_apps_finish;
  plugin_class->launch_async = gs_plugin_fdroid_launch_async;
  plugin_class->launch_finish = gs_plugin_fdroid_launch_finish;
  plugin_class->install_repository_async = gs_plugin_fdroid_install_repository_async;
  plugin_class->install_repository_finish = gs_plugin_fdroid_install_repository_finish;
  plugin_class->remove_repository_async = gs_plugin_fdroid_remove_repository_async;
  plugin_class->remove_repository_finish = gs_plugin_fdroid_remove_repository_finish;
  plugin_class->enable_repository_async = gs_plugin_fdroid_enable_repository_async;
  plugin_class->enable_repository_finish = gs_plugin_fdroid_enable_repository_finish;
  plugin_class->disable_repository_async = gs_plugin_fdroid_disable_repository_async;
  plugin_class->disable_repository_finish = gs_plugin_fdroid_disable_repository_finish;
  plugin_class->url_to_app_async = gs_plugin_fdroid_url_to_app_async;
  plugin_class->url_to_app_finish = gs_plugin_fdroid_url_to_app_finish;
}

GType
gs_plugin_query_type (void)
{
  return GS_TYPE_PLUGIN_FDROID;
}
