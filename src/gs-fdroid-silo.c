#include <glib/gi18n.h>
#include <gnome-software.h>
#include <malloc.h>

#include "fdroid-refresh.h"
#include "gs-appstream.h"
#include "gs-fdroid-silo.h"
#include "gs-plugin-fdroid-private.h"

static gboolean
add_icons_cb (XbBuilderFixup *fixup, XbBuilderNode *bn, gpointer user_data, GError **error)
{
  if (g_strcmp0 (xb_builder_node_get_element (bn), "component") == 0)
    gs_appstream_component_add_extra_info (bn);
  return TRUE;
}

/* Search matches tokenized text: same elements as GNOME Software's own
 * AppStream plugin. */
static gboolean
tokenize_cb (XbBuilderFixup *fixup, XbBuilderNode *bn, gpointer user_data, GError **error)
{
  const char *const elements[] = { "id", "keyword", "launchable", "mimetype", "name", "pkgname", "summary", NULL };

  if (xb_builder_node_get_element (bn) != NULL && g_strv_contains (elements, xb_builder_node_get_element (bn)))
    xb_builder_node_tokenize_text (bn);
  return TRUE;
}

static gboolean
add_catalogue (XbBuilder *builder, const char *path, GCancellable *cancellable, GError **error)
{
  g_autoptr(GFile) file = g_file_new_for_path (path);
  g_autoptr(XbBuilderSource) source = xb_builder_source_new ();
  g_autoptr(XbBuilderNode) info = NULL;
  g_autoptr(XbBuilderFixup) icons = xb_builder_fixup_new ("AddIcons", add_icons_cb, NULL, NULL);
  g_autoptr(XbBuilderFixup) tokens = xb_builder_fixup_new ("TextTokenize", tokenize_cb, NULL, NULL);

  if (!xb_builder_source_load_file (source, file, XB_BUILDER_SOURCE_FLAG_NONE, cancellable, error))
    {
      g_prefix_error (error, _("Cannot read %s: "), path);
      return FALSE;
    }
  info = xb_builder_node_insert (NULL, "info", NULL);
  xb_builder_node_insert_text (info, "scope", "user", NULL);
  xb_builder_node_insert_text (info, "filename", path, NULL);
  xb_builder_source_set_info (source, info);
  xb_builder_fixup_set_max_depth (icons, 2);
  xb_builder_source_add_fixup (source, icons);
  xb_builder_fixup_set_max_depth (tokens, 2);
  xb_builder_source_add_fixup (source, tokens);
  xb_builder_import_source (builder, source);
  return TRUE;
}

XbSilo *
gs_fdroid_silo_build_for (GPtrArray *repos, const char *cache_dir, const char *blob_path,
                          GCancellable *cancellable, GError **error)
{
  g_autoptr(XbBuilder) builder = xb_builder_new ();
  g_autoptr(XbSilo) silo = NULL;
  g_autoptr(GFile) blob = NULL;
  guint n_catalogues = 0;

  gs_appstream_add_current_locales (builder);

  for (guint i = 0; repos != NULL && i < repos->len; i++)
    {
      FdroidRepo *repo = g_ptr_array_index (repos, i);
      g_autofree char *dir = NULL;
      g_autofree char *path = NULL;

      if (!repo->enabled)
        continue;
      dir = fdroid_repo_cache_path (cache_dir, repo->url);
      path = g_build_filename (dir, "catalogue.xml.gz", NULL);
      if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
        continue; /* not refreshed yet */
      if (!add_catalogue (builder, path, cancellable, error))
        return NULL;
      n_catalogues++;
    }

  /* No repository has been downloaded yet: an empty, valid silo, so that
   * queries answer "nothing" instead of failing. */
  if (n_catalogues == 0)
    {
      g_autoptr(XbBuilderSource) empty = xb_builder_source_new ();

      if (!xb_builder_source_load_xml (empty, "<components/>", XB_BUILDER_SOURCE_FLAG_NONE, error))
        return NULL;
      xb_builder_import_source (builder, empty);
    }

  /* regenerate the compiled silo with each plugin release */
  xb_builder_append_guid (builder, PACKAGE_VERSION);

  blob = g_file_new_for_path (blob_path);
  /* no IGNORE_INVALID: a corrupt catalogue must surface as an error */
  silo = xb_builder_ensure (builder, blob,
                            XB_BUILDER_COMPILE_FLAG_SINGLE_LANG,
                            NULL, error);
#ifdef __GLIBC__
  /* libxmlb makes many temporary allocations while parsing large catalogues */
  malloc_trim (0);
#endif
  return g_steal_pointer (&silo);
}

XbSilo *
gs_fdroid_silo_build (GsSiloWrapper *silo_wrapper, gboolean interactive, gpointer user_data,
                      GCancellable *cancellable, GError **error)
{
  GsPluginFdroid *self = user_data;
  g_autofree char *blob_path = gs_utils_get_cache_filename ("fdroid", "components.xmlb",
                                                            GS_UTILS_CACHE_FLAG_WRITEABLE |
                                                              GS_UTILS_CACHE_FLAG_CREATE_DIRECTORY,
                                                            error);

  if (blob_path == NULL)
    return NULL;
  return gs_fdroid_silo_build_for (self->repos, self->cache_dir, blob_path, cancellable, error);
}
