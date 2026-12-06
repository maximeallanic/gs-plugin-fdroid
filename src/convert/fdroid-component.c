#include "fdroid-component.h"
#include "fdroid-categories.h"
#include "fdroid-description.h"
#include "fdroid-error.h"
#include "fdroid-xml.h"
#include <glib/gi18n-lib.h>
#include <string.h>

/* ---- JSON accessors: absent or wrongly typed members read as NULL ---- */

static JsonObject *
get_object (JsonObject *o, const char *name)
{
  JsonNode *n = o != NULL ? json_object_get_member (o, name) : NULL;
  return n != NULL && JSON_NODE_HOLDS_OBJECT (n) ? json_node_get_object (n) : NULL;
}

static JsonArray *
get_array (JsonObject *o, const char *name)
{
  JsonNode *n = o != NULL ? json_object_get_member (o, name) : NULL;
  return n != NULL && JSON_NODE_HOLDS_ARRAY (n) ? json_node_get_array (n) : NULL;
}

static const char *
get_string (JsonObject *o, const char *name)
{
  JsonNode *n = o != NULL ? json_object_get_member (o, name) : NULL;
  return n != NULL && JSON_NODE_HOLDS_VALUE (n) && json_node_get_value_type (n) == G_TYPE_STRING
             ? json_node_get_string (n)
             : NULL;
}

static gint64
get_int (JsonObject *o, const char *name, gint64 fallback)
{
  JsonNode *n = o != NULL ? json_object_get_member (o, name) : NULL;
  if (n == NULL || !JSON_NODE_HOLDS_VALUE (n))
    return fallback;
  GType t = json_node_get_value_type (n);
  return (t == G_TYPE_INT64 || t == G_TYPE_DOUBLE) ? json_node_get_int (n) : fallback;
}

/* ---- XML helpers ---- */

static void
append_text_element (GString *xml, const char *tag, const char *attrs, const char *text)
{
  g_string_append_printf (xml, "<%s%s>", tag, attrs);
  fdroid_xml_escape (xml, text);
  g_string_append_printf (xml, "</%s>", tag);
}

static void
append_url (GString *xml, const char *type, const char *url)
{
  if (url == NULL || *url == '\0')
    return;
  g_autofree char *attr = g_strdup_printf (" type=\"%s\"", type);
  append_text_element (xml, "url", attr, url);
}

/* ---- locales ---- */

static gint
compare_str (gconstpointer a, gconstpointer b)
{
  return g_strcmp0 (*(const char *const *) a, *(const char *const *) b);
}

/* Sorted locale keys of a locale-keyed map; the returned array owns nothing. */
static GPtrArray *
sorted_keys (JsonObject *map)
{
  GPtrArray *keys = g_ptr_array_new ();
  g_autoptr(GList) members = map != NULL ? json_object_get_members (map) : NULL;

  for (GList *l = members; l != NULL; l = l->next)
    g_ptr_array_add (keys, l->data);
  g_ptr_array_sort (keys, compare_str);
  return keys;
}

/* The untagged default of a locale map: en-US, en-GB, en, else the first key.
 * It is only a choice of which entry the untagged element copies; every key is
 * emitted tagged as well. */
static const char *
default_locale (JsonObject *map, GPtrArray *keys)
{
  static const char *const preferred[] = { "en-US", "en-GB", "en" };

  for (gsize i = 0; i < G_N_ELEMENTS (preferred); i++)
    if (json_object_has_member (map, preferred[i]))
      return preferred[i];
  return keys->len > 0 ? g_ptr_array_index (keys, 0) : NULL;
}

static void
append_localized (GString *xml, const char *tag, JsonObject *map, gboolean description)
{
  g_autoptr(GPtrArray) keys = sorted_keys (map);
  const char *def = map != NULL ? default_locale (map, keys) : NULL;

  if (def == NULL)
    return;
  /* The untagged entry first, then every locale present in the index. */
  for (guint i = 0; i <= keys->len; i++) {
    const char *loc = i == 0 ? def : g_ptr_array_index (keys, i - 1);
    const char *text = get_string (map, loc);
    g_autofree char *attr = NULL;

    if (text == NULL)
      continue;
    if (i > 0) {
      /* AppStream spells locales with underscores */
      g_autofree char *lang = g_strdelimit (g_strdup (loc), "-", '_');
      g_autoptr(GString) esc = g_string_new (NULL);
      fdroid_xml_escape (esc, lang);
      attr = g_strdup_printf (" xml:lang=\"%s\"", esc->str);
    }
    if (description) {
      g_autofree char *body = fdroid_description_to_appstream (text);
      if (*body == '\0')
        continue;
      g_string_append_printf (xml, "<%s%s>%s</%s>", tag, attr != NULL ? attr : "", body, tag);
    } else if (*text != '\0') {
      append_text_element (xml, tag, attr != NULL ? attr : "", text);
    }
  }
}

/* The first entry (default locale first) of a locale map whose value is an object. */
static JsonNode *
pick_locale_member (JsonObject *map)
{
  g_autoptr(GPtrArray) keys = sorted_keys (map);
  const char *def = map != NULL ? default_locale (map, keys) : NULL;
  return def != NULL ? json_object_get_member (map, def) : NULL;
}

/* ---- version selection ---- */

static gboolean
version_runs_here (JsonObject *manifest)
{
  JsonArray *native = get_array (manifest, "nativecode");

  if (native == NULL || json_array_get_length (native) == 0)
    return TRUE;
  for (guint i = 0; i < json_array_get_length (native); i++) {
    const char *abi = json_array_get_string_element (native, i);
    if (abi != NULL && g_str_equal (abi, "x86_64"))
      return TRUE;
  }
  return FALSE;
}

static gboolean
signed_by (JsonObject *manifest, const char *signer)
{
  JsonArray *sha = get_array (get_object (manifest, "signer"), "sha256");

  for (guint i = 0; sha != NULL && signer != NULL && i < json_array_get_length (sha); i++)
    if (g_strcmp0 (json_array_get_string_element (sha, i), signer) == 0)
      return TRUE;
  return FALSE;
}

/* Ruling R8: the highest runnable versionCode wins (index v2 has no
 * suggestedVersionCode); on equal codes the one signed by the preferred signer.
 * Incomplete versions are skipped; *out is NULL when none is usable. */
static JsonObject *
select_version (JsonObject *package, JsonObject *metadata)
{
  JsonObject *versions = get_object (package, "versions");
  const char *preferred = get_string (metadata, "preferredSigner");
  JsonObject *best = NULL;
  gint64 best_code = -1;
  gboolean best_preferred = FALSE;
  g_autoptr(GList) members = versions != NULL ? json_object_get_members (versions) : NULL;

  for (GList *l = members; l != NULL; l = l->next) {
    JsonObject *v = get_object (versions, l->data);
    JsonObject *manifest = get_object (v, "manifest");
    gint64 code = get_int (manifest, "versionCode", -1);

    /* An incomplete version can never be installed: leave it out. */
    if (v == NULL || manifest == NULL || code < 0 ||
        get_string (get_object (v, "file"), "name") == NULL ||
        get_string (get_object (v, "file"), "sha256") == NULL) {
      g_debug ("Skipping incomplete index version %s", (const char *) l->data);
      continue;
    }
    if (!version_runs_here (manifest))
      continue;
    gboolean pref = signed_by (manifest, preferred);
    if (best == NULL || code > best_code || (code == best_code && pref && !best_preferred)) {
      best = v;
      best_code = code;
      best_preferred = pref;
    }
  }
  return best;
}

/* ---- sections ---- */

static void
append_icon_and_screenshots (GString *xml, JsonObject *metadata, const char *base)
{
  JsonNode *icon = pick_locale_member (get_object (metadata, "icon"));
  const char *iname = icon != NULL && JSON_NODE_HOLDS_OBJECT (icon) ? get_string (json_node_get_object (icon), "name") : NULL;
  JsonObject *shots = get_object (metadata, "screenshots");
  g_autoptr(GPtrArray) kinds = sorted_keys (shots);
  JsonArray *list = NULL;

  if (iname != NULL) {
    g_autofree char *url = g_strconcat (base, iname, NULL);
    append_text_element (xml, "icon", " type=\"remote\"", url);
  }
  /* phone screenshots first, then whatever device class exists */
  JsonObject *kind = get_object (shots, "phone");
  if (kind == NULL && kinds->len > 0)
    kind = get_object (shots, g_ptr_array_index (kinds, 0));
  JsonNode *loc = pick_locale_member (kind);
  if (loc != NULL && JSON_NODE_HOLDS_ARRAY (loc))
    list = json_node_get_array (loc);
  if (list == NULL || json_array_get_length (list) == 0)
    return;
  g_string_append (xml, "<screenshots>");
  for (guint i = 0; i < json_array_get_length (list); i++) {
    JsonNode *n = json_array_get_element (list, i);
    const char *name = JSON_NODE_HOLDS_OBJECT (n) ? get_string (json_node_get_object (n), "name") : NULL;
    if (name == NULL)
      continue;
    g_autofree char *url = g_strconcat (base, name, NULL);
    g_string_append (xml, i == 0 ? "<screenshot type=\"default\">" : "<screenshot>");
    append_text_element (xml, "image", " type=\"source\"", url);
    g_string_append (xml, "</screenshot>");
  }
  g_string_append (xml, "</screenshots>");
}

static void
add_unique_name (GPtrArray *names, const char *name)
{
  for (guint i = 0; i < names->len; i++)
    if (g_str_equal (g_ptr_array_index (names, i), name))
      return;
  g_ptr_array_add (names, (gpointer) name);
}

static void
collect_permissions (GPtrArray *names, JsonObject *manifest, const char *member)
{
  JsonArray *perms = get_array (manifest, member);

  for (guint i = 0; perms != NULL && i < json_array_get_length (perms); i++) {
    JsonNode *n = json_array_get_element (perms, i);
    const char *name = JSON_NODE_HOLDS_OBJECT (n) ? get_string (json_node_get_object (n), "name") : NULL;
    if (name != NULL)
      add_unique_name (names, name);
  }
}

static void
append_custom (GString *xml, const char *key, const char *value)
{
  g_string_append_printf (xml, "<value key=\"%s\">", key);
  fdroid_xml_escape (xml, value);
  g_string_append (xml, "</value>");
}

static char *
join_names (GPtrArray *names)
{
  g_ptr_array_add (names, NULL);
  char *s = g_strjoinv (";", (char **) names->pdata);
  g_ptr_array_set_size (names, names->len - 1);
  return s;
}

/*
 * One <fdroid-anti-feature id="Ads"> per anti-feature of the offered version:
 *   <name>, <description>   the repository's text (repo.antiFeatures)
 *   <reason>                what the version says about it (version.antiFeatures)
 * each as the untagged default plus an xml:lang copy of every locale, like the
 * other localized fields, so that the silo's single-language compile picks the
 * user's locale. An anti-feature the repository does not describe still gets
 * its element when the version gives a reason.
 */
static void
append_anti_feature_texts (GString *xml, GPtrArray *names, JsonObject *repo_afs, JsonObject *version_afs)
{
  for (guint i = 0; i < names->len; i++) {
    const char *name = g_ptr_array_index (names, i);
    JsonObject *repo_entry = get_object (repo_afs, name);
    g_autoptr(GString) body = g_string_new (NULL);

    append_localized (body, "name", get_object (repo_entry, "name"), FALSE);
    append_localized (body, "description", get_object (repo_entry, "description"), FALSE);
    append_localized (body, "reason", get_object (version_afs, name), FALSE);
    if (body->len == 0)
      continue;
    g_string_append (xml, "<fdroid-anti-feature id=\"");
    fdroid_xml_escape (xml, name);
    g_string_append (xml, "\">");
    g_string_append_len (xml, body->str, body->len);
    g_string_append (xml, "</fdroid-anti-feature>");
  }
}

gboolean
fdroid_component_append (GString *xml, const char *package_id, JsonObject *package,
                         const char *repo_name, const char *repo_url,
                         JsonObject *repo_anti_features, gboolean *written, GError **error)
{
  JsonObject *metadata = get_object (package, "metadata");
  JsonObject *version;

  *written = FALSE;
  if (metadata == NULL) {
    g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                 _("Package %s has no metadata in the index"), package_id);
    return FALSE;
  }
  version = select_version (package, metadata);
  if (version == NULL) {
    g_debug ("Package %s has no complete runnable version, leaving it out", package_id);
    return TRUE;
  }

  JsonObject *file = get_object (version, "file");
  JsonObject *manifest = get_object (version, "manifest");
  const char *fname = get_string (file, "name");
  const char *sha = get_string (file, "sha256");
  if (fname == NULL || sha == NULL) {
    g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                 _("Package %s has a version without APK name or SHA-256"), package_id);
    return FALSE;
  }

  g_autofree char *base = g_strdup (repo_url);
  gsize blen = strlen (base);
  while (blen > 0 && base[blen - 1] == '/')
    base[--blen] = '\0';

  g_string_append (xml, "<component type=\"desktop-application\"><id>");
  fdroid_xml_escape (xml, package_id);
  g_string_append (xml, "</id><metadata_license>CC0-1.0</metadata_license>");

  JsonObject *names = get_object (metadata, "name");
  if (names != NULL && json_object_get_size (names) > 0)
    append_localized (xml, "name", names, FALSE);
  else
    append_text_element (xml, "name", "", package_id);
  append_localized (xml, "summary", get_object (metadata, "summary"), FALSE);
  append_localized (xml, "description", get_object (metadata, "description"), TRUE);
  append_icon_and_screenshots (xml, metadata, base);

  g_autoptr(GPtrArray) cats = g_ptr_array_new ();
  JsonArray *catarr = get_array (metadata, "categories");
  for (guint i = 0; catarr != NULL && i < json_array_get_length (catarr); i++) {
    const char *c = json_array_get_string_element (catarr, i);
    if (c != NULL)
      fdroid_categories_map (c, cats);
  }
  fdroid_categories_fallback (cats);
  g_string_append (xml, "<categories>");
  for (guint i = 0; i < cats->len; i++)
    append_text_element (xml, "category", "", g_ptr_array_index (cats, i));
  g_string_append (xml, "</categories>");

  if (get_string (metadata, "license") != NULL)
    append_text_element (xml, "project_license", "", get_string (metadata, "license"));
  if (get_string (metadata, "authorName") != NULL) {
    g_string_append (xml, "<developer>");
    append_text_element (xml, "name", "", get_string (metadata, "authorName"));
    g_string_append (xml, "</developer>");
  }
  append_url (xml, "homepage", get_string (metadata, "webSite"));
  append_url (xml, "vcs-browser", get_string (metadata, "sourceCode"));
  append_url (xml, "bugtracker", get_string (metadata, "issueTracker"));
  JsonArray *donate = get_array (metadata, "donate");
  for (guint i = 0; donate != NULL && i < json_array_get_length (donate); i++)
    append_url (xml, "donation", json_array_get_string_element (donate, i));

  g_autofree char *vcode = g_strdup_printf ("%" G_GINT64_FORMAT, get_int (manifest, "versionCode", 0));
  const char *vname = get_string (manifest, "versionName");
  g_string_append (xml, "<releases><release version=\"");
  fdroid_xml_escape (xml, vname != NULL ? vname : vcode);
  g_string_append_printf (xml, "\" timestamp=\"%" G_GINT64_FORMAT "\"/></releases>",
                          get_int (version, "added", 0) / 1000);

  g_string_append (xml, "<launchable type=\"desktop-id\">");
  fdroid_xml_escape (xml, package_id);
  g_string_append (xml, ".desktop</launchable>");

  g_autoptr(GPtrArray) afs = g_ptr_array_new ();
  JsonObject *afobj = get_object (version, "antiFeatures");
  g_autoptr(GList) afnames = afobj != NULL ? json_object_get_members (afobj) : NULL;
  gboolean nsfw = FALSE;
  for (GList *l = afnames; l != NULL; l = l->next) {
    add_unique_name (afs, l->data);
    nsfw = nsfw || g_str_equal (l->data, "NSFW");
  }
  g_string_append (xml, "<content_rating type=\"oars-1.1\">");
  if (nsfw)
    g_string_append (xml, "<content_attribute id=\"sex-nudity\">intense</content_attribute>");
  g_string_append (xml, "</content_rating>");

  g_autoptr(GPtrArray) perms = g_ptr_array_new ();
  collect_permissions (perms, manifest, "usesPermission");
  collect_permissions (perms, manifest, "usesPermissionSdk23");
  g_autoptr(GPtrArray) signers = g_ptr_array_new_with_free_func (g_free);
  JsonArray *sarr = get_array (get_object (manifest, "signer"), "sha256");
  for (guint i = 0; sarr != NULL && i < json_array_get_length (sarr); i++) {
    const char *s = json_array_get_string_element (sarr, i);
    if (s != NULL)
      g_ptr_array_add (signers, g_ascii_strdown (s, -1));
  }

  g_autofree char *apk_url = g_strconcat (base, fname, NULL);
  g_autofree char *size = g_strdup_printf ("%" G_GINT64_FORMAT, get_int (file, "size", 0));
  g_autofree char *signer_s = join_names (signers);
  g_autofree char *perm_s = join_names (perms);
  g_autofree char *af_s = join_names (afs);
  g_autofree char *sha_l = g_ascii_strdown (sha, -1);

  append_anti_feature_texts (xml, afs, repo_anti_features, afobj);

  g_string_append (xml, "<custom>");
  append_custom (xml, "fdroid::apk-url", apk_url);
  append_custom (xml, "fdroid::apk-sha256", sha_l);
  append_custom (xml, "fdroid::apk-size", size);
  append_custom (xml, "fdroid::version-code", vcode);
  append_custom (xml, "fdroid::signer", signer_s);
  append_custom (xml, "fdroid::permissions", perm_s);
  append_custom (xml, "fdroid::anti-features", af_s);
  append_custom (xml, "fdroid::repo", repo_name);
  g_string_append (xml, "</custom></component>\n");
  *written = TRUE;
  return TRUE;
}
