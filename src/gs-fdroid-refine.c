#include <glib/gi18n.h>
#include <gnome-software.h>

#include "fdroid-state.h"
#include "gs-appstream.h"
#include "gs-fdroid-antifeatures.h"
#include "gs-fdroid-installed.h"
#include "gs-fdroid-refine.h"

/* The <component> of @id, or NULL. When @repo is set, only the one of the
 * repository with that name. Both are bound, never spliced into the query. */
XbNode *
gs_fdroid_find_component (XbSilo *silo, const char *id, const char *repo, GError **error)
{
  g_autoptr(XbQuery) query = xb_query_new (silo, repo != NULL ? "components[@origin=?]/component/id[text()=?]"
                                                              : "components/component/id[text()=?]", error);
  g_auto(XbQueryContext) context = XB_QUERY_CONTEXT_INIT ();
  g_autoptr(XbNode) id_node = NULL;
  g_autoptr(GError) local = NULL;

  if (query == NULL)
    return NULL;
  if (repo != NULL)
    xb_value_bindings_bind_str (xb_query_context_get_bindings (&context), 0, repo, NULL);
  xb_value_bindings_bind_str (xb_query_context_get_bindings (&context), repo != NULL ? 1 : 0, id, NULL);
  id_node = xb_silo_query_first_with_context (silo, query, &context, &local);
  if (id_node == NULL)
    {
      if (!g_error_matches (local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
        g_propagate_error (error, g_steal_pointer (&local));
      return NULL;
    }
  return xb_node_get_parent (id_node);
}

/* gs_appstream_refine_app () never reads <release version> nor sizes. */
static gboolean
refine_details (GsApp *app, XbNode *component, GsPluginRefineRequireFlags require_flags, gboolean installed,
                GError **error)
{
  /* the release is the offered version, which an installed app may not be at */
  if (!installed && (require_flags & GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION) != 0 && gs_app_get_version (app) == NULL)
    {
      const char *version = xb_node_query_attr (component, "releases/release", "version", NULL);

      if (version != NULL && version[0] != '\0')
        gs_app_set_version (app, version);
    }

  if ((require_flags & GS_PLUGIN_REFINE_REQUIRE_FLAGS_SIZE) != 0)
    {
      const char *size_text = xb_node_query_text (component, "custom/value[@key='fdroid::apk-size']", NULL);
      guint64 size;

      if (size_text != NULL)
        {
          if (!g_ascii_string_to_unsigned (size_text, 10, 0, G_MAXUINT64, &size, error))
            {
              g_prefix_error (error, _("Invalid fdroid::apk-size in the catalogue: "));
              return FALSE;
            }
          gs_app_set_size_download (app, GS_SIZE_TYPE_VALID, size);
        }
    }
  return TRUE;
}

/*
 * Whether the state entry @installed is this very @app. Every app has the
 * origin of its repository (gs_fdroid_create_app ()), "local" for one put into
 * ATL by hand (gs_fdroid_create_bare_app ()), and is the installed one only
 * when that is the repository that installed the package: the same package
 * offered by another repository is a different, available, app. An app without
 * an origin (a refine by id only) is whatever is installed.
 */
static gboolean
is_the_installed_app (GsApp *app, const FdroidInstalled *installed)
{
  const char *origin = gs_app_get_origin (app);

  if (origin == NULL)
    origin = gs_app_get_origin_appstream (app);
  return origin == NULL || g_str_equal (origin, installed->repo);
}

static void
mark_hand_installed (GsApp *app)
{
  gs_app_set_origin (app, FDROID_REPO_LOCAL);
  gs_app_set_origin_ui (app, _("local"));
}

/*
 * An app that this refine finds not installed cannot keep a state that says it
 * is: it was removed outside the plugin (a plain `--uninstall`), and the cached
 * GsApp still remembers. Offered by a catalogue it is available again; offered
 * by none it cannot be installed any more.
 */
static void
correct_stale_state (GsApp *app, GsAppState state)
{
  GsAppState current = gs_app_get_state (app);

  if (current == GS_APP_STATE_INSTALLED || current == GS_APP_STATE_UPDATABLE_LIVE)
    gs_app_set_state (app, state);
}

gboolean
gs_fdroid_refine_app (GsPlugin *plugin, GsApp *app, GsPluginRefineRequireFlags require_flags, XbSilo *silo,
                      const char *silo_filename, AsComponentScope scope, GHashTable *installed_by_desktopid,
                      GHashTable *installed_state, GError **error)
{
  g_autoptr(XbNode) component = NULL;
  g_autoptr(XbNode) components = NULL;
  g_autoptr(GError) lookup_error = NULL;
  const FdroidInstalled *installed = NULL;
  const char *origin;
  const char *repo = NULL;
  gboolean by_hand;

  if (gs_app_get_id (app) == NULL)
    return TRUE;
  if (installed_state != NULL)
    installed = g_hash_table_lookup (installed_state, gs_app_get_id (app));
  if (installed != NULL && !is_the_installed_app (app, installed))
    installed = NULL;
  by_hand = installed != NULL && g_str_equal (installed->repo, FDROID_REPO_LOCAL);

  /* A catalogue app takes its data from its own repository; an installed one
   * from the repository that installed it (a hand-installed one from any). */
  if (installed != NULL && !by_hand)
    repo = installed->repo;
  else if (gs_app_get_origin (app) != NULL && !g_str_equal (gs_app_get_origin (app), FDROID_REPO_LOCAL))
    repo = gs_app_get_origin (app);
  else if (gs_app_get_origin_appstream (app) != NULL && !by_hand)
    repo = gs_app_get_origin_appstream (app);
  component = gs_fdroid_find_component (silo, gs_app_get_id (app), repo, &lookup_error);
  if (component == NULL)
    {
      if (lookup_error != NULL)
        {
          g_propagate_error (error, g_steal_pointer (&lookup_error));
          return FALSE;
        }
      /* not in the catalogue: an installed app is still installed */
      if (installed == NULL)
        {
          correct_stale_state (app, GS_APP_STATE_UNAVAILABLE);
          return TRUE;
        }
      if (gs_app_get_name (app) == NULL)
        gs_app_set_name (app, GS_APP_QUALITY_LOWEST, gs_app_get_id (app));
      if (by_hand)
        mark_hand_installed (app);
      return gs_fdroid_installed_apply (app, silo, installed, error);
    }

  if (!gs_appstream_refine_app (plugin, app, silo, component, require_flags, installed_by_desktopid,
                                silo_filename, scope, error) ||
      !refine_details (app, component, require_flags, installed != NULL, error))
    return FALSE;
  gs_fdroid_antifeatures_apply (app, component, require_flags);

  /* origin = the repository's name, "local" for what was installed by hand */
  components = xb_node_get_parent (component);
  origin = components != NULL ? xb_node_get_attr (components, "origin") : NULL;
  if (by_hand)
    mark_hand_installed (app);
  else if (origin != NULL && origin[0] != '\0')
    {
      gs_app_set_origin_appstream (app, origin);
      gs_app_set_origin (app, origin);
    }
  if (installed != NULL && !gs_fdroid_installed_apply (app, silo, installed, error))
    return FALSE;
  if (installed == NULL)
    correct_stale_state (app, GS_APP_STATE_AVAILABLE);
  /* everything else in a catalogue can be installed */
  if (gs_app_get_state (app) == GS_APP_STATE_UNKNOWN)
    gs_app_set_state (app, GS_APP_STATE_AVAILABLE);
  return TRUE;
}
