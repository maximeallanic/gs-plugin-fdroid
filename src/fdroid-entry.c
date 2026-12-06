#include "fdroid-entry.h"

#include <archive.h>
#include <archive_entry.h>
#include <gnutls/gnutls.h>
#include <gnutls/pkcs7.h>
#include <gnutls/x509.h>
#include <json-glib/json-glib.h>
#include <glib/gi18n-lib.h>
#include <string.h>

/* Upper bound for one jar member: entry.json is a few KiB, never trust more. */
#define MAX_MEMBER_SIZE (4 * 1024 * 1024)
/* Upper bound for everything kept in memory before authentication. */
#define MAX_TOTAL_SIZE (8 * 1024 * 1024)

void
fdroid_file_ref_free (FdroidFileRef *ref)
{
  if (ref == NULL)
    return;
  g_free (ref->name);
  g_free (ref->sha256);
  g_free (ref);
}

void
fdroid_entry_free (FdroidEntry *entry)
{
  if (entry == NULL)
    return;
  g_free (entry->index_name);
  g_free (entry->index_sha256);
  g_clear_pointer (&entry->diffs, g_hash_table_unref);
  g_free (entry);
}

/* ---- jar reading ---- */

/* Members that take part in verification; everything else is skipped without
 * being decompressed, since nothing is authenticated yet. */
static gboolean
is_wanted_member (const char *name)
{
  if (g_strcmp0 (name, "entry.json") == 0 || g_strcmp0 (name, "META-INF/MANIFEST.MF") == 0)
    return TRUE;
  if (!g_str_has_prefix (name, "META-INF/") || strchr (name + strlen ("META-INF/"), '/') != NULL)
    return FALSE;
  return g_str_has_suffix (name, ".SF") || g_str_has_suffix (name, ".RSA") ||
         g_str_has_suffix (name, ".DSA") || g_str_has_suffix (name, ".EC");
}

/* Returns name -> GBytes* of the members needed to verify the jar. */
static GHashTable *
read_jar (GBytes *jar, GError **error)
{
  gsize size;
  const void *data = g_bytes_get_data (jar, &size);
  struct archive *a = archive_read_new ();
  g_autoptr(GHashTable) members =
    g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_bytes_unref);
  struct archive_entry *ae;
  gint64 total = 0;
  int r;

  archive_read_support_format_zip (a);
  if (archive_read_open_memory (a, data, size) != ARCHIVE_OK)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                   _("entry.jar is not a readable archive: %s"), archive_error_string (a));
      archive_read_free (a);
      return NULL;
    }

  while ((r = archive_read_next_header (a, &ae)) == ARCHIVE_OK)
    {
      if (archive_entry_filetype (ae) != AE_IFREG || !is_wanted_member (archive_entry_pathname (ae)))
        {
          archive_read_data_skip (a);
          continue;
        }
      gint64 len = archive_entry_size_is_set (ae) ? archive_entry_size (ae) : -1;
      if (len < 0 || len > MAX_MEMBER_SIZE || total + len > MAX_TOTAL_SIZE)
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                       _("entry.jar member %s has an unacceptable size"), archive_entry_pathname (ae));
          archive_read_free (a);
          return NULL;
        }
      total += len;
      g_autofree guint8 *buf = g_malloc (len + 1);
      la_ssize_t got = archive_read_data (a, buf, len);
      if (got != len)
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                       _("Cannot read entry.jar member %s: %s"), archive_entry_pathname (ae),
                       archive_error_string (a) ? archive_error_string (a) : "short read");
          archive_read_free (a);
          return NULL;
        }
      g_hash_table_replace (members, g_strdup (archive_entry_pathname (ae)),
                            g_bytes_new_take (g_steal_pointer (&buf), len));
    }
  if (r != ARCHIVE_EOF)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                   _("entry.jar is corrupt: %s"), archive_error_string (a));
      archive_read_free (a);
      return NULL;
    }
  archive_read_free (a);
  return g_steal_pointer (&members);
}

/* ---- JAR manifest / signature file parsing ---- */

/* Joins continuation lines (starting with a single space) and splits into
 * lines; handles CRLF. Returns a NULL-terminated vector. */
static GStrv
manifest_lines (GBytes *bytes)
{
  gsize len;
  const char *d = g_bytes_get_data (bytes, &len);
  g_autofree char *text = g_strndup (d, len);
  g_autoptr(GPtrArray) out = g_ptr_array_new_with_free_func (g_free);
  g_auto(GStrv) raw = g_strsplit (text, "\n", -1);

  for (int i = 0; raw[i] != NULL; i++)
    {
      gsize l = strlen (raw[i]);
      if (l > 0 && raw[i][l - 1] == '\r')
        raw[i][--l] = '\0';
      if (raw[i][0] == ' ' && out->len > 0)
        {
          char *prev = g_ptr_array_index (out, out->len - 1);
          g_ptr_array_index (out, out->len - 1) = g_strconcat (prev, raw[i] + 1, NULL);
          g_free (prev);
        }
      else
        g_ptr_array_add (out, g_strdup (raw[i]));
    }
  g_ptr_array_add (out, NULL);
  return (GStrv) g_ptr_array_free (g_steal_pointer (&out), FALSE);
}

/* Main-section attribute (before the first blank line). */
static char *
main_attribute (GBytes *bytes, const char *key)
{
  g_auto(GStrv) lines = manifest_lines (bytes);
  g_autofree char *prefix = g_strconcat (key, ": ", NULL);
  for (int i = 0; lines[i] != NULL && lines[i][0] != '\0'; i++)
    if (g_ascii_strncasecmp (lines[i], prefix, strlen (prefix)) == 0)
      return g_strdup (lines[i] + strlen (prefix));
  return NULL;
}

/* Attribute of the section "Name: <section>". */
static char *
section_attribute (GBytes *bytes, const char *section, const char *key)
{
  g_auto(GStrv) lines = manifest_lines (bytes);
  g_autofree char *name_line = g_strconcat ("Name: ", section, NULL);
  g_autofree char *prefix = g_strconcat (key, ": ", NULL);
  gboolean in_section = FALSE;

  for (int i = 0; lines[i] != NULL; i++)
    {
      if (lines[i][0] == '\0')
        {
          in_section = FALSE;
          continue;
        }
      if (g_str_has_prefix (lines[i], "Name: "))
        in_section = g_strcmp0 (lines[i], name_line) == 0;
      else if (in_section && g_ascii_strncasecmp (lines[i], prefix, strlen (prefix)) == 0)
        return g_strdup (lines[i] + strlen (prefix));
    }
  return NULL;
}

static gboolean
digest_matches (GBytes *data, const char *b64_expected)
{
  if (b64_expected == NULL)
    return FALSE;
  g_autofree char *got = NULL;
  gsize len;
  const guchar *d = g_bytes_get_data (data, &len);
  g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
  guint8 raw[32];
  gsize raw_len = sizeof raw;
  g_checksum_update (sum, d, len);
  g_checksum_get_digest (sum, raw, &raw_len);
  got = g_base64_encode (raw, raw_len);
  return strcmp (got, b64_expected) == 0;
}

/* ---- signature ---- */

static gboolean
fingerprint_equal (const char *a, const char *b)
{
  return a != NULL && b != NULL && g_ascii_strcasecmp (a, b) == 0;
}

static char *
cert_sha256_hex (gnutls_x509_crt_t crt)
{
  guint8 buf[32];
  size_t n = sizeof buf;
  if (gnutls_x509_crt_get_fingerprint (crt, GNUTLS_DIG_SHA256, buf, &n) < 0)
    return NULL;
  GString *s = g_string_new (NULL);
  for (size_t i = 0; i < n; i++)
    g_string_append_printf (s, "%02X", buf[i]);
  return g_string_free (s, FALSE);
}

static gboolean
verify_signature (GBytes *sig_block, GBytes *sf, const char *fingerprint, GError **error)
{
  gnutls_pkcs7_t p7 = NULL;
  gnutls_x509_crt_t crt = NULL;
  gnutls_datum_t der, sf_d, crt_der = { NULL, 0 };
  gboolean ok = FALSE;
  int rc;

  der.data = (void *) g_bytes_get_data (sig_block, NULL);
  der.size = g_bytes_get_size (sig_block);
  sf_d.data = (void *) g_bytes_get_data (sf, NULL);
  sf_d.size = g_bytes_get_size (sf);

  if ((rc = gnutls_pkcs7_init (&p7)) < 0 ||
      (rc = gnutls_pkcs7_import (p7, &der, GNUTLS_X509_FMT_DER)) < 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIGNATURE,
                   _("Cannot parse the PKCS#7 signature: %s"), gnutls_strerror (rc));
      goto out;
    }
  if ((rc = gnutls_pkcs7_get_crt_raw2 (p7, 0, &crt_der)) < 0 ||
      (rc = gnutls_x509_crt_init (&crt)) < 0 ||
      (rc = gnutls_x509_crt_import (crt, &crt_der, GNUTLS_X509_FMT_DER)) < 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIGNATURE,
                   _("Cannot read the signer certificate: %s"), gnutls_strerror (rc));
      goto out;
    }

  g_autofree char *got = cert_sha256_hex (crt);
  if (!fingerprint_equal (got, fingerprint))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_FINGERPRINT,
                   _("Repository signer fingerprint %s does not match the pinned %s"),
                   got ? got : "(unreadable)", fingerprint);
      goto out;
    }

  /* The certificate is pinned by fingerprint, so no chain validation is needed;
   * the signature itself must verify against that certificate. Validity dates
   * are ignored on purpose (both time flags are needed, each is checked at a
   * different level): the pinned key stays trusted after its notAfter, as in
   * F-Droid and Android. */
  if ((rc = gnutls_pkcs7_verify_direct (p7, crt, 0, &sf_d,
                                             GNUTLS_VERIFY_DISABLE_TIME_CHECKS |
                                             GNUTLS_VERIFY_DISABLE_TRUSTED_TIME_CHECKS)) < 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIGNATURE,
                   _("The signature file is not signed by the repository key: %s"),
                   gnutls_strerror (rc));
      goto out;
    }
  ok = TRUE;

out:
  gnutls_free (crt_der.data);
  if (crt)
    gnutls_x509_crt_deinit (crt);
  if (p7)
    gnutls_pkcs7_deinit (p7);
  return ok;
}

/* Finds META-INF/<base>.SF and its signature block (.RSA, .DSA or .EC). */
static gboolean
find_signature (GHashTable *members, GBytes **sf, GBytes **block, GError **error)
{
  GHashTableIter it;
  gpointer k, v;
  g_hash_table_iter_init (&it, members);
  while (g_hash_table_iter_next (&it, &k, &v))
    {
      const char *name = k;
      if (!g_str_has_prefix (name, "META-INF/") || !g_str_has_suffix (name, ".SF"))
        continue;
      g_autofree char *base = g_strndup (name, strlen (name) - 3);
      static const char *const exts[] = { ".RSA", ".DSA", ".EC", NULL };
      for (int i = 0; exts[i] != NULL; i++)
        {
          g_autofree char *candidate = g_strconcat (base, exts[i], NULL);
          GBytes *b = g_hash_table_lookup (members, candidate);
          if (b != NULL)
            {
              *sf = v;
              *block = b;
              return TRUE;
            }
        }
    }
  g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_BAD_SIGNATURE,
                       _("entry.jar has no signature file with a signature block"));
  return FALSE;
}

/* ---- entry.json ---- */

static gboolean
is_hex64 (const char *s)
{
  if (s == NULL || strlen (s) != 64)
    return FALSE;
  for (const char *p = s; *p; p++)
    if (!g_ascii_isxdigit (*p))
      return FALSE;
  return TRUE;
}

static const char *
member_string (JsonObject *o, const char *key)
{
  JsonNode *n = json_object_get_member (o, key);
  if (n == NULL || !JSON_NODE_HOLDS_VALUE (n) || json_node_get_value_type (n) != G_TYPE_STRING)
    return NULL;
  return json_node_get_string (n);
}

/* Non-negative JSON integer (not a float, string or boolean). */
static gboolean
member_uint (JsonObject *o, const char *key, gint64 *out)
{
  JsonNode *n = json_object_get_member (o, key);
  if (n == NULL || !JSON_NODE_HOLDS_VALUE (n) || json_node_get_value_type (n) != G_TYPE_INT64)
    return FALSE;
  *out = json_node_get_int (n);
  return *out >= 0;
}

static FdroidFileRef *
parse_file_ref (JsonObject *o)
{
  const char *name = member_string (o, "name");
  const char *sha = member_string (o, "sha256");
  gint64 size;

  if (name == NULL || *name == '\0' || !is_hex64 (sha) || !member_uint (o, "size", &size))
    return NULL;
  FdroidFileRef *ref = g_new0 (FdroidFileRef, 1);
  ref->name = g_strdup (name);
  ref->sha256 = g_ascii_strdown (sha, -1);
  ref->size = size;
  return ref;
}

static FdroidEntry *
invalid_entry (GError **error)
{
  g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                       _("entry.json does not have the expected structure"));
  return NULL;
}

FdroidEntry *
fdroid_entry_parse_json (GBytes *json, GError **error)
{
  g_autoptr(JsonParser) parser = json_parser_new ();
  g_autoptr(GError) local = NULL;
  gsize len;
  const char *d = g_bytes_get_data (json, &len);

  if (!json_parser_load_from_data (parser, d, len, &local))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                   _("entry.json is not valid JSON: %s"), local->message);
      return NULL;
    }
  JsonNode *root = json_parser_get_root (parser);
  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
    return invalid_entry (error);
  JsonObject *obj = json_node_get_object (root);
  gint64 timestamp;
  if (!member_uint (obj, "timestamp", &timestamp) || !json_object_has_member (obj, "index"))
    return invalid_entry (error);
  JsonNode *index_node = json_object_get_member (obj, "index");
  if (!JSON_NODE_HOLDS_OBJECT (index_node))
    return invalid_entry (error);

  g_autoptr(FdroidEntry) e = g_new0 (FdroidEntry, 1);
  e->diffs = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
                                    (GDestroyNotify) fdroid_file_ref_free);
  e->timestamp = timestamp;
  {
    FdroidFileRef *tmp = parse_file_ref (json_node_get_object (index_node));
    if (tmp == NULL)
      return invalid_entry (error);
    e->index_name = g_steal_pointer (&tmp->name);
    e->index_sha256 = g_steal_pointer (&tmp->sha256);
    e->index_size = tmp->size;
    fdroid_file_ref_free (tmp);
  }

  if (json_object_has_member (obj, "diffs"))
    {
      JsonNode *dn = json_object_get_member (obj, "diffs");
      if (!JSON_NODE_HOLDS_OBJECT (dn))
        return invalid_entry (error);
      JsonObject *diffs = json_node_get_object (dn);
      g_autoptr(GList) members = json_object_get_members (diffs);
      for (GList *l = members; l != NULL; l = l->next)
        {
          JsonNode *n = json_object_get_member (diffs, l->data);
          FdroidFileRef *ref = JSON_NODE_HOLDS_OBJECT (n) ? parse_file_ref (json_node_get_object (n)) : NULL;
          if (ref == NULL)
            return invalid_entry (error);
          g_hash_table_replace (e->diffs, g_strdup (l->data), ref);
        }
    }
  return g_steal_pointer (&e);

}

FdroidEntry *
fdroid_entry_verify (GBytes *jar, const char *fingerprint, GError **error)
{
  g_return_val_if_fail (jar != NULL, NULL);
  if (!is_hex64 (fingerprint))
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_BAD_FINGERPRINT,
                           _("The repository fingerprint must be 64 hexadecimal digits"));
      return NULL;
    }

  g_autoptr(GHashTable) members = read_jar (jar, error);
  if (members == NULL)
    return NULL;

  GBytes *sf = NULL, *block = NULL;
  if (!find_signature (members, &sf, &block, error))
    return NULL;
  if (!verify_signature (block, sf, fingerprint, error))
    return NULL;

  GBytes *manifest = g_hash_table_lookup (members, "META-INF/MANIFEST.MF");
  GBytes *json = g_hash_table_lookup (members, "entry.json");
  if (manifest == NULL || json == NULL)
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                           _("entry.jar lacks MANIFEST.MF or entry.json"));
      return NULL;
    }

  g_autofree char *manifest_digest = main_attribute (sf, "SHA-256-Digest-Manifest");
  if (!digest_matches (manifest, manifest_digest))
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST,
                           _("MANIFEST.MF does not match the signed digest"));
      return NULL;
    }
  g_autofree char *json_digest = section_attribute (manifest, "entry.json", "SHA-256-Digest");
  if (!digest_matches (json, json_digest))
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST,
                           _("entry.json does not match the digest in the signed manifest"));
      return NULL;
    }

  return fdroid_entry_parse_json (json, error);
}
