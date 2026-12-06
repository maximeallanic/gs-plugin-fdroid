/* Repositories in GNOME Software's Repositories dialog: add (a link or the
 * dialog), remove, enable, disable, and fdroidrepos:// links.
 *
 * The dialog lists repositories through list_apps (see gs-plugin-fdroid-query.c)
 * and drives the four manage_repository operations below. Each one runs in the
 * worker thread, which owns self->repos: it changes repos.conf and the list
 * together, invalidates the silo so that search follows at once, and tells GNOME
 * Software through gs_plugin_repository_changed (). */

#include <glib/gi18n.h>
#include <gnome-software.h>

#include "fdroid-suggested.h"
#include "gs-fdroid-fetch.h"
#include "gs-fdroid-repo-app.h"
#include "gs-fdroid-repos-manage.h"
#include "gs-plugin-fdroid-private.h"

#define MANAGE_OPERATIONS (GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_INSTALL | GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_REMOVE | \
                           GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_ENABLE | GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_DISABLE)

/* Enabling a repository that is not configured is the one click on a suggested repository
 * (fdroid-suggested.h): it is added, after its entry.jar is verified. Any other unknown
 * repository is refused here: only the add path takes a repository the user typed. */
static gboolean
enable_or_add_suggested (GsFdroidRepoStore *store, const FdroidRepo *repo, GCancellable *cancellable, GError **error)
{
  g_autoptr(FdroidRepo) suggested = NULL;

  if (fdroid_repos_find_by_url (store->repos, repo->url) != NULL)
    return gs_fdroid_repos_set_enabled (store, repo->url, TRUE, error);
  suggested = fdroid_suggested_find (repo->url, repo->fingerprint);
  if (suggested == NULL)
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_NOT_SUPPORTED, _("%s is not a configured repository"),
                   repo->name);
      return FALSE;
    }
  return gs_fdroid_repos_add (store, suggested, cancellable, error);
}

static gboolean
run_operation (GsPluginFdroid *self, GsPluginManageRepositoryData *data, GCancellable *cancellable, GError **error)
{
  g_autoptr(FdroidRepo) repo = gs_fdroid_repo_app_get_repo (data->repository, error);
  GsFdroidRepoStore store = { self->repos, self->repos_path, self->cache_dir, gs_fdroid_fetch, FALSE };
  GsAppState done = GS_APP_STATE_UNKNOWN;
  GsAppState during = GS_APP_STATE_UNKNOWN;
  gboolean ok = FALSE;

  if (repo == NULL)
    return FALSE;
  switch (data->flags & MANAGE_OPERATIONS)
    {
    case GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_INSTALL:
      during = GS_APP_STATE_INSTALLING;
      done = GS_APP_STATE_INSTALLED;
      break;
    case GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_ENABLE:
      during = GS_APP_STATE_INSTALLING;
      done = GS_APP_STATE_INSTALLED;
      break;
    case GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_DISABLE:
      during = GS_APP_STATE_REMOVING;
      done = GS_APP_STATE_AVAILABLE;
      break;
    case GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_REMOVE:
      during = GS_APP_STATE_REMOVING;
      done = GS_APP_STATE_UNAVAILABLE;
      break;
    default:
      g_set_error_literal (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_NOT_SUPPORTED,
                           "A repository operation needs exactly one of install, remove, enable or disable");
      return FALSE;
    }

  /* a suggested repository that is not configured has nothing to remove or disable: it stays on offer */
  if ((data->flags & (GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_REMOVE | GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_DISABLE)) != 0 &&
      fdroid_suggested_is_pending (self->repos, repo->url, repo->fingerprint))
    {
      gs_app_set_state (data->repository, GS_APP_STATE_AVAILABLE);
      return TRUE;
    }

  gs_app_set_state (data->repository, during);
  switch (data->flags & MANAGE_OPERATIONS)
    {
    case GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_INSTALL:
      ok = gs_fdroid_repos_add (&store, repo, cancellable, error);
      break;
    case GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_ENABLE:
      ok = enable_or_add_suggested (&store, repo, cancellable, error);
      break;
    case GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_DISABLE:
      ok = gs_fdroid_repos_set_enabled (&store, repo->url, FALSE, error);
      break;
    default:
      ok = gs_fdroid_repos_remove (&store, repo->url, error);
      break;
    }
  self->repos = store.repos;
  if (store.changed)
    {
      /* The list changed even when the call reports an error (only the cache of a
       * removed repository was left behind): search, categories and the dialog
       * must follow, and the app takes its post-operation state. */
      gs_app_set_state (data->repository, done);
      gs_silo_wrapper_invalidate (self->silo_wrapper);
      gs_plugin_repository_changed (GS_PLUGIN (self), data->repository);
    }
  else if (!ok)
    gs_app_set_state_recover (data->repository);
  return ok;
}

static void
manage_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  g_autoptr(GError) local_error = NULL;

  assert_in_worker (self);
  if (run_operation (self, task_data, cancellable, &local_error))
    g_task_return_boolean (task, TRUE);
  else
    g_task_return_error (task, g_steal_pointer (&local_error));
}

static void
queue_manage (GsPlugin *plugin, GsApp *repository, GsPluginManageRepositoryFlags flags,
              GsPluginEventCallback event_callback, void *event_user_data, GCancellable *cancellable,
              GAsyncReadyCallback callback, gpointer user_data, gpointer source_tag)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = gs_plugin_manage_repository_data_new_task (plugin, repository, flags, event_callback,
                                                                     event_user_data, cancellable, callback,
                                                                     user_data);

  g_task_set_source_tag (task, source_tag);
  /* only the repositories this plugin made */
  if (!gs_app_has_management_plugin (repository, plugin))
    {
      g_task_return_boolean (task, TRUE);
      return;
    }
  gs_worker_thread_queue (self->worker,
                          gs_plugin_fdroid_priority (flags & GS_PLUGIN_MANAGE_REPOSITORY_FLAGS_INTERACTIVE),
                          manage_thread_cb, g_steal_pointer (&task));
}

#define DEFINE_MANAGE_VFUNC(op)                                                                              \
  void gs_plugin_fdroid_##op##_repository_async (GsPlugin *plugin, GsApp *repository,                       \
                                                 GsPluginManageRepositoryFlags flags,                        \
                                                 GsPluginEventCallback event_callback, void *event_user_data, \
                                                 GCancellable *cancellable, GAsyncReadyCallback callback,    \
                                                 gpointer user_data)                                         \
  {                                                                                                          \
    queue_manage (plugin, repository, flags, event_callback, event_user_data, cancellable, callback,         \
                  user_data, gs_plugin_fdroid_##op##_repository_async);                                      \
  }                                                                                                          \
  gboolean gs_plugin_fdroid_##op##_repository_finish (GsPlugin *plugin, GAsyncResult *result, GError **error) \
  {                                                                                                          \
    return g_task_propagate_boolean (G_TASK (result), error);                                                \
  }

DEFINE_MANAGE_VFUNC (install)
DEFINE_MANAGE_VFUNC (remove)
DEFINE_MANAGE_VFUNC (enable)
DEFINE_MANAGE_VFUNC (disable)

static void
url_to_app_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  GsPluginUrlToAppData *data = task_data;
  g_autoptr(GsAppList) list = gs_app_list_new ();
  g_autoptr(GsApp) app = NULL;
  g_autoptr(GError) local_error = NULL;
  gboolean handled = FALSE;

  assert_in_worker (self);
  app = gs_fdroid_repo_app_for_link (GS_PLUGIN (self), self->repos, data->url, &handled, &local_error);
  if (handled && app == NULL)
    {
      g_task_return_error (task, g_steal_pointer (&local_error));
      return;
    }
  /* a URL that is not an F-Droid repository link is not an error: an empty
   * list lets the other plugins answer */
  if (app != NULL)
    gs_app_list_add (list, app);
  g_task_return_pointer (task, g_steal_pointer (&list), g_object_unref);
}

void
gs_plugin_fdroid_url_to_app_async (GsPlugin *plugin, const char *url, GsPluginUrlToAppFlags flags,
                                   GsPluginEventCallback event_callback, void *event_user_data,
                                   GCancellable *cancellable, GAsyncReadyCallback callback, gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = gs_plugin_url_to_app_data_new_task (plugin, url, flags, event_callback, event_user_data,
                                                              cancellable, callback, user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_url_to_app_async);
  gs_worker_thread_queue (self->worker, gs_plugin_fdroid_priority (flags & GS_PLUGIN_URL_TO_APP_FLAGS_INTERACTIVE),
                          url_to_app_thread_cb, g_steal_pointer (&task));
}

GsAppList *
gs_plugin_fdroid_url_to_app_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_pointer (G_TASK (result), error);
}
