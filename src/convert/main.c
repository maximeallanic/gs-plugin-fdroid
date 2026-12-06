/* gs-fdroid-convert: turns an F-Droid index v2 into a gzip-compressed AppStream
 * catalogue. It runs as its own process so that GNOME Software never parses the
 * (very large) index. */
#include "fdroid-component.h"
#include "fdroid-error.h"
#include "fdroid-index.h"
#include "fdroid-xml.h"
#include <gio/gio.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <locale.h>
#include <string.h>

static gint
compare_members (gconstpointer a, gconstpointer b)
{
  return g_strcmp0 (a, b);
}

static gboolean
write_all (GOutputStream *stream, const char *data, gsize len, GError **error)
{
  return g_output_stream_write_all (stream, data, len, NULL, NULL, error);
}

static gboolean
write_catalogue (JsonNode *index, const char *repo_name, const char *repo_url,
                 GOutputStream *out, GError **error)
{
  JsonObject *packages = NULL;
  JsonObject *repo_anti_features = NULL;
  JsonNode *pn = json_object_get_member (json_node_get_object (index), "packages");
  g_autoptr(GString) head = g_string_new ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                          "<components version=\"0.16\" origin=\"");
  g_autoptr(GString) xml = g_string_new (NULL);

  if (pn != NULL && JSON_NODE_HOLDS_OBJECT (pn))
    packages = json_node_get_object (pn);
  if (packages == NULL) {
    g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                         _("The index has no \"packages\" object"));
    return FALSE;
  }

  /* repo.antiFeatures: the repository's own localized names and descriptions */
  {
    JsonNode *rn = json_object_get_member (json_node_get_object (index), "repo");
    JsonObject *repo = rn != NULL && JSON_NODE_HOLDS_OBJECT (rn) ? json_node_get_object (rn) : NULL;
    JsonNode *an = repo != NULL ? json_object_get_member (repo, "antiFeatures") : NULL;

    repo_anti_features = an != NULL && JSON_NODE_HOLDS_OBJECT (an) ? json_node_get_object (an) : NULL;
  }

  fdroid_xml_escape (head, repo_name);
  g_string_append (head, "\">\n");
  if (!write_all (out, head->str, head->len, error))
    return FALSE;

  g_autoptr(GList) ids = json_object_get_members (packages);
  ids = g_list_sort (ids, compare_members);
  for (GList *l = ids; l != NULL; l = l->next) {
    JsonNode *node = json_object_get_member (packages, l->data);
    gboolean written = FALSE;

    if (!JSON_NODE_HOLDS_OBJECT (node)) {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                   _("Package %s is not an object in the index"), (const char *) l->data);
      return FALSE;
    }
    g_string_truncate (xml, 0);
    if (!fdroid_component_append (xml, l->data, json_node_get_object (node),
                                  repo_name, repo_url, repo_anti_features, &written, error))
      return FALSE;
    if (written && !write_all (out, xml->str, xml->len, error))
      return FALSE;
  }
  return write_all (out, "</components>\n", strlen ("</components>\n"), error);
}

/* Writes the gzip catalogue to path.tmp (removed on failure). */
static gboolean
write_catalogue_tmp (JsonNode *index, const char *repo_name, const char *repo_url,
                     const char *out_path, GError **error)
{
  g_autofree char *tmp = g_strconcat (out_path, ".tmp", NULL);
  g_autoptr(GFile) tmp_file = g_file_new_for_path (tmp);
  g_autoptr(GFileOutputStream) file_out = g_file_replace (tmp_file, NULL, FALSE, G_FILE_CREATE_NONE, NULL, error);
  g_autoptr(GZlibCompressor) gz = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_GZIP, 6);
  g_autoptr(GOutputStream) out = NULL;
  gboolean ok;

  if (file_out == NULL)
    return FALSE;
  out = g_converter_output_stream_new (G_OUTPUT_STREAM (file_out), G_CONVERTER (gz));
  ok = write_catalogue (index, repo_name, repo_url, out, error);
  /* closing flushes the compressor and the file: its failure matters too */
  if (!g_output_stream_close (out, NULL, ok ? error : NULL))
    ok = FALSE;
  if (!ok)
    g_unlink (tmp);
  return ok;
}

/* Both outputs are written to .tmp files first and renamed only once everything
 * succeeded, so a failure leaves every previous output untouched. */
static gboolean
run (const char *repo_name, const char *repo_url, const char *index_path,
     const char *diff_path, const char *out_index, const char *out_xml, GError **error)
{
  g_autoptr(JsonNode) index = fdroid_index_load (index_path, error);

  if (index == NULL)
    return FALSE;
  if (diff_path != NULL) {
    g_autoptr(JsonNode) diff = fdroid_index_load (diff_path, error);
    if (diff == NULL || !fdroid_index_apply_diff (index, diff, error))
      return FALSE;
  }
  if (out_index != NULL && !fdroid_index_write_tmp (index, out_index, error))
    return FALSE;
  if (!write_catalogue_tmp (index, repo_name, repo_url, out_xml, error)) {
    if (out_index != NULL) {
      g_autofree char *itmp = g_strconcat (out_index, ".tmp", NULL);
      g_unlink (itmp);
    }
    return FALSE;
  }
  if (out_index != NULL && !fdroid_commit_tmp (out_index, error)) {
    g_autofree char *xtmp = g_strconcat (out_xml, ".tmp", NULL);
    g_unlink (xtmp);
    return FALSE;
  }
  return fdroid_commit_tmp (out_xml, error);
}

int
main (int argc, char **argv)
{
  g_autofree char *repo_name = NULL, *repo_url = NULL, *index_path = NULL;
  g_autofree char *diff_path = NULL, *out_index = NULL, *out_xml = NULL;
  g_autoptr(GError) error = NULL;
  const GOptionEntry entries[] = {
    { "repo-name", 0, 0, G_OPTION_ARG_STRING, &repo_name, N_("Repository name"), "NAME" },
    { "repo-url", 0, 0, G_OPTION_ARG_STRING, &repo_url, N_("Repository base URL"), "URL" },
    { "index", 0, 0, G_OPTION_ARG_FILENAME, &index_path, N_("index-v2.json to convert"), "FILE" },
    { "diff", 0, 0, G_OPTION_ARG_FILENAME, &diff_path, N_("Diff to apply to the index first"), "FILE" },
    { "out-index", 0, 0, G_OPTION_ARG_FILENAME, &out_index, N_("Where to save the patched index"), "FILE" },
    { "out-xml", 0, 0, G_OPTION_ARG_FILENAME, &out_xml, N_("Output AppStream catalogue (.xml.gz)"), "FILE.xml.gz" },
    { NULL }
  };
  g_autoptr(GOptionContext) ctx = g_option_context_new (NULL);

  setlocale (LC_ALL, "");
  g_option_context_add_main_entries (ctx, entries, GETTEXT_PACKAGE);
  if (!g_option_context_parse (ctx, &argc, &argv, &error)) {
    g_printerr ("error: %s\n", error->message);
    return 2;
  }
  if (repo_name == NULL || repo_url == NULL || index_path == NULL || out_xml == NULL ||
      (out_index != NULL && diff_path == NULL)) {
    g_printerr ("error: %s\n",
                _("--repo-name, --repo-url, --index and --out-xml are required; --out-index needs --diff"));
    return 2;
  }
  if (!run (repo_name, repo_url, index_path, diff_path, out_index, out_xml, &error)) {
    g_printerr ("error: %s\n", error->message);
    return 1;
  }
  return 0;
}
