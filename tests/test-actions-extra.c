/* Size limits, the download and apply phases, names and the cache directory,
 * and the serialised state. Same fake ATL as test-actions.c. */
#include <unistd.h>

#include "actions-env.h"

/* ---- size cap -------------------------------------------------------------- */

static void
test_oversized_download_refused (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  /* the server sends more than the signed index says */
  req = diary_request (&env, 42);
  req.apk_size = env.size - 1;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE);
  g_assert_cmpuint (last_max_bytes, ==, env.size - 1);
  g_clear_error (&error);
  /* and less than it says: also refused */
  req.apk_size = env.size + 1;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  env_clear (&env);
}

static void
test_size_ceiling (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;

  env_init (&env, "ok");
  /* no size in the catalogue: the hard ceiling applies */
  req = diary_request (&env, 42);
  req.apk_size = 0;
  g_assert_true (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (last_max_bytes, ==, FDROID_APK_MAX_BYTES);
  /* a size above the ceiling is not believed, and nothing is downloaded */
  downloader_calls = 0;
  req.apk_size = FDROID_APK_MAX_BYTES + 1;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE);
  g_assert_cmpint (downloader_calls, ==, 0);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  env_clear (&env);
}

/* ---- NO_DOWNLOAD / NO_APPLY ------------------------------------------------- */

static void
test_phase_download_then_apply (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  req.phase = FDROID_PHASE_DOWNLOAD;
  g_assert_true (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_no_error (error);
  /* verified and kept, nothing installed or recorded */
  g_assert_cmpuint (cache_entries (&env), ==, 1);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  g_assert_cmpint (downloader_calls, ==, 1);
  /* already downloaded: a no-op */
  g_assert_true (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_cmpint (downloader_calls, ==, 1);
  g_assert_cmpuint (cache_entries (&env), ==, 1);

  req.phase = FDROID_PHASE_APPLY;
  g_assert_true (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_no_error (error);
  g_assert_cmpint (downloader_calls, ==, 1);
  calls = atl_calls (&env);
  g_assert_nonnull (calls);
  t = scan (&env);
  g_assert_cmpint (((FdroidInstalled *) g_hash_table_lookup (t, DIARY))->version_code, ==, 42);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  env_clear (&env);
}

static void
test_phase_apply_without_download_fails (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  req.phase = FDROID_PHASE_APPLY;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_FAILED);
  g_assert_cmpint (downloader_calls, ==, 0);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  env_clear (&env);
}

static void
test_phase_apply_rechecks_hash (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;
  g_autofree char *cached = NULL;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  req.phase = FDROID_PHASE_DOWNLOAD;
  g_assert_true (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  /* the cached file is swapped between the two phases */
  cached = g_build_filename (env.apk_dir, DIARY "-42.apk", NULL);
  write_file (cached, "not the APK", 0600);
  req.phase = FDROID_PHASE_APPLY;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  env_clear (&env);
}

static void
test_phase_download_bad_hash_keeps_nothing (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  req.phase = FDROID_PHASE_DOWNLOAD;
  req.apk_sha256 = "1111111111111111111111111111111111111111111111111111111111111111";
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  env_clear (&env);
}

/* ---- names and the cache directory -------------------------------------- */

static void
test_install_invalid_names_refused (void)
{
  const char *names[] = { "../x", "-x", "x", NULL };
  Env env;

  env_init (&env, "ok");
  for (guint i = 0; names[i] != NULL; i++)
    {
      FdroidInstallRequest req = diary_request (&env, 42);
      g_autoptr(GError) error = NULL;
      g_autofree char *calls = NULL;

      req.package = names[i];
      g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
      g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY);
      calls = atl_calls (&env);
      g_assert_null (calls);
    }
  g_assert_cmpint (downloader_calls, ==, 0);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  env_clear (&env);
}

static void
test_symlinked_cache_dir_refused (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autofree char *target = NULL;
  g_autofree char *parent = NULL;
  GStatBuf st;

  env_init (&env, "ok");
  target = g_build_filename (env.dir, "elsewhere", NULL);
  g_assert_cmpint (g_mkdir (target, 0755), ==, 0);
  g_assert_cmpint (g_chmod (target, 0755), ==, 0);
  parent = g_path_get_dirname (env.apk_dir);
  g_assert_cmpint (g_mkdir_with_parents (parent, 0700), ==, 0);
  g_assert_cmpint (symlink (target, env.apk_dir), ==, 0);
  req = diary_request (&env, 42);
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_FAILED);
  /* the target of the link was not touched */
  g_assert_cmpint (g_stat (target, &st), ==, 0);
  g_assert_cmpint (st.st_mode & 0777, ==, 0755);
  g_assert_cmpint (downloader_calls, ==, 0);
  env_clear (&env);
}

static gpointer
record_thread (gpointer data)
{
  g_autofree char *package = g_strdup_printf ("org.example.p%u", GPOINTER_TO_UINT (g_object_get_data (data, "n")));
  FdroidInstalled e = { .package = package, .repo = (char *) "F-Droid", .version_code = 1 };
  const char *state = g_object_get_data (data, "state");
  g_autoptr(GError) error = NULL;

  g_assert_true (fdroid_state_record (state, &e, &error));
  g_assert_no_error (error);
  return NULL;
}

/* Every read-modify-write of state.conf is serialised: no record is lost. */
static void
test_concurrent_records_all_survive (void)
{
  enum { N = 24 };
  Env env;
  GThread *threads[N];
  GObject *holder[N];
  g_autoptr(GKeyFile) kf = g_key_file_new ();
  g_auto(GStrv) groups = NULL;
  g_autoptr(GError) error = NULL;

  env_init (&env, "ok");
  for (guint i = 0; i < N; i++)
    {
      holder[i] = g_object_new (G_TYPE_OBJECT, NULL);
      g_object_set_data (holder[i], "n", GUINT_TO_POINTER (i));
      g_object_set_data (holder[i], "state", env.state);
    }
  for (guint i = 0; i < N; i++)
    threads[i] = g_thread_new ("record", record_thread, holder[i]);
  for (guint i = 0; i < N; i++)
    g_thread_join (threads[i]);
  g_assert_true (g_key_file_load_from_file (kf, env.state, G_KEY_FILE_NONE, &error));
  g_assert_no_error (error);
  groups = g_key_file_get_groups (kf, NULL);
  g_assert_cmpuint (g_strv_length (groups), ==, N);
  for (guint i = 0; i < N; i++)
    g_object_unref (holder[i]);
  env_clear (&env);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/actions/oversized-download", test_oversized_download_refused);
  g_test_add_func ("/actions/size-ceiling", test_size_ceiling);
  g_test_add_func ("/actions/phase-download-then-apply", test_phase_download_then_apply);
  g_test_add_func ("/actions/phase-apply-without-download", test_phase_apply_without_download_fails);
  g_test_add_func ("/actions/phase-apply-rechecks-hash", test_phase_apply_rechecks_hash);
  g_test_add_func ("/actions/phase-download-bad-hash", test_phase_download_bad_hash_keeps_nothing);
  g_test_add_func ("/actions/install-invalid-names", test_install_invalid_names_refused);
  g_test_add_func ("/actions/symlinked-cache-dir", test_symlinked_cache_dir_refused);
  g_test_add_func ("/actions/concurrent-records", test_concurrent_records_all_survive);
  return g_test_run ();
}
