/* Shared by the files that make up the plugin: state and the vfuncs that live
 * outside gs-plugin-fdroid.c. */
#pragma once

#include <gnome-software.h>
#include "gs-plugin-fdroid.h"

G_BEGIN_DECLS

struct _GsPluginFdroid
{
  GsPlugin parent;

  /* All the fields below are only touched from @worker once setup has run. */
  GsWorkerThread *worker;     /* (owned) */
  GsSiloWrapper *silo_wrapper; /* (owned) */
  GPtrArray *repos;           /* (owned) (element-type FdroidRepo) */
  char *cache_dir;            /* (owned) <cache>/<sha256(url)>/ per repository lives below */
  char *atl_data_base;        /* (owned) where ATL keeps _installed_apks_ */
  char *state_path;           /* (owned) state.conf, see fdroid-state.h */
  char *apk_dir;              /* (owned) <cache>/gnome-software/fdroid/apk, downloaded APKs while they are installed */
  char *repos_path;           /* (owned) repos.conf, see fdroid-repos.h */
  char *atl_conf_path;        /* (owned) atl.conf, see fdroid-atl.h */
};

#define assert_in_worker(self) g_assert (gs_worker_thread_is_in_worker_context ((self)->worker))

static inline gint
gs_plugin_fdroid_priority (gboolean interactive)
{
  return interactive ? G_PRIORITY_DEFAULT : G_PRIORITY_LOW;
}

/* On success, release the result with gs_silo_wrapper_release () (or let a
 * GsSiloHandle autoptr do it). Worker thread only. */
GsSiloWrapper *gs_plugin_fdroid_acquire_silo (GsPluginFdroid *self, GCancellable *cancellable, GError **error);

/* fdroid_state_scan (), with the hand-installed APKs that are a release of
 * @silo adopted (gs-fdroid-adopt.h). Worker thread only. */
GHashTable *gs_plugin_fdroid_scan_installed (GsPluginFdroid *self, XbSilo *silo, GError **error);

void gs_plugin_fdroid_refresh_metadata_async (GsPlugin *plugin, guint64 cache_age_secs,
                                              GsPluginRefreshMetadataFlags flags,
                                              GsPluginEventCallback event_callback, void *event_user_data,
                                              GCancellable *cancellable, GAsyncReadyCallback callback,
                                              gpointer user_data);
gboolean gs_plugin_fdroid_refresh_metadata_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_list_apps_async (GsPlugin *plugin, GsAppQuery *query, GsPluginListAppsFlags flags,
                                       GsPluginEventCallback event_callback, void *event_user_data,
                                       GCancellable *cancellable, GAsyncReadyCallback callback,
                                       gpointer user_data);
GsAppList *gs_plugin_fdroid_list_apps_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_refine_async (GsPlugin *plugin, GsAppList *list, GsPluginRefineFlags job_flags,
                                    GsPluginRefineRequireFlags require_flags,
                                    GsPluginEventCallback event_callback, void *event_user_data,
                                    GCancellable *cancellable, GAsyncReadyCallback callback,
                                    gpointer user_data);
gboolean gs_plugin_fdroid_refine_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_refine_categories_async (GsPlugin *plugin, GPtrArray *list,
                                               GsPluginRefineCategoriesFlags flags,
                                               GsPluginEventCallback event_callback, void *event_user_data,
                                               GCancellable *cancellable, GAsyncReadyCallback callback,
                                               gpointer user_data);
gboolean gs_plugin_fdroid_refine_categories_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_install_apps_async (GsPlugin *plugin, GsAppList *apps, GsPluginInstallAppsFlags flags,
                                          GsPluginProgressCallback progress_callback, gpointer progress_user_data,
                                          GsPluginEventCallback event_callback, void *event_user_data,
                                          GsPluginAppNeedsUserActionCallback app_needs_user_action_callback,
                                          gpointer app_needs_user_action_data, GCancellable *cancellable,
                                          GAsyncReadyCallback callback, gpointer user_data);
gboolean gs_plugin_fdroid_install_apps_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_update_apps_async (GsPlugin *plugin, GsAppList *apps, GsPluginUpdateAppsFlags flags,
                                         GsPluginProgressCallback progress_callback, gpointer progress_user_data,
                                         GsPluginEventCallback event_callback, void *event_user_data,
                                         GsPluginAppNeedsUserActionCallback app_needs_user_action_callback,
                                         gpointer app_needs_user_action_data, GCancellable *cancellable,
                                         GAsyncReadyCallback callback, gpointer user_data);
gboolean gs_plugin_fdroid_update_apps_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_uninstall_apps_async (GsPlugin *plugin, GsAppList *apps, GsPluginUninstallAppsFlags flags,
                                            GsPluginProgressCallback progress_callback, gpointer progress_user_data,
                                            GsPluginEventCallback event_callback, void *event_user_data,
                                            GsPluginAppNeedsUserActionCallback app_needs_user_action_callback,
                                            gpointer app_needs_user_action_data, GCancellable *cancellable,
                                            GAsyncReadyCallback callback, gpointer user_data);
gboolean gs_plugin_fdroid_uninstall_apps_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_launch_async (GsPlugin *plugin, GsApp *app, GsPluginLaunchFlags flags,
                                    GCancellable *cancellable, GAsyncReadyCallback callback, gpointer user_data);
gboolean gs_plugin_fdroid_launch_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_install_repository_async (GsPlugin *plugin, GsApp *repository,
                                                GsPluginManageRepositoryFlags flags, GsPluginEventCallback event_callback,
                                                void *event_user_data, GCancellable *cancellable,
                                                GAsyncReadyCallback callback, gpointer user_data);
gboolean gs_plugin_fdroid_install_repository_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_remove_repository_async (GsPlugin *plugin, GsApp *repository,
                                               GsPluginManageRepositoryFlags flags, GsPluginEventCallback event_callback,
                                               void *event_user_data, GCancellable *cancellable,
                                               GAsyncReadyCallback callback, gpointer user_data);
gboolean gs_plugin_fdroid_remove_repository_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_enable_repository_async (GsPlugin *plugin, GsApp *repository,
                                               GsPluginManageRepositoryFlags flags, GsPluginEventCallback event_callback,
                                               void *event_user_data, GCancellable *cancellable,
                                               GAsyncReadyCallback callback, gpointer user_data);
gboolean gs_plugin_fdroid_enable_repository_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_disable_repository_async (GsPlugin *plugin, GsApp *repository,
                                                GsPluginManageRepositoryFlags flags, GsPluginEventCallback event_callback,
                                                void *event_user_data, GCancellable *cancellable,
                                                GAsyncReadyCallback callback, gpointer user_data);
gboolean gs_plugin_fdroid_disable_repository_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

void gs_plugin_fdroid_url_to_app_async (GsPlugin *plugin, const char *url, GsPluginUrlToAppFlags flags,
                                        GsPluginEventCallback event_callback, void *event_user_data,
                                        GCancellable *cancellable, GAsyncReadyCallback callback, gpointer user_data);
GsAppList *gs_plugin_fdroid_url_to_app_finish (GsPlugin *plugin, GAsyncResult *result, GError **error);

G_END_DECLS
