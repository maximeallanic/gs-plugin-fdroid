#include "fdroid-state.h"
#include "gs-fdroid-create.h"
#include "gs-fdroid-listing.h"
#include "gs-fdroid-refine.h"

static GsApp *
create_installed_app (GsPlugin *plugin, XbSilo *silo, const FdroidInstalled *installed, GError **error)
{
  g_autoptr(XbNode) component = NULL;

  if (g_strcmp0 (installed->repo, FDROID_REPO_LOCAL) != 0)
    {
      component = gs_fdroid_find_component (silo, installed->package, installed->repo, error);
      if (component == NULL && error != NULL && *error != NULL)
        return NULL;
    }
  if (component != NULL)
    return gs_fdroid_create_app (plugin, silo, component, error);
  return gs_fdroid_create_bare_app (plugin, installed->package, installed->repo);
}

gboolean
gs_fdroid_list_installed (GsPlugin *plugin, XbSilo *silo, const char *silo_filename, AsComponentScope scope,
                          GHashTable *installed_by_desktopid, GHashTable *installed_state, gboolean only_updates,
                          GsAppList *list, GError **error)
{
  g_autoptr(GList) packages = g_list_sort (g_hash_table_get_keys (installed_state), (GCompareFunc) g_strcmp0);

  for (GList *l = packages; l != NULL; l = l->next)
    {
      g_autoptr(GsApp) app = create_installed_app (plugin, silo, g_hash_table_lookup (installed_state, l->data), error);

      if (app == NULL)
        return FALSE;
      if (!gs_fdroid_refine_app (plugin, app, GS_PLUGIN_REFINE_REQUIRE_FLAGS_ID, silo, silo_filename, scope,
                                 installed_by_desktopid, installed_state, error))
        return FALSE;
      if (!only_updates || gs_app_get_state (app) == GS_APP_STATE_UPDATABLE_LIVE)
        gs_app_list_add (list, app);
    }
  return TRUE;
}
