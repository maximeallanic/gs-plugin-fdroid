/* Hand-installed APKs that are a catalogue release, see gs-fdroid-adopt.h. */

#include <glib/gi18n.h>
#include <glib/gstdio.h>

#include "fdroid-apk.h"
#include "gs-fdroid-adopt.h"
#include "gs-fdroid-installed.h"

/* What identifies one state of a file: a rewrite that keeps the size and restores the modification time (cp -p,
 * rsync -t, tar) still moves the change time, and a replacement by rename moves the inode. */
typedef struct {
  guint64 inode;
  gint64 size;
  gint64 mtime_sec, mtime_nsec;
  gint64 ctime_sec, ctime_nsec;
} FileIdentity;

typedef struct {
  FileIdentity identity;
  char *sha256;
} HashedApk;

static FileIdentity
identity_of (const GStatBuf *st)
{
  return (FileIdentity) { st->st_ino, st->st_size, st->st_mtim.tv_sec, st->st_mtim.tv_nsec, st->st_ctim.tv_sec,
                          st->st_ctim.tv_nsec };
}

static gboolean
identity_equal (const FileIdentity *a, const FileIdentity *b)
{
  return a->inode == b->inode && a->size == b->size && a->mtime_sec == b->mtime_sec &&
         a->mtime_nsec == b->mtime_nsec && a->ctime_sec == b->ctime_sec && a->ctime_nsec == b->ctime_nsec;
}

static void
hashed_apk_free (HashedApk *hashed)
{
  g_free (hashed->sha256);
  g_free (hashed);
}

/* path -> HashedApk; plugin jobs run on one worker thread, tests on another */
static GMutex hashes_lock;
static GHashTable *hashes;

static char *
compute_sha256 (const char *path, GError **error)
{
  g_autoptr(GFile) file = g_file_new_for_path (path);
  g_autoptr(GFileInputStream) stream = g_file_read (file, NULL, error);
  g_autoptr(GChecksum) checksum = g_checksum_new (G_CHECKSUM_SHA256);
  guchar buffer[64 * 1024];
  gssize count;

  if (stream == NULL)
    return NULL;
  while ((count = g_input_stream_read (G_INPUT_STREAM (stream), buffer, sizeof buffer, NULL, error)) > 0)
    g_checksum_update (checksum, buffer, count);
  if (count < 0)
    return NULL;
  return g_strdup (g_checksum_get_string (checksum));
}

/* The SHA-256 of @path, from the memo while the file is unchanged; @identity is the state of the file it describes. */
static char *
apk_sha256 (const char *path, FileIdentity *identity, GError **error)
{
  g_autoptr(GMutexLocker) locker = g_mutex_locker_new (&hashes_lock);
  HashedApk *hashed;
  GStatBuf st;

  if (g_stat (path, &st) != 0)
    {
      int saved = errno;

      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (saved), _("Cannot read %s: %s"), path,
                   g_strerror (saved));
      return NULL;
    }
  if (hashes == NULL)
    hashes = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) hashed_apk_free);
  hashed = g_hash_table_lookup (hashes, path);
  *identity = identity_of (&st);
  if (hashed == NULL || !identity_equal (&hashed->identity, identity))
    {
      char *sha256 = compute_sha256 (path, error);

      if (sha256 == NULL)
        return NULL;
      hashed = g_new0 (HashedApk, 1);
      hashed->identity = *identity;
      hashed->sha256 = sha256;
      g_hash_table_replace (hashes, g_strdup (path), hashed);
    }
  return g_strdup (hashed->sha256);
}

/* Is @path still the file that @identity describes? */
static gboolean
still_the_same_file (const char *path, const FileIdentity *identity)
{
  GStatBuf st;
  FileIdentity now;

  if (g_stat (path, &st) != 0)
    return FALSE;
  now = identity_of (&st);
  return identity_equal (&now, identity);
}

/* The <component>s of every repository that publish @package. */
static GPtrArray *
find_components (XbSilo *silo, const char *package, GError **error)
{
  g_autoptr(XbQuery) query = xb_query_new (silo, "components/component/id[text()=?]", error);
  g_auto(XbQueryContext) context = XB_QUERY_CONTEXT_INIT ();
  g_autoptr(GPtrArray) ids = NULL;
  g_autoptr(GError) local = NULL;
  GPtrArray *components = g_ptr_array_new_with_free_func (g_object_unref);

  if (query == NULL)
    {
      g_ptr_array_unref (components);
      return NULL;
    }
  xb_value_bindings_bind_str (xb_query_context_get_bindings (&context), 0, package, NULL);
  ids = xb_silo_query_with_context (silo, query, &context, &local);
  if (ids == NULL && !g_error_matches (local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
    {
      g_propagate_error (error, g_steal_pointer (&local));
      g_ptr_array_unref (components);
      return NULL;
    }
  for (guint i = 0; ids != NULL && i < ids->len; i++)
    g_ptr_array_add (components, xb_node_get_parent (g_ptr_array_index (ids, i)));
  return components;
}

/* The state the plugin would have recorded installing @component's APK at @apk_path. */
static FdroidInstalled *
entry_for (const char *package, XbNode *component, const char *apk_path)
{
  g_autoptr(XbNode) components = xb_node_get_parent (component);
  g_autoptr(FdroidInstalled) entry = g_new0 (FdroidInstalled, 1);
  g_autoptr(GError) local = NULL;
  const char *repo = components != NULL ? xb_node_get_attr (components, "origin") : NULL;
  const char *code_text = xb_node_query_text (component, "custom/value[@key='fdroid::version-code']", NULL);
  const char *version = xb_node_query_attr (component, "releases/release", "version", NULL);
  guint64 code;

  if (repo == NULL || repo[0] == '\0' || code_text == NULL ||
      !g_ascii_string_to_unsigned (code_text, 10, 1, G_MAXINT64, &code, NULL))
    return NULL;
  entry->signer = fdroid_apk_signer_sha256 (apk_path, &local);
  if (entry->signer == NULL)
    {
      g_warning ("Not adopting %s: %s", package, local->message);
      return NULL;
    }
  entry->package = g_strdup (package);
  entry->repo = g_strdup (repo);
  entry->version_code = (gint64) code;
  entry->version = version != NULL && version[0] != '\0' ? g_strdup (version) : NULL;
  entry->permissions = gs_fdroid_component_list (component, "fdroid::permissions");
  entry->anti_features = gs_fdroid_component_list (component, "fdroid::anti-features");
  return g_steal_pointer (&entry);
}

/* The entry adopting @package, or NULL when no catalogue release is its APK. */
static FdroidInstalled *
adopt_one (XbSilo *silo, const char *apk_dir, const char *package, GError **error)
{
  g_autoptr(GPtrArray) components = find_components (silo, package, error);
  g_autofree char *apk_path = NULL;
  g_autofree char *sha256 = NULL;
  g_autoptr(GError) local = NULL;
  FileIdentity identity;

  if (components == NULL)
    return NULL;
  if (components->len == 0)
    return NULL;
  apk_path = g_strdup_printf ("%s/%s.apk", apk_dir, package);
  sha256 = apk_sha256 (apk_path, &identity, &local);
  if (sha256 == NULL)
    {
      /* removed while we looked: the next scan no longer lists it */
      g_debug ("Not adopting %s: %s", package, local->message);
      return NULL;
    }
  for (guint i = 0; i < components->len; i++)
    {
      XbNode *component = g_ptr_array_index (components, i);
      const char *published = xb_node_query_text (component, "custom/value[@key='fdroid::apk-sha256']", NULL);

      if (published != NULL && g_ascii_strcasecmp (published, sha256) == 0)
        {
          FdroidInstalled *entry = entry_for (package, component, apk_path);

          /* the signer was read after the hash: the client may have replaced the APK in between (an update), and
           * the entry must describe one file. Not adopted this time, the next scan decides again. */
          if (entry != NULL && !still_the_same_file (apk_path, &identity))
            {
              g_debug ("Not adopting %s: its APK changed while it was read", package);
              fdroid_installed_free (entry);
              return NULL;
            }
          return entry;
        }
    }
  return NULL;
}

gboolean
gs_fdroid_adopt_hand_installed (XbSilo *silo, const char *atl_data_base, const char *state_path,
                                GHashTable *installed, GError **error)
{
  g_autofree char *apk_dir = g_build_filename (atl_data_base, "_installed_apks_", NULL);
  g_autoptr(GPtrArray) adopted = g_ptr_array_new ();
  GHashTableIter iter;
  FdroidInstalled *entry;

  g_hash_table_iter_init (&iter, installed);
  while (g_hash_table_iter_next (&iter, NULL, (gpointer *) &entry))
    {
      FdroidInstalled *adoption;

      if (!g_str_equal (entry->repo, FDROID_REPO_LOCAL))
        continue;
      adoption = adopt_one (silo, apk_dir, entry->package, error);
      if (adoption == NULL && error != NULL && *error != NULL)
        {
          g_ptr_array_set_free_func (adopted, (GDestroyNotify) fdroid_installed_free);
          return FALSE;
        }
      if (adoption != NULL)
        g_ptr_array_add (adopted, adoption);
    }

  for (guint i = 0; i < adopted->len; i++)
    {
      FdroidInstalled *adoption = g_ptr_array_index (adopted, i);
      g_autoptr(GError) record_error = NULL;

      /* Adoption is an enrichment of a scan that is otherwise valid: a state file that cannot be written (read-only
       * directory, full disk) must not take the listing of every installed app down with it. An app that could not
       * be recorded is not shown as adopted either, so what is listed is what the next scan finds. */
      if (!fdroid_state_record (state_path, adoption, &record_error))
        {
          g_warning ("Cannot record %s, installed outside GNOME Software: %s (it stays listed as installed by hand)",
                     adoption->package, record_error->message);
          fdroid_installed_free (adoption);
          continue;
        }
      g_debug ("Adopted %s: release %" G_GINT64_FORMAT " of %s", adoption->package, adoption->version_code,
               adoption->repo);
      /* the key is the entry's own package string, replaced together with it */
      g_hash_table_replace (installed, adoption->package, adoption);
    }
  return TRUE;
}
