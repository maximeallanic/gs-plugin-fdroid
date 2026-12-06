#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

/* Loads an index v2 file. The root must be a JSON object. */
JsonNode *fdroid_index_load (const char *path, GError **error);

/* Two-phase save: write_tmp writes path.tmp (removed on failure), commit_tmp
 * renames path.tmp onto path (removed on failure). */
gboolean fdroid_index_write_tmp (JsonNode *index, const char *path, GError **error);
gboolean fdroid_commit_tmp (const char *path, GError **error);

/* Writes @index to @path atomically (path.tmp then rename). */
gboolean fdroid_index_save (JsonNode *index, const char *path, GError **error);

/* RFC 7386 JSON merge patch of @diff onto @index, in place. Both roots must
 * be objects. */
gboolean fdroid_index_apply_diff (JsonNode *index, JsonNode *diff, GError **error);

G_END_DECLS
