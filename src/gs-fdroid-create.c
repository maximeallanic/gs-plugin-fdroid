#include <glib/gi18n.h>

#include "fdroid-error.h"
#include "fdroid-state.h"
#include "gs-appstream.h"
#include "gs-fdroid-create.h"

static GsApp *
new_app (GsPlugin *plugin, const char *id, const char *origin)
{
  GsApp *app = gs_app_new (id);

  /* everything the unique id is made of, before anything asks for it */
  gs_app_set_scope (app, AS_COMPONENT_SCOPE_USER);
  gs_app_set_bundle_kind (app, AS_BUNDLE_KIND_TARBALL);
  gs_app_set_origin (app, origin);
  if (g_str_equal (origin, FDROID_REPO_LOCAL))
    gs_app_set_origin_ui (app, _("local"));
  if (plugin != NULL)
    gs_app_set_management_plugin (app, plugin);
  return app;
}

/* The cached app with the same full unique id, or NULL. */
static GsApp *
cached (GsPlugin *plugin, GsApp *app)
{
  return plugin != NULL ? gs_plugin_cache_lookup (plugin, gs_app_get_unique_id (app)) : NULL;
}

static void
remember (GsPlugin *plugin, GsApp *app)
{
  if (plugin == NULL)
    return;
  gs_app_set_metadata (app, "GnomeSoftware::Creator", gs_plugin_get_name (plugin));
  gs_plugin_cache_add (plugin, NULL, app);
}

GsApp *
gs_fdroid_create_app (GsPlugin *plugin, XbSilo *silo, XbNode *component, GError **error)
{
  g_autoptr(XbNode) components = xb_node_get_parent (component);
  const char *id = xb_node_query_text (component, "id", NULL);
  const char *origin = components != NULL ? xb_node_get_attr (components, "origin") : NULL;
  const char *filename = components != NULL ? xb_node_query_text (components, "info/filename", NULL) : NULL;
  g_autoptr(GsApp) app = NULL;
  GsApp *existing;

  if (id == NULL || id[0] == '\0' || origin == NULL || origin[0] == '\0')
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                           _("A catalogue entry has no id, or its repository has no name"));
      return NULL;
    }
  app = new_app (plugin, id, origin);
  existing = cached (plugin, app);
  if (existing != NULL)
    return existing;
  if (!gs_appstream_refine_app (plugin, app, silo, component, GS_PLUGIN_REFINE_REQUIRE_FLAGS_ID, NULL,
                                filename != NULL ? filename : "", AS_COMPONENT_SCOPE_USER, error))
    return NULL;
  remember (plugin, app);
  return g_steal_pointer (&app);
}

GsApp *
gs_fdroid_create_bare_app (GsPlugin *plugin, const char *package, const char *origin)
{
  g_autoptr(GsApp) app = new_app (plugin, package, origin);
  GsApp *existing = cached (plugin, app);

  if (existing != NULL)
    return existing;
  gs_app_set_kind (app, AS_COMPONENT_KIND_DESKTOP_APP);
  remember (plugin, app);
  return g_steal_pointer (&app);
}
