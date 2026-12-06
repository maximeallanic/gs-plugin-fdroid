#pragma once

/* Shared by test-repos-plugin.c and test-repos-app.c: repositories served from file
 * fixtures by a fetcher (https://<host>/repo/<file> is repo-v1/<file>), each test
 * in its own scratch directory with its own repos.conf and cache. Nothing real is
 * touched, nothing is written outside FDROID_TEST_TMP. */
#include <string.h>

#include "fdroid-refresh.h"
#include "gs-fdroid-repos-manage.h"
#include "state-env.h"

#define FIXTURE_URL "https://fixture.test/repo"
#define FIXTURE_LINK_PREFIX "fdroidrepos://fixture.test/repo?fingerprint="

static GPtrArray *requests;
static char *fixture_fpr;
static char *real_converter;

/* Any https://<host>/repo/<file> is served from repo-v1/<file>. */
static inline GBytes *
fixture_fetch (const char *url, GCancellable *cancellable G_GNUC_UNUSED, GError **error)
{
  const char *rel = strstr (url, "/repo/");
  g_autofree char *path = NULL;
  char *data = NULL;
  gsize len = 0;

  g_ptr_array_add (requests, g_strdup (url));
  if (rel == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to download %s: Not Found", url);
      return NULL;
    }
  path = g_build_filename (g_getenv ("FDROID_TEST_DATA"), "repo-v1", rel + strlen ("/repo/"), NULL);
  if (!g_file_get_contents (path, &data, &len, error))
    return NULL;
  return g_bytes_new_take (data, len);
}

typedef struct {
  char *dir;
  char *conf;
  char *cache;
  GsFdroidRepoStore store;
} Fixture;

static inline void
fixture_init (Fixture *f)
{
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_autofree char *tmpl = NULL;
  g_autoptr(GError) error = NULL;

  g_assert_nonnull (base);
  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  tmpl = g_build_filename (base, "reposplugin-XXXXXX", NULL);
  f->dir = g_strdup (g_mkdtemp (tmpl));
  g_assert_nonnull (f->dir);
  f->conf = g_build_filename (f->dir, "config", "repos.conf", NULL);
  f->cache = g_build_filename (f->dir, "cache", NULL);
  g_assert_cmpint (g_mkdir_with_parents (f->cache, 0700), ==, 0);
  g_ptr_array_set_size (requests, 0);
  f->store.repos = fdroid_repos_load (f->conf, &error);
  g_assert_no_error (error);
  f->store.repos_path = f->conf;
  f->store.cache_dir = f->cache;
  f->store.fetch = fixture_fetch;
}

/* Removes only what these tests create, by exact path. */
static inline void
remove_tree (const char *path)
{
  g_autoptr(GDir) dir = g_dir_open (path, 0, NULL);
  const char *name;

  while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
    {
      g_autofree char *child = g_build_filename (path, name, NULL);

      if (g_file_test (child, G_FILE_TEST_IS_DIR))
        remove_tree (child);
      else
        g_assert_cmpint (g_unlink (child), ==, 0);
    }
  g_assert_cmpint (g_rmdir (path), ==, 0);
}

static inline void
fixture_clear (Fixture *f)
{
  g_clear_pointer (&f->store.repos, g_ptr_array_unref);
  remove_tree (f->dir);
  g_free (f->dir);
  g_free (f->conf);
  g_free (f->cache);
}

static inline FdroidRepo *
fixture_repo (const char *name, const char *url)
{
  g_autoptr(GError) error = NULL;
  FdroidRepo *repo = fdroid_repo_new (name, url, fixture_fpr, &error);

  g_assert_no_error (error);
  g_assert_nonnull (repo);
  return repo;
}

static inline char *
conf_text (const Fixture *f)
{
  char *text = NULL;

  if (!g_file_get_contents (f->conf, &text, NULL, NULL))
    return NULL;
  return text;
}

static inline gboolean
cache_has (const Fixture *f, const char *url, const char *file)
{
  g_autofree char *dir = fdroid_repo_cache_path (f->cache, url);
  g_autofree char *path = g_build_filename (dir, file, NULL);

  return g_file_test (path, G_FILE_TEST_IS_REGULAR);
}


static inline void
repos_env_init (void)
{
  g_autofree char *fpr_path = g_build_filename (g_getenv ("FDROID_TEST_DATA"), "repo-fixture.fingerprint", NULL);
  g_autoptr(GError) error = NULL;

  requests = g_ptr_array_new_with_free_func (g_free);
  g_assert_true (g_file_get_contents (fpr_path, &fixture_fpr, NULL, &error));
  g_assert_no_error (error);
  g_strstrip (fixture_fpr);
  real_converter = g_strdup (g_getenv ("GS_FDROID_CONVERT"));
  g_assert_nonnull (real_converter);
}

static inline void
repos_env_clear (void)
{
  g_free (fixture_fpr);
  g_free (real_converter);
  g_ptr_array_unref (requests);
}
