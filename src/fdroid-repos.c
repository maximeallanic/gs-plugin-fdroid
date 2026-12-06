#include "fdroid-repos.h"

#include <gio/gio.h>
#include <glib/gi18n-lib.h>
#include <errno.h>
#include <string.h>

void
fdroid_repo_free (FdroidRepo *repo)
{
  if (repo == NULL)
    return;
  g_free (repo->name);
  g_free (repo->url);
  g_free (repo->fingerprint);
  g_free (repo->source_group);
  g_free (repo);
}

static FdroidRepo *
default_repo (void)
{
  FdroidRepo *r = g_new0 (FdroidRepo, 1);
  r->name = g_strdup (FDROID_DEFAULT_REPO_NAME);
  r->url = g_strdup (FDROID_DEFAULT_REPO_URL);
  r->fingerprint = g_strdup (FDROID_DEFAULT_REPO_FINGERPRINT);
  r->enabled = TRUE;
  r->removable = FALSE;
  return r;
}

static GPtrArray *
new_repo_array (void)
{
  return g_ptr_array_new_with_free_func ((GDestroyNotify) fdroid_repo_free);
}

static gboolean
is_default_url (const char *url)
{
  return fdroid_repo_urls_equal (url, FDROID_DEFAULT_REPO_URL);
}

static void
warn_ignored (const char *group, const char *path, const char *reason)
{
  g_warning (_("Ignoring repository [%s] in %s: %s"), group, path, reason);
}

/* The repository that group @g describes, or NULL (with a warning when @warn)
 * when the group is not a valid repository by itself. */
static FdroidRepo *
repo_from_group (GKeyFile *kf, const char *g, const char *path, gboolean warn)
{
  g_autofree char *url = g_key_file_get_string (kf, g, "url", NULL);
  g_autofree char *fpr = g_key_file_get_string (kf, g, "fingerprint", NULL);
  g_autofree char *name = g_key_file_get_string (kf, g, "name", NULL);
  g_autoptr(GError) local = NULL;
  g_autoptr(FdroidRepo) r = NULL;

  /* One bad group never removes the user's other repositories (nor F-Droid):
   * it is skipped with a warning. */
  if (url == NULL || !g_str_has_prefix (url, "https://") || !fdroid_fingerprint_is_valid (fpr))
    {
      if (warn)
        warn_ignored (g, path, _("it needs an https url and a 64-digit hex fingerprint"));
      return NULL;
    }
  r = g_new0 (FdroidRepo, 1);
  r->url = g_steal_pointer (&url);
  r->fingerprint = g_ascii_strup (fpr, -1);
  r->name = name != NULL ? g_steal_pointer (&name) : g_strdup (g);
  r->source_group = g_strdup (g);
  r->enabled = g_key_file_get_boolean (kf, g, "enabled", &local) || local != NULL;
  g_clear_error (&local);
  r->removable = !is_default_url (r->url);

  if (!r->removable)
    {
      /* The default repository keeps its pinned name and fingerprint; only "enabled" is user choice. */
      g_free (r->fingerprint);
      r->fingerprint = g_strdup (FDROID_DEFAULT_REPO_FINGERPRINT);
      g_free (r->name);
      r->name = g_strdup (FDROID_DEFAULT_REPO_NAME);
      g_free (r->url);
      r->url = g_strdup (FDROID_DEFAULT_REPO_URL);
    }
  else if (!fdroid_repo_name_is_valid (r->name, &local))
    {
      if (warn)
        warn_ignored (g, path, local->message);
      return NULL;
    }
  return g_steal_pointer (&r);
}

/* The repositories of @kf that are accepted, F-Droid first, then the others in
 * file order; a group whose name or url an earlier one already holds is
 * skipped. A pure function of the file: load and save agree on what a group is. */
static GPtrArray *
accepted_repos (GKeyFile *kf, const char *path, gboolean warn)
{
  g_autoptr(GPtrArray) accepted = new_repo_array ();
  g_autoptr(GPtrArray) candidates = new_repo_array ();
  g_auto(GStrv) groups = g_key_file_get_groups (kf, NULL);
  g_autoptr(FdroidRepo) def = NULL;

  for (gsize i = 0; groups[i] != NULL; i++)
    {
      FdroidRepo *r = repo_from_group (kf, groups[i], path, warn);

      if (r == NULL)
        continue;
      if (!r->removable && def == NULL)
        def = r;
      else
        g_ptr_array_add (candidates, r);
    }
  g_ptr_array_add (accepted, def != NULL ? g_steal_pointer (&def) : default_repo ());

  for (guint i = 0; i < candidates->len; i++)
    {
      FdroidRepo *r = g_ptr_array_index (candidates, i);
      const FdroidRepo *clash = fdroid_repos_find_conflict (accepted, r);

      if (clash != NULL)
        {
          g_autofree char *reason = g_strdup_printf (_("%s is already taken by the repository %s"),
                                                     g_str_equal (clash->name, r->name) ? r->name : r->url,
                                                     clash->name);

          if (warn)
            warn_ignored (r->source_group, path, reason);
          continue;
        }
      g_ptr_array_add (accepted, fdroid_repo_copy (r));
    }
  return g_steal_pointer (&accepted);
}

static GKeyFile *
open_conf (const char *path, gboolean *exists, GError **error)
{
  g_autoptr(GKeyFile) kf = g_key_file_new ();
  g_autoptr(GError) local = NULL;

  *exists = TRUE;
  if (!g_key_file_load_from_file (kf, path, G_KEY_FILE_KEEP_COMMENTS, &local))
    {
      if (g_error_matches (local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
        *exists = FALSE;
      else
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG,
                       _("Cannot read repositories file %s: %s"), path, local->message);
          return NULL;
        }
    }
  return g_steal_pointer (&kf);
}

GPtrArray *
fdroid_repos_load (const char *path, GError **error)
{
  g_autoptr(GKeyFile) kf = NULL;
  gboolean exists;

  kf = open_conf (path, &exists, error);
  if (kf == NULL)
    return NULL;
  return accepted_repos (kf, path, TRUE);
}

static gboolean
repos_claim_group (GPtrArray *repos, const char *group)
{
  for (guint i = 0; i < repos->len; i++)
    if (g_strcmp0 (((FdroidRepo *) g_ptr_array_index (repos, i))->source_group, group) == 0)
      return TRUE;
  return FALSE;
}

static char *
free_group_name (GKeyFile *kf)
{
  for (guint n = 0;; n++)
    {
      char *group = g_strdup_printf ("repo%u", n);

      if (!g_key_file_has_group (kf, group))
        return group;
      g_free (group);
    }
}

gboolean
fdroid_repos_save (const char *path, GPtrArray *repos, GError **error)
{
  g_autoptr(GKeyFile) kf = NULL;
  g_autoptr(GPtrArray) before = NULL;
  g_autofree char *dir = g_path_get_dirname (path);
  gboolean exists;

  kf = open_conf (path, &exists, error);
  if (kf == NULL)
    return FALSE;

  /* A group that was a repository and no longer is one is a removed repository;
   * every other group (skipped by load, or not a repository) stays untouched. */
  before = accepted_repos (kf, path, FALSE);
  for (guint i = 0; i < before->len; i++)
    {
      const FdroidRepo *old = g_ptr_array_index (before, i);

      if (old->source_group != NULL && !repos_claim_group (repos, old->source_group) &&
          !g_key_file_remove_group (kf, old->source_group, error))
        return FALSE;
    }

  for (guint i = 0; i < repos->len; i++)
    {
      FdroidRepo *r = g_ptr_array_index (repos, i);

      if (r->source_group == NULL)
        r->source_group = free_group_name (kf);
      g_key_file_set_string (kf, r->source_group, "name", r->name);
      g_key_file_set_string (kf, r->source_group, "url", r->url);
      g_key_file_set_string (kf, r->source_group, "fingerprint", r->fingerprint);
      g_key_file_set_boolean (kf, r->source_group, "enabled", r->enabled);
    }

  if (g_mkdir_with_parents (dir, 0700) != 0)
    {
      int e = errno;
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (e),
                   _("Cannot create %s: %s"), dir, g_strerror (e));
      return FALSE;
    }
  return g_key_file_save_to_file (kf, path, error);
}

FdroidRepo *
fdroid_repo_from_link (const char *link, GError **error)
{
  g_autoptr(GUri) uri = g_uri_parse (link, G_URI_FLAGS_PARSE_RELAXED, error);
  if (uri == NULL)
    return NULL;

  const char *scheme = g_uri_get_scheme (uri);
  if (g_strcmp0 (scheme, "fdroidrepos") != 0 && g_strcmp0 (scheme, "https") != 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK,
                   _("Repository links must use https (fdroidrepos:// or https://), not %s://"),
                   scheme ? scheme : "");
      return NULL;
    }
  const char *host = g_uri_get_host (uri);
  if (host == NULL || *host == '\0')
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK,
                           _("Repository link has no host"));
      return NULL;
    }

  g_autofree char *fpr = NULL;
  g_autoptr(GError) name_error = NULL;
  const char *query = g_uri_get_query (uri);
  if (query != NULL)
    {
      g_autoptr(GHashTable) params = g_uri_parse_params (query, -1, "&", G_URI_PARAMS_NONE, NULL);
      if (params != NULL)
        {
          const char *v = g_hash_table_lookup (params, "fingerprint");
          if (v == NULL)
            v = g_hash_table_lookup (params, "FINGERPRINT");
          if (v != NULL)
            fpr = g_strdup (v);
        }
    }
  if (fpr == NULL)
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK,
                           _("Repository link has no fingerprint parameter"));
      return NULL;
    }
  if (!fdroid_fingerprint_is_valid (fpr))
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK,
                           _("Repository fingerprint must be 64 hexadecimal digits"));
      return NULL;
    }

  g_autoptr(GUri) clean = g_uri_build (G_URI_FLAGS_ENCODED | G_URI_FLAGS_SCHEME_NORMALIZE,
                                       "https", NULL, host, g_uri_get_port (uri),
                                       g_uri_get_path (uri), NULL, NULL);
  g_autofree char *url = g_uri_to_string (clean);
  gsize len = strlen (url);
  while (len > 0 && url[len - 1] == '/')
    url[--len] = '\0';

  if (!fdroid_repo_name_is_valid (host, &name_error))
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK, name_error->message);
      return NULL;
    }
  return fdroid_repo_new (host, url, fpr, error);
}
