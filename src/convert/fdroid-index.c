#include "fdroid-index.h"
#include "fdroid-error.h"
#include <glib/gi18n-lib.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <errno.h>

JsonNode *
fdroid_index_load (const char *path, GError **error)
{
  g_autoptr(JsonParser) parser = json_parser_new ();

  if (!json_parser_load_from_mapped_file (parser, path, error))
    return NULL;
  JsonNode *root = json_parser_get_root (parser);
  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root)) {
    g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                 _("%s is not a valid F-Droid index: the root is not an object"), path);
    return NULL;
  }
  return json_node_ref (root);
}

gboolean
fdroid_index_write_tmp (JsonNode *index, const char *path, GError **error)
{
  g_autoptr(JsonGenerator) gen = json_generator_new ();
  g_autofree char *tmp = g_strconcat (path, ".tmp", NULL);

  json_generator_set_root (gen, index);
  if (!json_generator_to_file (gen, tmp, error)) {
    g_unlink (tmp);
    return FALSE;
  }
  return TRUE;
}

gboolean
fdroid_commit_tmp (const char *path, GError **error)
{
  g_autofree char *tmp = g_strconcat (path, ".tmp", NULL);

  if (g_rename (tmp, path) != 0) {
    g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED,
                 _("Cannot move %s to %s: %s"), tmp, path, g_strerror (errno));
    g_unlink (tmp);
    return FALSE;
  }
  return TRUE;
}

gboolean
fdroid_index_save (JsonNode *index, const char *path, GError **error)
{
  return fdroid_index_write_tmp (index, path, error) && fdroid_commit_tmp (path, error);
}

static void
merge_object (JsonObject *target, JsonObject *patch)
{
  g_autoptr(GList) members = json_object_get_members (patch);

  for (GList *l = members; l != NULL; l = l->next) {
    const char *name = l->data;
    JsonNode *value = json_object_get_member (patch, name);

    if (JSON_NODE_HOLDS_NULL (value)) {
      json_object_remove_member (target, name);
    } else if (JSON_NODE_HOLDS_OBJECT (value)) {
      JsonNode *current = json_object_get_member (target, name);
      if (current == NULL || !JSON_NODE_HOLDS_OBJECT (current)) {
        json_object_set_object_member (target, name, json_object_new ());
        current = json_object_get_member (target, name);
      }
      merge_object (json_node_get_object (current), json_node_get_object (value));
    } else {
      json_object_set_member (target, name, json_node_copy (value));
    }
  }
}

gboolean
fdroid_index_apply_diff (JsonNode *index, JsonNode *diff, GError **error)
{
  if (index == NULL || !JSON_NODE_HOLDS_OBJECT (index) ||
      diff == NULL || !JSON_NODE_HOLDS_OBJECT (diff)) {
    g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_FAILED,
                         _("An index and its diff must both be JSON objects"));
    return FALSE;
  }
  merge_object (json_node_get_object (index), json_node_get_object (diff));
  return TRUE;
}
