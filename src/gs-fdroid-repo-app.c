#include "gs-fdroid-repo-app.h"

#include <glib/gi18n.h>
#include <string.h>

#include "fdroid-suggested.h"

#define ID_PREFIX "fdroid-repo:"
#define META_NAME "fdroid::repo-name"
#define META_URL "fdroid::repo-url"
#define META_FINGERPRINT "fdroid::repo-fingerprint"

GsAppState
gs_fdroid_repo_app_state_for (const FdroidRepo *repo)
{
  return repo->enabled ? GS_APP_STATE_INSTALLED : GS_APP_STATE_AVAILABLE;
}

GsApp *
gs_fdroid_repo_app_new (GsPlugin *plugin, const FdroidRepo *repo, GsAppState state)
{
  /* Android package names cannot hold ':' or '-', so no app can have this id. */
  g_autofree char *id = g_strconcat (ID_PREFIX, repo->name, NULL);
  g_autofree char *escaped_url = g_markup_escape_text (repo->url, -1);
  g_autofree char *description = NULL;
  g_autoptr(GsApp) app = gs_app_new (id);

  gs_app_set_kind (app, AS_COMPONENT_KIND_REPOSITORY);
  gs_app_set_scope (app, AS_COMPONENT_SCOPE_USER);
  gs_app_set_bundle_kind (app, AS_BUNDLE_KIND_TARBALL);
  gs_app_add_quirk (app, GS_APP_QUIRK_NOT_LAUNCHABLE);
  gs_app_set_state (app, state);
  if (plugin != NULL)
    gs_app_set_management_plugin (app, plugin);
  gs_app_set_name (app, GS_APP_QUALITY_NORMAL, repo->name);
  gs_app_set_summary (app, GS_APP_QUALITY_NORMAL, _("F-Droid repository"));
  gs_app_set_url (app, AS_URL_KIND_HOMEPAGE, repo->url);
  gs_app_set_origin_hostname (app, repo->url);
  /* the section of the Repositories dialog */
  gs_app_set_origin_ui (app, _("F-Droid"));
  gs_app_set_size_download (app, GS_SIZE_TYPE_UNKNOWABLE, 0);
  /* Shown before the user trusts it: what is signed is checked against this. */
  description = g_strdup_printf (_("Address: %s\nSigning key fingerprint (SHA-256): %s"), escaped_url,
                                 repo->fingerprint);
  gs_app_set_description (app, GS_APP_QUALITY_NORMAL, description);
  gs_app_set_metadata (app, META_NAME, repo->name);
  gs_app_set_metadata (app, META_URL, repo->url);
  gs_app_set_metadata (app, META_FINGERPRINT, repo->fingerprint);
  return g_steal_pointer (&app);
}

void
gs_fdroid_repo_apps_add_all (GsPlugin *plugin, GPtrArray *repos, GsAppList *list)
{
  for (guint i = 0; i < repos->len; i++)
    {
      const FdroidRepo *repo = g_ptr_array_index (repos, i);
      g_autoptr(GsApp) app = gs_fdroid_repo_app_new (plugin, repo, gs_fdroid_repo_app_state_for (repo));

      gs_app_list_add (list, app);
    }
}

void
gs_fdroid_repo_apps_add_suggested (GsPlugin *plugin, GPtrArray *repos, GsAppList *list)
{
  g_autoptr(GPtrArray) missing = fdroid_suggested_missing (repos);

  for (guint i = 0; i < missing->len; i++)
    {
      const FdroidRepo *repo = g_ptr_array_index (missing, i);
      g_autoptr(GsApp) app = gs_fdroid_repo_app_new (plugin, repo, GS_APP_STATE_AVAILABLE);
      const char *summary = fdroid_suggested_summary (repo->url);

      if (summary != NULL)
        gs_app_set_summary (app, GS_APP_QUALITY_HIGHEST, summary);
      gs_app_list_add (list, app);
    }
}

FdroidRepo *
gs_fdroid_repo_app_get_repo (GsApp *app, GError **error)
{
  const char *name = gs_app_get_metadata_item (app, META_NAME);
  const char *url = gs_app_get_metadata_item (app, META_URL);
  const char *fingerprint = gs_app_get_metadata_item (app, META_FINGERPRINT);

  if (gs_app_get_kind (app) != AS_COMPONENT_KIND_REPOSITORY || name == NULL || url == NULL || fingerprint == NULL)
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_NOT_SUPPORTED, _("%s is not an F-Droid repository"),
                   gs_app_get_id (app) != NULL ? gs_app_get_id (app) : "?");
      return NULL;
    }
  return fdroid_repo_new (name, url, fingerprint, error);
}

/* Whether @link is one this plugin answers: fdroidrepos://, or https:// with a
 * fingerprint parameter (any other https URL belongs to the other plugins). */
static gboolean
link_is_ours (const char *link)
{
  g_autofree char *scheme = g_uri_parse_scheme (link);
  g_autoptr(GUri) uri = NULL;
  const char *query;
  g_autoptr(GHashTable) params = NULL;

  if (scheme == NULL)
    return FALSE;
  if (g_ascii_strcasecmp (scheme, "fdroidrepos") == 0)
    return TRUE;
  if (g_ascii_strcasecmp (scheme, "https") != 0)
    return FALSE;
  uri = g_uri_parse (link, G_URI_FLAGS_PARSE_RELAXED, NULL);
  query = uri != NULL ? g_uri_get_query (uri) : NULL;
  if (query == NULL)
    return FALSE;
  params = g_uri_parse_params (query, -1, "&", G_URI_PARAMS_NONE, NULL);
  return params != NULL && (g_hash_table_contains (params, "fingerprint") ||
                            g_hash_table_contains (params, "FINGERPRINT"));
}

GsApp *
gs_fdroid_repo_app_for_link (GsPlugin *plugin, GPtrArray *repos, const char *link, gboolean *handled,
                             GError **error)
{
  g_autoptr(FdroidRepo) repo = NULL;
  const FdroidRepo *known;

  *handled = link_is_ours (link);
  if (!*handled)
    return NULL;
  repo = fdroid_repo_from_link (link, error);
  if (repo == NULL)
    return NULL;
  known = fdroid_repos_find_by_url (repos, repo->url);
  /* a link that carries another key than the configured repository is not that repository */
  if (known != NULL && g_str_equal (known->fingerprint, repo->fingerprint))
    return gs_fdroid_repo_app_new (plugin, known, gs_fdroid_repo_app_state_for (known));
  return gs_fdroid_repo_app_new (plugin, repo, GS_APP_STATE_AVAILABLE_LOCAL);
}
