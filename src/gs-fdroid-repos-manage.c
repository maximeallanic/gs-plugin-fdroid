#include "gs-fdroid-repos-manage.h"

#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <errno.h>

static void
set_plugin_error (GError **error, GsPluginError code, const char *prefix_format, const char *subject, const GError *cause)
{
  g_autofree char *prefix = g_strdup_printf (prefix_format, subject);

  if (g_error_matches (cause, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    g_set_error_literal (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_CANCELLED, cause->message);
  else
    g_set_error (error, GS_PLUGIN_ERROR, code, "%s: %s", prefix, cause->message);
}

/* Deletes the files of one cache directory (an exact path) and the directory. */
static gboolean
delete_cache_dir (const char *dir, GError **error)
{
  g_autoptr(GDir) d = g_dir_open (dir, 0, NULL);
  const char *name;

  if (d == NULL)
    return TRUE; /* nothing was ever downloaded */
  while ((name = g_dir_read_name (d)) != NULL)
    {
      g_autofree char *child = g_build_filename (dir, name, NULL);

      /* a cache directory holds plain files only */
      if (!g_file_test (child, G_FILE_TEST_IS_REGULAR) || g_unlink (child) != 0)
        {
          g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno), _("Cannot delete %s"), child);
          return FALSE;
        }
    }
  if (g_rmdir (dir) != 0)
    {
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno), _("Cannot delete %s: %s"), dir,
                   g_strerror (errno));
      return FALSE;
    }
  return TRUE;
}

/* Saves @new_repos, then makes store->repos what the file now says. */
static gboolean
commit (GsFdroidRepoStore *store, GPtrArray *new_repos, GError **error)
{
  g_autoptr(GError) cause = NULL;
  GPtrArray *loaded;

  if (!fdroid_repos_save (store->repos_path, new_repos, &cause))
    {
      set_plugin_error (error, GS_PLUGIN_ERROR_FAILED, _("Cannot save the list of repositories (%s)"),
                        store->repos_path, cause);
      return FALSE;
    }
  /* The file has changed: from here on the list changed, whatever follows. */
  store->changed = TRUE;
  loaded = fdroid_repos_load (store->repos_path, &cause);
  g_clear_pointer (&store->repos, g_ptr_array_unref);
  if (loaded == NULL)
    {
      /* keep the list in step with the file: it is what was just saved */
      store->repos = g_ptr_array_ref (new_repos);
      set_plugin_error (error, GS_PLUGIN_ERROR_FAILED, _("Cannot reload the list of repositories (%s)"),
                        store->repos_path, cause);
      return FALSE;
    }
  store->repos = loaded;
  return TRUE;
}

static gboolean
check_candidate (GsFdroidRepoStore *store, const FdroidRepo *repo, GError **error)
{
  g_autoptr(GError) cause = NULL;
  const FdroidRepo *clash;

  if (!fdroid_repo_name_is_valid (repo->name, &cause))
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED, _("Cannot add this repository: %s"),
                   cause->message);
      return FALSE;
    }
  clash = fdroid_repos_find_conflict (store->repos, repo);
  if (clash != NULL && g_str_equal (clash->name, repo->name))
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED,
                   _("Cannot add the repository %s: a repository with that name already exists (%s)"), repo->name,
                   clash->url);
      return FALSE;
    }
  if (clash != NULL)
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED,
                   _("Cannot add the repository %s: its address is already used by the repository %s"), repo->name,
                   clash->name);
      return FALSE;
    }
  return TRUE;
}

gboolean
gs_fdroid_repos_add (GsFdroidRepoStore *store, const FdroidRepo *repo, GCancellable *cancellable, GError **error)
{
  store->changed = FALSE;
  g_autoptr(FdroidRepo) work = NULL;
  g_autoptr(GPtrArray) new_repos = NULL;
  g_autoptr(GError) cause = NULL;
  g_autofree char *dir = fdroid_repo_cache_path (store->cache_dir, repo->url);
  gboolean had_cache = g_file_test (dir, G_FILE_TEST_EXISTS);
  gboolean ok = FALSE;

  if (!check_candidate (store, repo, error))
    return FALSE;
  work = fdroid_repo_copy (repo);
  work->enabled = TRUE;
  work->removable = TRUE;
  g_clear_pointer (&work->source_group, g_free);

  if (!fdroid_refresh_repo (work, store->cache_dir, store->fetch, cancellable, &cause))
    {
      if (g_error_matches (cause, FDROID_ERROR, FDROID_ERROR_NO_ENTRY))
        {
          g_autofree char *reason = g_strdup_printf (
            _("%s (Only index v2 is supported, published as entry.jar: a repository that only has the v1 index "
              "cannot be added.)"), cause->message);

          g_clear_error (&cause);
          cause = g_error_new_literal (FDROID_ERROR, FDROID_ERROR_NO_ENTRY, reason);
        }
      set_plugin_error (error, GS_PLUGIN_ERROR_FAILED, _("Cannot add the repository %s"), repo->name, cause);
    }
  else
    {
      new_repos = fdroid_repos_copy (store->repos);
      g_ptr_array_add (new_repos, g_steal_pointer (&work));
      ok = commit (store, new_repos, error);
    }
  if (!ok && !had_cache && !store->changed)
    {
      g_autoptr(GError) cleanup = NULL;

      /* the attempt must leave nothing behind */
      if (!delete_cache_dir (dir, &cleanup))
        g_warning ("Cannot clean up after the failed addition of %s: %s", repo->name, cleanup->message);
    }
  return ok;
}

static gboolean
find_index (GPtrArray *repos, const char *url, guint *index)
{
  for (guint i = 0; i < repos->len; i++)
    if (fdroid_repo_urls_equal (((FdroidRepo *) g_ptr_array_index (repos, i))->url, url))
      {
        *index = i;
        return TRUE;
      }
  return FALSE;
}

gboolean
gs_fdroid_repos_remove (GsFdroidRepoStore *store, const char *url, GError **error)
{
  store->changed = FALSE;
  g_autoptr(GPtrArray) new_repos = NULL;
  g_autoptr(GError) cause = NULL;
  g_autofree char *dir = NULL;
  g_autofree char *name = NULL;
  const FdroidRepo *repo;
  guint index;

  if (!find_index (store->repos, url, &index))
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED, _("The repository %s is not in the list"), url);
      return FALSE;
    }
  repo = g_ptr_array_index (store->repos, index);
  if (!repo->removable)
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_NOT_SUPPORTED,
                   _("The %s repository is built in and cannot be removed; it can be disabled instead"),
                   repo->name);
      return FALSE;
    }
  name = g_strdup (repo->name);
  dir = fdroid_repo_cache_path (store->cache_dir, repo->url);
  new_repos = fdroid_repos_copy (store->repos);
  g_ptr_array_remove_index (new_repos, index);
  if (!commit (store, new_repos, error))
    return FALSE;
  /* The list is already what the user asked for: say so if only the cache is left behind. */
  if (!delete_cache_dir (dir, &cause))
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED,
                   _("The repository %s was removed, but its downloaded catalogue could not be deleted: %s"), name,
                   cause->message);
      return FALSE;
    }
  return TRUE;
}

gboolean
gs_fdroid_repos_set_enabled (GsFdroidRepoStore *store, const char *url, gboolean enabled, GError **error)
{
  store->changed = FALSE;
  g_autoptr(GPtrArray) new_repos = NULL;
  guint index;

  if (!find_index (store->repos, url, &index))
    {
      g_set_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED, _("The repository %s is not in the list"), url);
      return FALSE;
    }
  new_repos = fdroid_repos_copy (store->repos);
  ((FdroidRepo *) g_ptr_array_index (new_repos, index))->enabled = enabled;
  return commit (store, new_repos, error);
}
