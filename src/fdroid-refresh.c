#include "fdroid-refresh.h"
#include "fdroid-entry.h"
#include "fdroid-error.h"
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <string.h>

#define CONVERT_DEFAULT_PATH "/usr/libexec/gnome-software-fdroid/gs-fdroid-convert"

char *
fdroid_repo_cache_path (const char *cache_dir, const char *url)
{
  g_autofree char *hash = g_compute_checksum_for_string (G_CHECKSUM_SHA256, url, -1);
  return g_build_filename (cache_dir, hash, NULL);
}

char *
fdroid_convert_path (void)
{
  const char *env = g_getenv ("GS_FDROID_CONVERT");
  return g_strdup (env != NULL && env[0] != '\0' ? env : CONVERT_DEFAULT_PATH);
}

/* repo URL + a "/path" taken from the verified entry.json */
static char *
repo_url_for (const FdroidRepo *repo, const char *name)
{
  g_autofree char *base = g_strdup (repo->url);
  gsize len = strlen (base);

  while (len > 0 && base[len - 1] == '/')
    base[--len] = '\0';
  return g_strconcat (base, name[0] == '/' ? "" : "/", name, NULL);
}

static GBytes *
fetch_url (FdroidFetcher fetch, const char *url, GCancellable *cancellable, GError **error)
{
  GBytes *bytes;

  if (g_cancellable_set_error_if_cancelled (cancellable, error))
    return NULL;
  bytes = fetch (url, cancellable, error);
  if (bytes == NULL)
    g_prefix_error (error, _("Cannot download %s: "), url);
  return bytes;
}

/* The bytes must be what the signed entry.json promised. */
static gboolean
check_ref (GBytes *bytes, const FdroidFileRef *ref, GError **error)
{
  g_autofree char *hash = g_compute_checksum_for_bytes (G_CHECKSUM_SHA256, bytes);

  if (ref->size != 0 && g_bytes_get_size (bytes) != ref->size)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST,
                   _("%s has %" G_GSIZE_FORMAT " bytes, the signed entry says %" G_GUINT64_FORMAT),
                   ref->name, g_bytes_get_size (bytes), ref->size);
      return FALSE;
    }
  if (g_ascii_strcasecmp (hash, ref->sha256) != 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST,
                   _("%s does not match the SHA-256 of the signed entry"), ref->name);
      return FALSE;
    }
  return TRUE;
}

static gboolean
write_bytes (const char *path, GBytes *bytes, GError **error)
{
  gsize len;
  const char *data = g_bytes_get_data (bytes, &len);

  return g_file_set_contents (path, data, len, error);
}

/* Reads the cached timestamp. *@found is FALSE when there is no file; a file
 * that is not a plain decimal number is an error, never 0. */
static gboolean
read_cached_timestamp (const char *path, gboolean *found, gint64 *timestamp, GError **error)
{
  g_autoptr(GError) local = NULL;
  g_autofree char *text = NULL;
  guint64 value;

  *found = FALSE;
  if (!g_file_get_contents (path, &text, NULL, &local))
    {
      if (g_error_matches (local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
        return TRUE;
      g_propagate_error (error, g_steal_pointer (&local));
      return FALSE;
    }
  if (!g_ascii_string_to_unsigned (g_strstrip (text), 10, 0, G_MAXINT64, &value, &local))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG,
                   _("%s does not hold a valid timestamp: %s"), path, local->message);
      return FALSE;
    }
  *timestamp = (gint64) value;
  *found = TRUE;
  return TRUE;
}

static gboolean
run_converter (const FdroidRepo *repo, const char *index, const char *diff,
               const char *out_index, const char *out_xml,
               GCancellable *cancellable, GError **error)
{
  g_autofree char *exe = fdroid_convert_path ();
  g_autoptr(GPtrArray) argv = g_ptr_array_new ();
  /* One argument: a name that starts with "-" must never be read as an option. */
  g_autofree char *name_arg = g_strconcat ("--repo-name=", repo->name, NULL);
  g_autoptr(GSubprocess) proc = NULL;
  g_autofree char *err_text = NULL;
  g_autoptr(GError) local = NULL;

  g_ptr_array_add (argv, exe);
  g_ptr_array_add (argv, name_arg);
  g_ptr_array_add (argv, "--repo-url");
  g_ptr_array_add (argv, repo->url);
  g_ptr_array_add (argv, "--index");
  g_ptr_array_add (argv, (gpointer) index);
  if (diff != NULL)
    {
      g_ptr_array_add (argv, "--diff");
      g_ptr_array_add (argv, (gpointer) diff);
      g_ptr_array_add (argv, "--out-index");
      g_ptr_array_add (argv, (gpointer) out_index);
    }
  g_ptr_array_add (argv, "--out-xml");
  g_ptr_array_add (argv, (gpointer) out_xml);
  g_ptr_array_add (argv, NULL);

  proc = g_subprocess_newv ((const char *const *) argv->pdata,
                            G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_PIPE, error);
  if (proc == NULL)
    {
      g_prefix_error (error, _("Cannot start %s: "), exe);
      return FALSE;
    }
  if (!g_subprocess_communicate_utf8 (proc, NULL, cancellable, NULL, &err_text, error))
    {
      g_subprocess_force_exit (proc);
      return FALSE;
    }
  if (!g_subprocess_get_successful (proc))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED,
                   _("The catalogue converter failed: %s"),
                   err_text != NULL && err_text[0] != '\0' ? g_strstrip (err_text) : _("no error message"));
      return FALSE;
    }
  return TRUE;
}

/* Applies @diff_ref to the cached index; the converter replaces index and
 * catalogue atomically or touches neither. */
static gboolean
refresh_with_diff (const FdroidRepo *repo, const FdroidFileRef *diff_ref, const char *dir,
                   const char *old_ts, FdroidFetcher fetch, GCancellable *cancellable, GError **error)
{
  g_autofree char *url = repo_url_for (repo, diff_ref->name);
  g_autofree char *idx = g_build_filename (dir, "index-v2.json", NULL);
  g_autofree char *cat = g_build_filename (dir, "catalogue.xml.gz", NULL);
  g_autofree char *ts = g_build_filename (dir, "entry.timestamp", NULL);
  g_autofree char *diff_tmp = g_build_filename (dir, "diff.json.tmp", NULL);
  g_autoptr(GBytes) diff = fetch_url (fetch, url, cancellable, error);
  g_autoptr(GError) local = NULL;
  gboolean ok;

  if (diff == NULL || !check_ref (diff, diff_ref, error) || !write_bytes (diff_tmp, diff, error))
    return FALSE;

  /* The index and its timestamp must never disagree: drop the timestamp while
   * the converter may replace the index, and put it back if it did not. */
  if (g_unlink (ts) != 0)
    {
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                   _("Cannot remove %s: %s"), ts, g_strerror (errno));
      g_unlink (diff_tmp);
      return FALSE;
    }
  ok = run_converter (repo, idx, diff_tmp, idx, cat, cancellable, error);
  g_unlink (diff_tmp);
  if (!ok && !g_file_set_contents (ts, old_ts, -1, &local))
    g_warning ("Cannot restore %s after a failed conversion: %s", ts, local->message);
  return ok;
}

static gboolean
refresh_with_full_index (const FdroidRepo *repo, const FdroidEntry *entry, const char *dir,
                         FdroidFetcher fetch, GCancellable *cancellable, GError **error)
{
  g_autofree char *url = repo_url_for (repo, entry->index_name);
  g_autofree char *idx = g_build_filename (dir, "index-v2.json", NULL);
  g_autofree char *idx_tmp = g_build_filename (dir, "index-v2.json.tmp", NULL);
  g_autofree char *cat = g_build_filename (dir, "catalogue.xml.gz", NULL);
  g_autofree char *ts = g_build_filename (dir, "entry.timestamp", NULL);
  g_autoptr(GBytes) index = fetch_url (fetch, url, cancellable, error);
  FdroidFileRef ref = { entry->index_name, entry->index_sha256, entry->index_size };

  if (index == NULL || !check_ref (index, &ref, error) || !write_bytes (idx_tmp, index, error))
    return FALSE;
  if (!run_converter (repo, idx_tmp, NULL, NULL, cat, cancellable, error))
    {
      g_unlink (idx_tmp);
      return FALSE;
    }
  /* The old timestamp must not outlive the old index it described. */
  if (g_unlink (ts) != 0 && errno != ENOENT)
    {
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                   _("Cannot remove %s: %s"), ts, g_strerror (errno));
      g_unlink (idx_tmp);
      return FALSE;
    }
  if (g_rename (idx_tmp, idx) != 0)
    {
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                   _("Cannot replace %s: %s"), idx, g_strerror (errno));
      g_unlink (idx_tmp);
      return FALSE;
    }
  return TRUE;
}

gboolean
fdroid_refresh_repo_changed (FdroidRepo *repo, const char *cache_dir, FdroidFetcher fetch,
                             GCancellable *cancellable, gboolean *changed, GError **error)
{
  g_autofree char *dir = fdroid_repo_cache_path (cache_dir, repo->url);
  g_autofree char *jar_url = repo_url_for (repo, "entry.jar");
  g_autofree char *ts = g_build_filename (dir, "entry.timestamp", NULL);
  g_autofree char *idx = g_build_filename (dir, "index-v2.json", NULL);
  g_autofree char *cat = g_build_filename (dir, "catalogue.xml.gz", NULL);
  g_autofree char *old_ts = NULL;
  gint64 old_value = 0;
  gboolean have_old = FALSE;
  g_autofree char *new_ts = NULL;
  g_autoptr(GBytes) jar = NULL;
  g_autoptr(GError) entry_error = NULL;
  g_autoptr(FdroidEntry) entry = NULL;
  const FdroidFileRef *diff_ref = NULL;
  gboolean ok;

  if (changed != NULL)
    *changed = FALSE;
  if (g_mkdir_with_parents (dir, 0700) != 0)
    {
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                   _("Cannot create %s: %s"), dir, g_strerror (errno));
      return FALSE;
    }

  jar = fetch_url (fetch, jar_url, cancellable, &entry_error);
  if (jar == NULL)
    {
      /* Only index v2 is supported and entry.jar is how a v2 repository starts:
       * a repository that does not serve it is told apart from the other
       * failures (a cancellation stays one). */
      if (g_error_matches (entry_error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        g_propagate_error (error, g_steal_pointer (&entry_error));
      else
        g_set_error (error, FDROID_ERROR, FDROID_ERROR_NO_ENTRY, "%s", entry_error->message);
      return FALSE;
    }
  entry = fdroid_entry_verify (jar, repo->fingerprint, error);
  if (entry == NULL)
    return FALSE;

  new_ts = g_strdup_printf ("%" G_GINT64_FORMAT, entry->timestamp);
  if (!read_cached_timestamp (ts, &have_old, &old_value, error))
    return FALSE;
  if (have_old)
    {
      old_ts = g_strdup_printf ("%" G_GINT64_FORMAT, old_value);
      /* A signed but older entry is a replay of a past release: refuse it. */
      if (entry->timestamp < old_value)
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_ROLLBACK,
                       _("%s offers an index from %s, older than the cached one from %s"),
                       repo->name, new_ts, old_ts);
          return FALSE;
        }
    }
  if (old_ts != NULL && g_file_test (cat, G_FILE_TEST_IS_REGULAR))
    {
      if (g_strcmp0 (old_ts, new_ts) == 0)
        {
          /* still current: rewrite the file so its mtime records this check */
          return g_file_set_contents (ts, new_ts, -1, error);
        }
      if (g_file_test (idx, G_FILE_TEST_IS_REGULAR))
        diff_ref = g_hash_table_lookup (entry->diffs, old_ts);
    }

  if (diff_ref != NULL)
    ok = refresh_with_diff (repo, diff_ref, dir, old_ts, fetch, cancellable, error);
  else
    ok = refresh_with_full_index (repo, entry, dir, fetch, cancellable, error);
  if (!ok)
    return FALSE;

  /* Written last: it vouches for index-v2.json and catalogue.xml.gz. */
  if (!g_file_set_contents (ts, new_ts, -1, error))
    return FALSE;
  if (changed != NULL)
    *changed = TRUE;
  return TRUE;
}

gboolean
fdroid_refresh_repo (FdroidRepo *repo, const char *cache_dir, FdroidFetcher fetch,
                     GCancellable *cancellable, GError **error)
{
  return fdroid_refresh_repo_changed (repo, cache_dir, fetch, cancellable, NULL, error);
}

gboolean
fdroid_cache_age_is_fresh (gint64 mtime_secs, gint64 now_secs, guint64 cache_age_secs)
{
  if (cache_age_secs == 0)
    return FALSE;
  /* a modification time in the future is not evidence of freshness */
  if (mtime_secs > now_secs)
    return FALSE;
  return (guint64) (now_secs - mtime_secs) < cache_age_secs;
}

gboolean
fdroid_repo_cache_is_fresh (const FdroidRepo *repo, const char *cache_dir, guint64 cache_age_secs)
{
  g_autofree char *dir = fdroid_repo_cache_path (cache_dir, repo->url);
  g_autofree char *ts = g_build_filename (dir, "entry.timestamp", NULL);
  g_autofree char *cat = g_build_filename (dir, "catalogue.xml.gz", NULL);
  GStatBuf st;

  if (g_stat (ts, &st) != 0 || !g_file_test (cat, G_FILE_TEST_IS_REGULAR))
    return FALSE;
  return fdroid_cache_age_is_fresh (st.st_mtime, g_get_real_time () / G_USEC_PER_SEC, cache_age_secs);
}
