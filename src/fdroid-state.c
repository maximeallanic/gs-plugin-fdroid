#include <errno.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>

#include "fdroid-state.h"

/*
 * Every read-modify-write of state.conf (record, forget) runs under this lock:
 * two installs finishing together would otherwise each load the file, add their
 * own entry and rename, and the second rename would drop the first entry. The
 * plugin's worker thread already runs one job at a time; the lock makes the
 * guarantee a property of this module rather than of its callers. It covers
 * threads of one process, not a second GNOME Software process. Readers (the
 * scan) need no lock: the file is replaced by an atomic rename.
 */
static GMutex state_lock;

void
fdroid_installed_free (FdroidInstalled *installed)
{
  if (installed == NULL)
    return;
  g_free (installed->package);
  g_free (installed->repo);
  g_free (installed->version);
  g_free (installed->signer);
  g_strfreev (installed->permissions);
  g_strfreev (installed->anti_features);
  g_free (installed);
}

char *
fdroid_state_default_atl_base (void)
{
  return g_build_filename (g_get_user_data_dir (), "android_translation_layer", NULL);
}

char *
fdroid_state_default_path (void)
{
  return g_build_filename (g_get_user_data_dir (), "gnome-software-fdroid", "state.conf", NULL);
}

/* An empty key file when the file does not exist; NULL and @error set when it cannot be parsed. */
static GKeyFile *
load_state_strict (const char *state_path, GError **error)
{
  g_autoptr(GKeyFile) kf = g_key_file_new ();
  g_autoptr(GError) local = NULL;

  if (!g_key_file_load_from_file (kf, state_path, G_KEY_FILE_NONE, &local))
    {
      if (g_error_matches (local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
        return g_steal_pointer (&kf);
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG, _("Cannot read installed-state file %s: %s"),
                   state_path, local->message);
      return NULL;
    }
  return g_steal_pointer (&kf);
}

/* A package name goes into a GKeyFile group name and a file name. */
/* Like load_state_strict (), but an unparseable file is a warning and "no state". */
static GKeyFile *
load_state_lenient (const char *state_path)
{
  g_autoptr(GError) error = NULL;
  GKeyFile *kf = load_state_strict (state_path, &error);

  if (kf == NULL)
    {
      g_warning ("%s", error->message);
      kf = g_key_file_new ();
    }
  return kf;
}

static gboolean
valid_package_name (const char *name)
{
  if (name[0] == '\0')
    return FALSE;
  for (const char *p = name; *p != '\0'; p++)
    if (!g_ascii_isalnum (*p) && *p != '.' && *p != '_' && *p != '-')
      return FALSE;
  return TRUE;
}

static char **
get_optional_list (GKeyFile *kf, const char *group, const char *key, const char *state_path, GError **error)
{
  char **list;

  if (!g_key_file_has_key (kf, group, key, NULL))
    return NULL;
  list = g_key_file_get_string_list (kf, group, key, NULL, error);
  if (list == NULL)
    g_prefix_error (error, _("%s: entry %s, key %s: "), state_path, group, key);
  return list;
}

static FdroidInstalled *
installed_from_state (GKeyFile *kf, const char *package, const char *state_path, GError **error)
{
  g_autoptr(FdroidInstalled) inst = g_new0 (FdroidInstalled, 1);
  g_autoptr(GError) local = NULL;

  inst->package = g_strdup (package);
  inst->repo = g_key_file_get_string (kf, package, "repo", NULL);
  if (inst->repo == NULL || inst->repo[0] == '\0' || g_str_equal (inst->repo, FDROID_REPO_LOCAL))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG, _("%s: entry %s, key repo: needs a repository name"),
                   state_path, package);
      return NULL;
    }
  inst->version_code = g_key_file_get_int64 (kf, package, "version-code", &local);
  if (local != NULL || inst->version_code <= 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG,
                   _("%s: entry %s, key version-code: needs a positive number"), state_path, package);
      return NULL;
    }
  if (g_key_file_has_key (kf, package, "version", NULL))
    inst->version = g_key_file_get_string (kf, package, "version", NULL);
  if (g_key_file_has_key (kf, package, "signer", NULL))
    inst->signer = g_key_file_get_string (kf, package, "signer", NULL);
  inst->permissions = get_optional_list (kf, package, "permissions", state_path, error);
  if (inst->permissions == NULL && g_key_file_has_key (kf, package, "permissions", NULL))
    return NULL;
  inst->anti_features = get_optional_list (kf, package, "anti-features", state_path, error);
  if (inst->anti_features == NULL && g_key_file_has_key (kf, package, "anti-features", NULL))
    return NULL;
  return g_steal_pointer (&inst);
}

static FdroidInstalled *
installed_by_hand (const char *package)
{
  FdroidInstalled *inst = g_new0 (FdroidInstalled, 1);

  inst->package = g_strdup (package);
  inst->repo = g_strdup (FDROID_REPO_LOCAL);
  return inst;
}

GHashTable *
fdroid_state_scan (const char *atl_data_base, const char *state_path, GError **error)
{
  g_autoptr(GHashTable) table = g_hash_table_new_full (g_str_hash, g_str_equal, NULL,
                                                       (GDestroyNotify) fdroid_installed_free);
  g_autoptr(GKeyFile) kf = load_state_lenient (state_path);
  g_autofree char *apk_dir = g_build_filename (atl_data_base, "_installed_apks_", NULL);
  g_autoptr(GDir) dir = NULL;
  g_autoptr(GError) local = NULL;
  const char *name;

  dir = g_dir_open (apk_dir, 0, &local);
  if (dir == NULL)
    {
      if (g_error_matches (local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
        return g_steal_pointer (&table);
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("Cannot read %s: %s"), apk_dir, local->message);
      return NULL;
    }

  while ((name = g_dir_read_name (dir)) != NULL)
    {
      g_autofree char *package = NULL;
      g_autofree char *apk_path = NULL;
      g_autoptr(FdroidInstalled) inst = NULL;
      g_autoptr(GError) entry_error = NULL;
      char *key;
      GStatBuf st;

      if (!g_str_has_suffix (name, ".apk"))
        continue;
      package = g_strndup (name, strlen (name) - strlen (".apk"));
      if (!valid_package_name (package))
        {
          g_debug ("Ignoring %s in %s: not a package name", name, apk_dir);
          continue;
        }
      apk_path = g_build_filename (apk_dir, name, NULL);
      /* g_open () on a FIFO blocks: look at the type before opening. */
      if (g_lstat (apk_path, &st) != 0 || !S_ISREG (st.st_mode))
        {
          g_debug ("Ignoring %s: not a regular file", apk_path);
          continue;
        }

      if (g_key_file_has_group (kf, package))
        {
          inst = installed_from_state (kf, package, state_path, &entry_error);
          if (inst == NULL)
            g_warning ("%s (treating %s as installed by hand)", entry_error->message, package);
        }
      if (inst == NULL)
        inst = installed_by_hand (package);
      key = inst->package;
      g_hash_table_replace (table, key, g_steal_pointer (&inst));
    }
  return g_steal_pointer (&table);
}

static gboolean
save_state (GKeyFile *kf, const char *state_path, GError **error)
{
  g_autofree char *dir = g_path_get_dirname (state_path);
  g_autofree char *data = g_key_file_to_data (kf, NULL, NULL);

  if (g_mkdir_with_parents (dir, 0700) != 0)
    {
      int saved = errno;

      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("Cannot create %s: %s"), dir, g_strerror (saved));
      return FALSE;
    }
  /* g_file_set_contents () writes a temporary file next to the target and renames it */
  if (!g_file_set_contents_full (state_path, data, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, error))
    {
      g_prefix_error (error, _("Cannot write %s: "), state_path);
      return FALSE;
    }
  return TRUE;
}

gboolean
fdroid_state_record (const char *state_path, const FdroidInstalled *entry, GError **error)
{
  g_autoptr(GMutexLocker) locker = g_mutex_locker_new (&state_lock);
  g_autoptr(GKeyFile) kf = load_state_strict (state_path, error);
  const char *package = entry->package;

  if (kf == NULL)
    return FALSE;
  if (!valid_package_name (package) || entry->repo == NULL || entry->repo[0] == '\0' ||
      g_str_equal (entry->repo, FDROID_REPO_LOCAL) || entry->version_code <= 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG,
                   _("Refusing to record %s: it needs a package name, a repository (not \"local\") and a version code"), package);
      return FALSE;
    }
  g_key_file_remove_group (kf, package, NULL);
  g_key_file_set_string (kf, package, "repo", entry->repo);
  g_key_file_set_int64 (kf, package, "version-code", entry->version_code);
  if (entry->version != NULL)
    g_key_file_set_string (kf, package, "version", entry->version);
  if (entry->signer != NULL)
    g_key_file_set_string (kf, package, "signer", entry->signer);
  if (entry->permissions != NULL)
    g_key_file_set_string_list (kf, package, "permissions", (const char *const *) entry->permissions,
                                g_strv_length (entry->permissions));
  if (entry->anti_features != NULL)
    g_key_file_set_string_list (kf, package, "anti-features", (const char *const *) entry->anti_features,
                                g_strv_length (entry->anti_features));
  return save_state (kf, state_path, error);
}

gboolean
fdroid_state_forget (const char *state_path, const char *package, GError **error)
{
  g_autoptr(GMutexLocker) locker = g_mutex_locker_new (&state_lock);
  g_autoptr(GKeyFile) kf = load_state_strict (state_path, error);

  if (kf == NULL)
    return FALSE;
  if (!g_key_file_has_group (kf, package))
    return TRUE;
  g_key_file_remove_group (kf, package, NULL);
  return save_state (kf, state_path, error);
}
