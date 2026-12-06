/* install, update, uninstall and launch. The pipeline itself (download, hash,
 * signer, ATL, state) lives in fdroid-install.c, which knows nothing of GNOME
 * Software; this file maps a GsApp to a catalogue offer and back. */

#include <glib/gi18n.h>
#include <gnome-software.h>

#include "fdroid-atl.h"
#include "fdroid-install.h"
#include "gs-fdroid-download.h"
#include "gs-fdroid-installed.h"
#include "gs-fdroid-refine.h"
#include "gs-plugin-fdroid-private.h"

/* ---- the offer of one app ------------------------------------------------ */

typedef struct {
  char *repo;
  char *apk_url;
  char *apk_sha256;
  char *version;
  guint64 apk_size;
  gint64 version_code;
  char **signers;
  char **permissions;
  char **anti_features;
  char **categories;
} Offer;

static void
offer_clear (Offer *offer)
{
  g_free (offer->repo);
  g_free (offer->apk_url);
  g_free (offer->apk_sha256);
  g_free (offer->version);
  g_strfreev (offer->signers);
  g_strfreev (offer->permissions);
  g_strfreev (offer->anti_features);
  g_strfreev (offer->categories);
}
G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (Offer, offer_clear)

static char *
custom_text (XbNode *component, const char *key)
{
  g_autofree char *xpath = g_strdup_printf ("custom/value[@key='%s']", key);

  return g_strdup (xb_node_query_text (component, xpath, NULL));
}

/* The freedesktop categories the converter mapped from the F-Droid ones. */
static char **
component_categories (XbNode *component)
{
  g_autoptr(GPtrArray) nodes = xb_node_query (component, "categories/category", 0, NULL);
  GPtrArray *list = g_ptr_array_new ();

  for (guint i = 0; nodes != NULL && i < nodes->len; i++)
    {
      const char *text = xb_node_get_text (g_ptr_array_index (nodes, i));

      if (text != NULL && text[0] != '\0')
        g_ptr_array_add (list, g_strdup (text));
    }
  g_ptr_array_add (list, NULL);
  return (char **) g_ptr_array_free (list, FALSE);
}

/* What the catalogue of @repo offers for @app. */
static gboolean
find_offer (XbSilo *silo, GsApp *app, const char *repo, Offer *offer, GError **error)
{
  g_autoptr(XbNode) component = gs_fdroid_find_component (silo, gs_app_get_id (app), repo, error);
  g_autofree char *code = NULL;
  g_autofree char *size = NULL;

  if (component == NULL)
    {
      if (error != NULL && *error == NULL)
        g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED, _("%s is not offered by the repository %s"),
                     gs_app_get_name (app) != NULL ? gs_app_get_name (app) : gs_app_get_id (app),
                     repo != NULL ? repo : "?");
      return FALSE;
    }
  offer->repo = g_strdup (repo);
  offer->apk_url = custom_text (component, "fdroid::apk-url");
  offer->apk_sha256 = custom_text (component, "fdroid::apk-sha256");
  offer->version = g_strdup (xb_node_query_attr (component, "releases/release", "version", NULL));
  code = custom_text (component, "fdroid::version-code");
  size = custom_text (component, "fdroid::apk-size");
  if (size != NULL && !g_ascii_string_to_unsigned (size, 10, 0, G_MAXUINT64, &offer->apk_size, NULL))
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED, _("The catalogue entry of %s has no valid size"),
                   gs_app_get_id (app));
      return FALSE;
    }
  offer->signers = gs_fdroid_component_list (component, "fdroid::signer");
  offer->permissions = gs_fdroid_component_list (component, "fdroid::permissions");
  offer->anti_features = gs_fdroid_component_list (component, "fdroid::anti-features");
  offer->categories = component_categories (component);
  if (code == NULL || !g_ascii_string_to_signed (code, 10, 1, G_MAXINT64, &offer->version_code, NULL))
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED,
                   _("The catalogue entry of %s has no valid version code"), gs_app_get_id (app));
      return FALSE;
    }
  return TRUE;
}

/* ---- errors -------------------------------------------------------------- */

/* GNOME Software expects GsPluginError, or a GIO error it can convert. */
static void
return_error (GTask *task, GError *error)
{
  if (error->domain != GS_PLUGIN_ERROR && !gs_utils_error_convert_gio (&error))
    {
      g_autoptr(GError) wrapped = g_error_new_literal (GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED, error->message);

      g_error_free (error);
      g_task_return_error (task, g_steal_pointer (&wrapped));
      return;
    }
  g_task_return_error (task, error);
}

static const char *
app_name (GsApp *app)
{
  return gs_app_get_name (app) != NULL ? gs_app_get_name (app) : gs_app_get_id (app);
}

/* ---- the context of a job ------------------------------------------------ */

static void
set_app_progress (guint64 done, guint64 total, gpointer user_data)
{
  GsApp *app = user_data;

  if (total > 0)
    gs_app_set_progress (app, (guint) MIN (100, done * 100 / total));
  else
    gs_app_set_progress (app, GS_APP_PROGRESS_UNKNOWN);
}

static gboolean
make_context (GsPluginFdroid *self, FdroidInstallContext *ctx, FdroidAtl **atl, GError **error)
{
  *atl = fdroid_atl_load (self->atl_conf_path, error);
  if (*atl == NULL)
    return FALSE;
  *ctx = (FdroidInstallContext) { *atl, self->apk_dir, self->atl_data_base, self->state_path, gs_fdroid_download };
  return TRUE;
}

/* ---- install and update -------------------------------------------------- */

static gboolean
install_one (GsPluginFdroid *self, XbSilo *silo, GHashTable *installed_state, GsApp *app, gboolean is_update,
             gboolean interactive, FdroidInstallPhase phase, GCancellable *cancellable, GError **error)
{
  FdroidInstalled *installed = g_hash_table_lookup (installed_state, gs_app_get_id (app));
  g_autoptr(FdroidAtl) atl = NULL;
  g_auto(Offer) offer = { 0 };
  FdroidInstallContext ctx;
  FdroidInstallRequest request;
  g_autoptr(GError) local = NULL;
  const char *repo = is_update && installed != NULL ? installed->repo : gs_app_get_origin (app);
  gboolean ok;

  /* The same package offered by another repository is not "already installed": it goes on to the install check,
   * which says which repository has it and whether the two sign it with the same key. */
  if (!is_update && installed != NULL &&
      (g_strcmp0 (installed->repo, repo) == 0 || g_strcmp0 (installed->repo, FDROID_REPO_LOCAL) == 0))
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED, _("%s is already installed"), app_name (app));
      return FALSE;
    }
  if (is_update && installed == NULL)
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED, _("%s is not installed, so it cannot be updated"),
                   app_name (app));
      return FALSE;
    }
  if (!make_context (self, &ctx, &atl, error) || !find_offer (silo, app, repo, &offer, error))
    return FALSE;

  request = (FdroidInstallRequest) {
    .package = gs_app_get_id (app), .display_name = app_name (app), .repo = offer.repo, .version = offer.version,
    .version_code = offer.version_code, .apk_url = offer.apk_url, .apk_sha256 = offer.apk_sha256, .apk_size = offer.apk_size,
    .phase = phase,
    .signers = (const char *const *) offer.signers, .permissions = (const char *const *) offer.permissions,
    .anti_features = (const char *const *) offer.anti_features,
    .categories = (const char *const *) offer.categories, .consent = interactive,
  };

  /* the download phase only fetches: the app stays what it was */
  if (phase != FDROID_PHASE_DOWNLOAD)
    gs_app_set_state (app, GS_APP_STATE_INSTALLING);
  gs_app_set_progress (app, 0);
  gs_app_set_allow_cancel (app, TRUE);
  ok = fdroid_install_apk (&ctx, &request, installed, set_app_progress, app, cancellable, &local);
  gs_app_set_allow_cancel (app, FALSE);
  if (!ok)
    {
      if (phase != FDROID_PHASE_DOWNLOAD)
        gs_app_set_state_recover (app);
      gs_app_set_progress (app, GS_APP_PROGRESS_UNKNOWN);
      g_propagate_error (error, g_steal_pointer (&local));
      return FALSE;
    }
  if (phase == FDROID_PHASE_DOWNLOAD)
    {
      gs_app_set_progress (app, GS_APP_PROGRESS_UNKNOWN);
      return TRUE;
    }
  gs_app_set_state (app, GS_APP_STATE_INSTALLED);
  gs_app_set_progress (app, GS_APP_PROGRESS_UNKNOWN);
  if (offer.version != NULL)
    gs_app_set_version (app, offer.version);
  gs_app_set_update_version (app, NULL);
  gs_app_set_update_details_markup (app, NULL);
  gs_app_remove_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS);
  return TRUE;
}

typedef struct {
  GsAppList *apps;
  gboolean is_update;
  gboolean interactive;
  FdroidInstallPhase phase;
} InstallJob;

static void
install_job_free (InstallJob *job)
{
  g_clear_object (&job->apps);
  g_free (job);
}

static void
install_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  InstallJob *job = task_data;
  g_autoptr(GsSiloHandle) silo_handle = NULL;
  g_autoptr(GHashTable) installed_state = NULL;
  g_autoptr(GError) local = NULL;

  assert_in_worker (self);
  silo_handle = gs_plugin_fdroid_acquire_silo (self, cancellable, &local);
  if (silo_handle == NULL)
    {
      return_error (task, g_steal_pointer (&local));
      return;
    }
  for (guint i = 0; i < gs_app_list_length (job->apps); i++)
    {
      GsApp *app = gs_app_list_index (job->apps, i);

      if (!gs_app_has_management_plugin (app, GS_PLUGIN (self)))
        continue;
      /* a fresh scan per app: the previous one has just changed it */
      g_clear_pointer (&installed_state, g_hash_table_unref);
      installed_state = gs_plugin_fdroid_scan_installed (self, gs_silo_wrapper_get_silo (silo_handle), &local);
      if (installed_state == NULL ||
          !install_one (self, gs_silo_wrapper_get_silo (silo_handle), installed_state, app, job->is_update,
                        job->interactive, job->phase, cancellable, &local))
        {
          return_error (task, g_steal_pointer (&local));
          return;
        }
    }
  g_task_return_boolean (task, TRUE);
}

static void
queue_install (GsPlugin *plugin, GTask *task, gpointer source_tag, GsAppList *apps, gboolean is_update,
               gboolean interactive, FdroidInstallPhase phase)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  InstallJob *job = g_new0 (InstallJob, 1);

  job->apps = g_object_ref (apps);
  job->is_update = is_update;
  job->interactive = interactive;
  job->phase = phase;
  g_task_set_source_tag (task, source_tag);
  g_task_set_task_data (task, job, (GDestroyNotify) install_job_free);
  gs_worker_thread_queue (self->worker, gs_plugin_fdroid_priority (interactive), install_thread_cb, task);
}

void
gs_plugin_fdroid_install_apps_async (GsPlugin *plugin, GsAppList *apps, GsPluginInstallAppsFlags flags,
                                     GsPluginProgressCallback progress_callback, gpointer progress_user_data,
                                     GsPluginEventCallback event_callback, void *event_user_data,
                                     GsPluginAppNeedsUserActionCallback app_needs_user_action_callback,
                                     gpointer app_needs_user_action_data, GCancellable *cancellable,
                                     GAsyncReadyCallback callback, gpointer user_data)
{
  GTask *task = g_task_new (plugin, cancellable, callback, user_data);

  /* NO_APPLY: only download, NO_DOWNLOAD: apply what was downloaded (GNOME
   * Software never sets both, see GsPluginJobInstallApps). */
  queue_install (plugin, task, gs_plugin_fdroid_install_apps_async, apps, FALSE,
                 (flags & GS_PLUGIN_INSTALL_APPS_FLAGS_INTERACTIVE) != 0,
                 (flags & GS_PLUGIN_INSTALL_APPS_FLAGS_NO_APPLY) ? FDROID_PHASE_DOWNLOAD
                 : (flags & GS_PLUGIN_INSTALL_APPS_FLAGS_NO_DOWNLOAD) ? FDROID_PHASE_APPLY : FDROID_PHASE_ALL);
}

gboolean
gs_plugin_fdroid_install_apps_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

void
gs_plugin_fdroid_update_apps_async (GsPlugin *plugin, GsAppList *apps, GsPluginUpdateAppsFlags flags,
                                    GsPluginProgressCallback progress_callback, gpointer progress_user_data,
                                    GsPluginEventCallback event_callback, void *event_user_data,
                                    GsPluginAppNeedsUserActionCallback app_needs_user_action_callback,
                                    gpointer app_needs_user_action_data, GCancellable *cancellable,
                                    GAsyncReadyCallback callback, gpointer user_data)
{
  GTask *task = g_task_new (plugin, cancellable, callback, user_data);

  queue_install (plugin, task, gs_plugin_fdroid_update_apps_async, apps, TRUE,
                 (flags & GS_PLUGIN_UPDATE_APPS_FLAGS_INTERACTIVE) != 0,
                 (flags & GS_PLUGIN_UPDATE_APPS_FLAGS_NO_APPLY) ? FDROID_PHASE_DOWNLOAD
                 : (flags & GS_PLUGIN_UPDATE_APPS_FLAGS_NO_DOWNLOAD) ? FDROID_PHASE_APPLY : FDROID_PHASE_ALL);
}

gboolean
gs_plugin_fdroid_update_apps_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

/* ---- uninstall ----------------------------------------------------------- */

static gboolean
uninstall_one (GsPluginFdroid *self, GsApp *app, GCancellable *cancellable, GError **error)
{
  g_autoptr(FdroidAtl) atl = NULL;
  FdroidInstallContext ctx;
  g_autoptr(GError) local = NULL;
  gboolean by_hand = g_strcmp0 (gs_app_get_origin (app), FDROID_REPO_LOCAL) == 0;

  if (!make_context (self, &ctx, &atl, error))
    return FALSE;
  gs_app_set_state (app, GS_APP_STATE_REMOVING);
  if (!fdroid_uninstall_package (&ctx, gs_app_get_id (app), app_name (app), cancellable, &local))
    {
      gs_app_set_state_recover (app);
      g_propagate_error (error, g_steal_pointer (&local));
      return FALSE;
    }
  /* a hand-installed app has no catalogue entry to go back to */
  gs_app_set_state (app, by_hand ? GS_APP_STATE_UNAVAILABLE : GS_APP_STATE_AVAILABLE);
  return TRUE;
}

static void
uninstall_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (source_object);
  GsAppList *apps = task_data;
  g_autoptr(GError) local = NULL;

  assert_in_worker (self);
  for (guint i = 0; i < gs_app_list_length (apps); i++)
    {
      GsApp *app = gs_app_list_index (apps, i);

      if (!gs_app_has_management_plugin (app, GS_PLUGIN (self)))
        continue;
      if (!uninstall_one (self, app, cancellable, &local))
        {
          return_error (task, g_steal_pointer (&local));
          return;
        }
    }
  g_task_return_boolean (task, TRUE);
}

void
gs_plugin_fdroid_uninstall_apps_async (GsPlugin *plugin, GsAppList *apps, GsPluginUninstallAppsFlags flags,
                                       GsPluginProgressCallback progress_callback, gpointer progress_user_data,
                                       GsPluginEventCallback event_callback, void *event_user_data,
                                       GsPluginAppNeedsUserActionCallback app_needs_user_action_callback,
                                       gpointer app_needs_user_action_data, GCancellable *cancellable,
                                       GAsyncReadyCallback callback, gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = g_task_new (plugin, cancellable, callback, user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_uninstall_apps_async);
  g_task_set_task_data (task, g_object_ref (apps), g_object_unref);
  gs_worker_thread_queue (self->worker,
                          gs_plugin_fdroid_priority (flags & GS_PLUGIN_UNINSTALL_APPS_FLAGS_INTERACTIVE),
                          uninstall_thread_cb, g_steal_pointer (&task));
}

gboolean
gs_plugin_fdroid_uninstall_apps_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

/* ---- launch -------------------------------------------------------------- */

static void
launch_thread_cb (GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
  GsApp *app = task_data;
  g_autoptr(GError) local = NULL;

  if (!fdroid_launch_package (gs_app_get_id (app), app_name (app), &local))
    return_error (task, g_steal_pointer (&local));
  else
    g_task_return_boolean (task, TRUE);
}

void
gs_plugin_fdroid_launch_async (GsPlugin *plugin, GsApp *app, GsPluginLaunchFlags flags, GCancellable *cancellable,
                               GAsyncReadyCallback callback, gpointer user_data)
{
  GsPluginFdroid *self = GS_PLUGIN_FDROID (plugin);
  g_autoptr(GTask) task = g_task_new (plugin, cancellable, callback, user_data);

  g_task_set_source_tag (task, gs_plugin_fdroid_launch_async);
  g_task_set_task_data (task, g_object_ref (app), g_object_unref);
  gs_worker_thread_queue (self->worker, gs_plugin_fdroid_priority (flags & GS_PLUGIN_LAUNCH_FLAGS_INTERACTIVE),
                          launch_thread_cb, g_steal_pointer (&task));
}

gboolean
gs_plugin_fdroid_launch_finish (GsPlugin *plugin, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}
