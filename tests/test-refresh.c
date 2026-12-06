#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <string.h>
#include <time.h>
#include <utime.h>
#include "fdroid-refresh.h"

#define FIXTURE_URL "https://fixture.test/repo"
#define OLD_TS "1794610109042"
#define NEW_TS "1794610109043"

/* The fetcher serves the fixture repositories from FDROID_TEST_DATA. Which
 * version is served, what is requested and what fails are test state. */
static const char *served = "repo-v1";
static const char *fail_on = NULL;     /* substring of a URL that fails */
static const char *corrupt_on = NULL;  /* substring of a URL whose bytes are altered */
static GPtrArray *requests;

static GBytes *
fixture_fetch (const char *url, GCancellable *cancellable G_GNUC_UNUSED, GError **error)
{
  g_assert_true (g_str_has_prefix (url, FIXTURE_URL "/"));
  const char *rel = url + strlen (FIXTURE_URL "/");
  g_ptr_array_add (requests, g_strdup (rel));
  if (fail_on != NULL && strstr (rel, fail_on) != NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "simulated failure for %s", rel);
      return NULL;
    }
  g_autofree char *path = g_build_filename (g_getenv ("FDROID_TEST_DATA"), served, rel, NULL);
  char *data = NULL;
  gsize len = 0;
  if (!g_file_get_contents (path, &data, &len, error))
    return NULL;
  if (corrupt_on != NULL && strstr (rel, corrupt_on) != NULL)
    data[len / 2] ^= 0x01;
  return g_bytes_new_take (data, len);
}

static gboolean
requested (const char *rel)
{
  for (guint i = 0; i < requests->len; i++)
    if (g_strcmp0 (g_ptr_array_index (requests, i), rel) == 0)
      return TRUE;
  return FALSE;
}

static void
reset (void)
{
  served = "repo-v1";
  fail_on = NULL;
  corrupt_on = NULL;
  g_ptr_array_set_size (requests, 0);
}

static char *
make_scratch_dir (void)
{
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_assert_nonnull (base);
  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  g_autofree char *tmpl = g_build_filename (base, "refresh-XXXXXX", NULL);
  char *dir = g_mkdtemp (tmpl);
  g_assert_nonnull (dir);
  return g_strdup (dir);
}

static FdroidRepo *
make_repo (void)
{
  g_autofree char *path = g_build_filename (g_getenv ("FDROID_TEST_DATA"), "repo-fixture.fingerprint", NULL);
  g_autofree char *fpr = NULL;
  g_autoptr(GError) error = NULL;
  g_assert_true (g_file_get_contents (path, &fpr, NULL, &error));
  g_assert_no_error (error);
  FdroidRepo *repo = g_new0 (FdroidRepo, 1);
  repo->name = g_strdup ("Fixture");
  repo->url = g_strdup (FIXTURE_URL);
  repo->fingerprint = g_strstrip (g_steal_pointer (&fpr));
  repo->enabled = TRUE;
  return repo;
}

static char *
repo_file (const char *cache_dir, const char *name)
{
  g_autofree char *dir = fdroid_repo_cache_path (cache_dir, FIXTURE_URL);
  return g_build_filename (dir, name, NULL);
}

static char *
read_file (const char *path)
{
  char *data = NULL;
  g_autoptr(GError) error = NULL;
  g_assert_true (g_file_get_contents (path, &data, NULL, &error));
  g_assert_no_error (error);
  return data;
}

static char *
read_catalogue (const char *cache_dir)
{
  g_autofree char *path = repo_file (cache_dir, "catalogue.xml.gz");
  g_autoptr(GError) error = NULL;
  g_autoptr(GFile) file = g_file_new_for_path (path);
  g_autoptr(GFileInputStream) in = g_file_read (file, NULL, &error);
  g_assert_no_error (error);
  g_autoptr(GZlibDecompressor) gz = g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_GZIP);
  g_autoptr(GInputStream) plain = g_converter_input_stream_new (G_INPUT_STREAM (in), G_CONVERTER (gz));
  g_autoptr(GString) text = g_string_new (NULL);
  char buf[4096];
  gssize n;
  while ((n = g_input_stream_read (plain, buf, sizeof buf, NULL, &error)) > 0)
    g_string_append_len (text, buf, n);
  g_assert_no_error (error);
  return g_string_free (g_steal_pointer (&text), FALSE);
}

static guint
count (const char *haystack, const char *needle)
{
  guint n = 0;
  for (const char *p = haystack; (p = strstr (p, needle)) != NULL; p += strlen (needle))
    n++;
  return n;
}

static void
test_refresh_full (void)
{
  g_autofree char *cache = make_scratch_dir ();
  g_autoptr(FdroidRepo) repo = make_repo ();
  g_autoptr(GError) error = NULL;
  gboolean changed = FALSE;

  reset ();
  g_assert_true (fdroid_refresh_repo_changed (repo, cache, fixture_fetch, NULL, &changed, &error));
  g_assert_no_error (error);
  g_assert_true (changed);

  g_autofree char *xml = read_catalogue (cache);
  /* 5 packages in the fixture, one arm-only: 4 runnable components */
  g_assert_cmpuint (count (xml, "<component "), ==, 4);
  g_assert_nonnull (strstr (xml, "<id>net.satka.bleManager</id>"));
  g_assert_null (strstr (xml, "<id>nodomain.hoopdraw</id>"));
  g_assert_nonnull (strstr (xml, "origin=\"Fixture\""));

  g_autofree char *ts = repo_file (cache, "entry.timestamp");
  g_autofree char *ts_text = read_file (ts);
  g_assert_cmpstr (g_strstrip (ts_text), ==, OLD_TS);
  g_autofree char *idx = repo_file (cache, "index-v2.json");
  g_assert_true (g_file_test (idx, G_FILE_TEST_IS_REGULAR));
  g_assert_true (requested ("entry.jar"));
  g_assert_true (requested ("index-v2.json"));

  /* same timestamp: nothing but entry.jar is fetched */
  g_ptr_array_set_size (requests, 0);
  g_assert_true (fdroid_refresh_repo_changed (repo, cache, fixture_fetch, NULL, &changed, &error));
  g_assert_no_error (error);
  g_assert_false (changed);
  g_assert_cmpuint (requests->len, ==, 1);
  g_assert_true (requested ("entry.jar"));
}

static void
test_refresh_diff (void)
{
  g_autofree char *cache = make_scratch_dir ();
  g_autoptr(FdroidRepo) repo = make_repo ();
  g_autoptr(GError) error = NULL;
  gboolean changed = FALSE;

  reset ();
  g_assert_true (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_no_error (error);
  g_autofree char *before = read_catalogue (cache);
  g_assert_null (strstr (before, ">20</value>"));

  served = "repo-v2";
  g_ptr_array_set_size (requests, 0);
  g_assert_true (fdroid_refresh_repo_changed (repo, cache, fixture_fetch, NULL, &changed, &error));
  g_assert_no_error (error);
  g_assert_true (changed);
  g_assert_true (requested ("entry.jar"));
  g_assert_true (requested ("diff/" OLD_TS ".json"));
  g_assert_false (requested ("index-v2.json"));
  g_assert_cmpuint (requests->len, ==, 2);

  g_autofree char *after = read_catalogue (cache);
  g_assert_cmpuint (count (after, "<component "), ==, 4);
  g_assert_nonnull (strstr (after, "\"fdroid::version-code\">20</value>"));
  g_autofree char *ts = repo_file (cache, "entry.timestamp");
  g_autofree char *ts_text = read_file (ts);
  g_assert_cmpstr (g_strstrip (ts_text), ==, NEW_TS);
}

static void
test_refresh_keeps_old_cache_on_failure (void)
{
  g_autofree char *cache = make_scratch_dir ();
  g_autoptr(FdroidRepo) repo = make_repo ();
  g_autoptr(GError) error = NULL;
  g_autofree char *cat = NULL, *idx = NULL, *ts = NULL;

  /* nothing cached yet and the index cannot be fetched: nothing is created */
  reset ();
  fail_on = "index-v2.json";
  g_assert_false (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_nonnull (error);
  g_clear_error (&error);
  cat = repo_file (cache, "catalogue.xml.gz");
  ts = repo_file (cache, "entry.timestamp");
  g_assert_false (g_file_test (cat, G_FILE_TEST_EXISTS));
  g_assert_false (g_file_test (ts, G_FILE_TEST_EXISTS));

  /* a good cache, then a newer repository whose diff cannot be fetched */
  reset ();
  g_assert_true (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_no_error (error);
  idx = repo_file (cache, "index-v2.json");
  g_autofree char *cat_before = read_file (cat);
  g_autofree char *idx_before = read_file (idx);
  g_autofree char *ts_before = read_file (ts);

  served = "repo-v2";
  fail_on = "diff/";
  g_assert_false (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_nonnull (error);
  g_clear_error (&error);

  /* a diff whose bytes do not match the signed entry.json */
  fail_on = NULL;
  corrupt_on = "diff/";
  g_assert_false (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST);
  g_clear_error (&error);

  g_autofree char *cat_after = read_file (cat);
  g_autofree char *idx_after = read_file (idx);
  g_autofree char *ts_after = read_file (ts);
  g_assert_cmpstr (cat_after, ==, cat_before);
  g_assert_cmpstr (idx_after, ==, idx_before);
  g_assert_cmpstr (ts_after, ==, ts_before);

  /* a tampered entry.jar is rejected before anything else is fetched */
  corrupt_on = "entry.jar";
  g_ptr_array_set_size (requests, 0);
  g_assert_false (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_nonnull (error);
  g_clear_error (&error);
  g_assert_cmpuint (requests->len, ==, 1);
}

static void
test_refresh_refuses_rollback (void)
{
  g_autofree char *cache = make_scratch_dir ();
  g_autoptr(FdroidRepo) repo = make_repo ();
  g_autoptr(GError) error = NULL;
  g_autofree char *cat = NULL, *idx = NULL, *ts = NULL;

  reset ();
  served = "repo-v1";
  g_assert_true (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  served = "repo-v2";
  g_assert_true (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_no_error (error);
  cat = repo_file (cache, "catalogue.xml.gz");
  idx = repo_file (cache, "index-v2.json");
  ts = repo_file (cache, "entry.timestamp");
  g_autofree char *cat_before = read_file (cat);
  g_autofree char *idx_before = read_file (idx);
  g_autofree char *ts_before = read_file (ts);

  /* a mirror replays the older, still validly signed, entry.jar and index */
  served = "repo-v1";
  g_ptr_array_set_size (requests, 0);
  g_assert_false (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_ROLLBACK);
  g_assert_cmpuint (requests->len, ==, 1);

  g_autofree char *cat_after = read_file (cat);
  g_autofree char *idx_after = read_file (idx);
  g_autofree char *ts_after = read_file (ts);
  g_assert_cmpstr (cat_after, ==, cat_before);
  g_assert_cmpstr (idx_after, ==, idx_before);
  g_assert_cmpstr (ts_after, ==, ts_before);
}

static void
test_refresh_corrupt_timestamp (void)
{
  const char *bad[] = { "", "garbage", "-5", "12abc", "99999999999999999999999" };

  for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
      g_autofree char *cache = make_scratch_dir ();
      g_autoptr(FdroidRepo) repo = make_repo ();
      g_autoptr(GError) error = NULL;

      reset ();
      g_assert_true (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
      g_autofree char *ts = repo_file (cache, "entry.timestamp");
      g_assert_true (g_file_set_contents (ts, bad[i], -1, &error));
      g_assert_false (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
      g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG);
      g_autofree char *after = read_file (ts);
      g_assert_cmpstr (after, ==, bad[i]);
    }
}

static void
test_cache_age_decision (void)
{
  /* 0 forces a refresh, whatever the age */
  g_assert_false (fdroid_cache_age_is_fresh (1000, 1000, 0));
  g_assert_false (fdroid_cache_age_is_fresh (999, 1000, 0));
  /* younger than the limit: fresh; at or past it: stale */
  g_assert_true (fdroid_cache_age_is_fresh (1000, 1000, 60));
  g_assert_true (fdroid_cache_age_is_fresh (941, 1000, 60));
  g_assert_false (fdroid_cache_age_is_fresh (940, 1000, 60));
  g_assert_false (fdroid_cache_age_is_fresh (0, 1000, 60));
  /* a timestamp from the future proves nothing */
  g_assert_false (fdroid_cache_age_is_fresh (2000, 1000, 60));
}

static void
test_cache_age_of_files (void)
{
  g_autofree char *cache = make_scratch_dir ();
  g_autoptr(FdroidRepo) repo = make_repo ();
  g_autoptr(GError) error = NULL;

  reset ();
  /* nothing cached: never fresh */
  g_assert_false (fdroid_repo_cache_is_fresh (repo, cache, 3600));
  g_assert_true (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_true (fdroid_repo_cache_is_fresh (repo, cache, 3600));
  g_assert_false (fdroid_repo_cache_is_fresh (repo, cache, 0));

  /* an entry.timestamp last confirmed two hours ago */
  g_autofree char *ts = repo_file (cache, "entry.timestamp");
  struct utimbuf old = { 0, 0 };
  old.actime = old.modtime = time (NULL) - 7200;
  g_assert_cmpint (utime (ts, &old), ==, 0);
  g_assert_false (fdroid_repo_cache_is_fresh (repo, cache, 3600));
  g_assert_true (fdroid_repo_cache_is_fresh (repo, cache, 86400));

  /* confirming an unchanged repository records the check */
  g_ptr_array_set_size (requests, 0);
  g_assert_true (fdroid_refresh_repo (repo, cache, fixture_fetch, NULL, &error));
  g_assert_true (fdroid_repo_cache_is_fresh (repo, cache, 3600));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  requests = g_ptr_array_new_with_free_func (g_free);
  g_test_add_func ("/refresh/full", test_refresh_full);
  g_test_add_func ("/refresh/diff", test_refresh_diff);
  g_test_add_func ("/refresh/keeps_old_cache_on_failure", test_refresh_keeps_old_cache_on_failure);
  g_test_add_func ("/refresh/refuses_rollback", test_refresh_refuses_rollback);
  g_test_add_func ("/refresh/corrupt_timestamp", test_refresh_corrupt_timestamp);
  g_test_add_func ("/refresh/cache_age_decision", test_cache_age_decision);
  g_test_add_func ("/refresh/cache_age_of_files", test_cache_age_of_files);
  return g_test_run ();
}
