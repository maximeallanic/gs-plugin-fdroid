/* Install, update, uninstall and launch against a fake ATL and file:// fixtures. */
#include <unistd.h>

#include "actions-env.h"

static guint progress_calls;

static void
count_progress (guint64 done G_GNUC_UNUSED, guint64 total G_GNUC_UNUSED, gpointer user_data G_GNUC_UNUSED)
{
  progress_calls++;
}

static void
test_install_records_state (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;
  g_autofree char *calls = NULL;
  g_autofree char *expected_apk = NULL;
  FdroidInstalled *inst;
  GStatBuf st;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  progress_calls = 0;
  g_assert_true (fdroid_install_apk (&env.ctx, &req, NULL, count_progress, NULL, NULL, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (progress_calls, >, 0);

  calls = atl_calls (&env);
  g_assert_nonnull (calls);
  expected_apk = g_build_filename (env.apk_dir, DIARY "-42.apk", NULL);
  g_assert_true (g_str_has_prefix (calls, "--install --non-interactive "));
  g_assert_nonnull (strstr (calls, expected_apk));
  /* no category known: no option at all, so no Categories= key in the launcher */
  g_assert_null (strstr (calls, "--categories"));
  g_assert_nonnull (strstr (calls, "LD=" ));
  g_assert_nonnull (strstr (calls, "/lib"));

  t = scan (&env);
  inst = g_hash_table_lookup (t, DIARY);
  g_assert_nonnull (inst);
  g_assert_cmpstr (inst->repo, ==, "F-Droid");
  g_assert_cmpint (inst->version_code, ==, 42);
  g_assert_cmpstr (inst->version, ==, "1.9");
  g_assert_cmpstr (inst->signer, ==, DIARY_SIGNER);
  g_assert_nonnull (inst->permissions);
  g_assert_cmpstr (inst->permissions[0], ==, PERM_NET);
  g_assert_nonnull (inst->anti_features);

  /* the cached APK is deleted, the cache is private */
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  g_assert_cmpint (g_stat (env.apk_dir, &st), ==, 0);
  g_assert_cmpint (st.st_mode & 0777, ==, 0700);
  env_clear (&env);
}

static void
test_install_hash_mismatch_leaves_nothing (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  req.apk_sha256 = "1111111111111111111111111111111111111111111111111111111111111111";
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST);
  g_assert_cmpuint (downloader_calls, ==, 1);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  env_clear (&env);
}

static void
test_signer_not_in_list_refused_even_when_hash_matches (void)
{
  Env env;
  FdroidInstallRequest req;
  const char *const others[] = { OTHER_SIGNER, NULL };
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  req.signers = others;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_SIGNER_MISMATCH);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  env_clear (&env);
}

static void
test_update_other_signer_refused (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;
  g_autofree char *calls = NULL;
  char *perms[] = { (char *) PERM_NET, NULL };
  FdroidInstalled *inst;

  env_init (&env, "ok");
  put_installed_apk (&env);
  record (&env, 41, OTHER_SIGNER, perms);
  t = scan (&env);
  inst = g_hash_table_lookup (t, DIARY);
  g_assert_nonnull (inst);

  req = diary_request (&env, 42);
  req.consent = TRUE;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, inst, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_SIGNER_MISMATCH);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  g_clear_pointer (&t, g_hash_table_unref);
  /* state untouched */
  t = scan (&env);
  inst = g_hash_table_lookup (t, DIARY);
  g_assert_cmpint (inst->version_code, ==, 41);
  g_assert_cmpstr (inst->signer, ==, OTHER_SIGNER);
  env_clear (&env);
}

static void
test_update_records_new_permissions (void)
{
  Env env;
  FdroidInstallRequest req;
  const char *const perms_new[] = { PERM_NET, PERM_CAMERA, NULL };
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;
  g_autofree char *calls = NULL;
  char *perms[] = { (char *) PERM_NET, NULL };
  FdroidInstalled *inst;

  env_init (&env, "ok");
  put_installed_apk (&env);
  record (&env, 41, DIARY_SIGNER, perms);
  t = scan (&env);
  inst = g_hash_table_lookup (t, DIARY);

  /* a new permission is never applied without the user's consent */
  req = diary_request (&env, 42);
  req.permissions = perms_new;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, inst, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_CONSENT_REQUIRED);
  g_clear_error (&error);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_cmpuint (cache_entries (&env), ==, 0);

  req.consent = TRUE;
  g_assert_true (fdroid_install_apk (&env.ctx, &req, inst, NULL, NULL, NULL, &error));
  g_assert_no_error (error);
  g_clear_pointer (&t, g_hash_table_unref);
  t = scan (&env);
  inst = g_hash_table_lookup (t, DIARY);
  g_assert_cmpint (inst->version_code, ==, 42);
  g_assert_cmpstr (inst->signer, ==, DIARY_SIGNER);
  {
    const char *want[] = { PERM_NET, PERM_CAMERA, NULL };

    g_assert_cmpstrv (inst->permissions, want);
  }
  env_clear (&env);
}

static void
test_uninstall_forgets_state (void)
{
  Env env;
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;
  g_autofree char *calls = NULL;
  char *perms[] = { (char *) PERM_NET, NULL };

  env_init (&env, "ok");
  put_installed_apk (&env);
  record (&env, 41, DIARY_SIGNER, perms);
  g_assert_true (fdroid_uninstall_package (&env.ctx, DIARY, "Diary", NULL, &error));
  g_assert_no_error (error);
  calls = atl_calls (&env);
  g_assert_true (g_str_has_prefix (calls, "--uninstall " DIARY));
  t = scan (&env);
  g_assert_cmpuint (g_hash_table_size (t), ==, 0);
  {
    g_autoptr(GKeyFile) kf = g_key_file_new ();

    g_assert_true (g_key_file_load_from_file (kf, env.state, G_KEY_FILE_NONE, &error));
    g_assert_false (g_key_file_has_group (kf, DIARY));
  }
  env_clear (&env);
}

static void
test_uninstall_hand_installed (void)
{
  Env env;
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;

  env_init (&env, "ok");
  put_installed_apk (&env);
  g_assert_true (fdroid_uninstall_package (&env.ctx, DIARY, "Diary", NULL, &error));
  g_assert_no_error (error);
  t = scan (&env);
  g_assert_cmpuint (g_hash_table_size (t), ==, 0);
  env_clear (&env);
}

static void
test_uninstall_error_keeps_state (void)
{
  Env env;
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;
  char *perms[] = { (char *) PERM_NET, NULL };

  env_init (&env, "fail");
  put_installed_apk (&env);
  record (&env, 41, DIARY_SIGNER, perms);
  g_assert_false (fdroid_uninstall_package (&env.ctx, DIARY, "Diary", NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_ATL);
  g_assert_nonnull (strstr (error->message, "Diary"));
  g_assert_nonnull (strstr (error->message, "portal refused"));
  t = scan (&env);
  g_assert_nonnull (g_hash_table_lookup (t, DIARY));
  g_assert_cmpstr (((FdroidInstalled *) g_hash_table_lookup (t, DIARY))->repo, ==, "F-Droid");
  env_clear (&env);
}

static void
test_uninstall_stale_state_forgotten (void)
{
  Env env;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;
  char *perms[] = { (char *) PERM_NET, NULL };
  g_autoptr(GKeyFile) kf = g_key_file_new ();

  /* state.conf has an entry but ATL has nothing: removed outside (e.g. a plain
   * `--uninstall`). Nothing to ask ATL; the stale entry goes. */
  env_init (&env, "ok");
  record (&env, 41, DIARY_SIGNER, perms);
  g_assert_true (fdroid_uninstall_package (&env.ctx, DIARY, "Diary", NULL, &error));
  g_assert_no_error (error);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_true (g_key_file_load_from_file (kf, env.state, G_KEY_FILE_NONE, &error));
  g_assert_false (g_key_file_has_group (kf, DIARY));
  env_clear (&env);
}

static void
test_atl_error_message_propagates (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;

  env_init (&env, "fail");
  req = diary_request (&env, 42);
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_ATL);
  /* the sentence names the app and the step, ATL's own detail is appended */
  g_assert_nonnull (strstr (error->message, "Diary"));
  g_assert_nonnull (strstr (error->message, "portal refused"));
  /* no state, and the cached APK is gone */
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  env_clear (&env);
}

static void
test_atl_exit_status_decides (void)
{
  Env env;
  g_autoptr(GError) error = NULL;
  g_autofree char *silent = NULL;

  /* a failing ATL that prints nothing is still a failure; an `error:` line on a
   * successful exit is not */
  env_init (&env, "ok");
  silent = g_build_filename (env.dir, "silent.sh", NULL);
  write_file (silent, "#!/bin/sh\nexit 3\n", 0700);
  g_free (env.atl->binary);
  env.atl->binary = g_steal_pointer (&silent);
  g_assert_false (fdroid_atl_install (env.atl, env.fixture, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_ATL);
  g_clear_error (&error);

  silent = g_build_filename (env.dir, "noisy.sh", NULL);
  write_file (silent, "#!/bin/sh\necho 'error: harmless' >&2\nexit 0\n", 0700);
  g_free (env.atl->binary);
  env.atl->binary = g_steal_pointer (&silent);
  g_assert_true (fdroid_atl_install (env.atl, env.fixture, NULL, NULL, &error));
  g_assert_no_error (error);
  env_clear (&env);
}

static gboolean
cancelling_downloader (const char *url G_GNUC_UNUSED, const char *dest, guint64 max_bytes G_GNUC_UNUSED,
                       FdroidProgressFunc progress G_GNUC_UNUSED,
                       gpointer progress_data G_GNUC_UNUSED,
                       GCancellable *cancellable, GError **error)
{
  /* leaves a partial file behind, as an interrupted transfer would */
  write_file (dest, "partial", 0600);
  g_cancellable_cancel (cancellable);
  return !g_cancellable_set_error_if_cancelled (cancellable, error);
}

static void
test_cancel_during_download_leaves_nothing (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autoptr(GCancellable) cancellable = g_cancellable_new ();
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  env.ctx.download = cancelling_downloader;
  req = diary_request (&env, 42);
  g_assert_false (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, cancellable, &error));
  g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_assert_cmpuint (cache_entries (&env), ==, 0);
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  env_clear (&env);
}

static void
test_invalid_package_refused (void)
{
  Env env;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  /* a name that looks like an option never reaches ATL */
  g_assert_false (fdroid_uninstall_package (&env.ctx, "--install", "Evil", NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY);
  g_clear_error (&error);
  g_assert_false (fdroid_uninstall_package (&env.ctx, "../../etc/passwd", "Evil", NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY);
  calls = atl_calls (&env);
  g_assert_null (calls);
  env_clear (&env);
}

static void
test_launch_missing_desktop_file (void)
{
  g_autoptr(GError) error = NULL;

  g_assert_false (fdroid_launch_package ("org.nonexistent.fdroid.test.app", "Nothing", &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_FAILED);
  g_assert_nonnull (strstr (error->message, "Nothing"));
}

static void
test_atl_conf_defaults_and_override (void)
{
  Env env;
  g_autoptr(GError) error = NULL;
  g_autofree char *missing = NULL;
  FdroidAtl *atl;

  env_init (&env, "ok");
  g_assert_true (g_str_has_suffix (env.atl->binary, "fake-atl.sh"));
  g_assert_true (g_str_has_suffix (env.atl->library_path, "/lib"));
  missing = g_build_filename (env.dir, "no-such.conf", NULL);
  atl = fdroid_atl_load (missing, &error);
  g_assert_no_error (error);
  g_assert_cmpstr (atl->binary, ==, "android-translation-layer");
  g_assert_null (atl->library_path);
  fdroid_atl_free (atl);
  write_file (env.conf, "[atl\nbroken", 0600);
  g_assert_null (fdroid_atl_load (env.conf, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG);
  env_clear (&env);
}

static void
test_install_passes_categories (void)
{
  static const char *const cats[] = { "Office", "Finance", "Utility", NULL };
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;
  g_autofree char *expected = NULL;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  req.categories = cats;
  g_assert_true (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_no_error (error);
  calls = atl_calls (&env);
  g_assert_nonnull (calls);
  /* one argv entry with '=', before the APK path */
  expected = g_strdup_printf ("--install --non-interactive --categories=Office;Finance;Utility; %s" G_DIR_SEPARATOR_S DIARY "-42.apk LD=",
                              env.apk_dir);
  g_assert_true (g_str_has_prefix (calls, expected));
  env_clear (&env);
}

static void
test_install_empty_categories_pass_no_option (void)
{
  static const char *const none[] = { NULL };
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  req = diary_request (&env, 42);
  req.categories = none;
  g_assert_true (fdroid_install_apk (&env.ctx, &req, NULL, NULL, NULL, NULL, &error));
  g_assert_no_error (error);
  calls = atl_calls (&env);
  g_assert_nonnull (calls);
  g_assert_null (strstr (calls, "--categories"));
  env_clear (&env);
}

static void
test_invalid_category_refused (void)
{
  static const char *const bad[][2] = { { "Game Utility", NULL }, { "Gam;e", NULL }, { "Gam_e", NULL }, { "", NULL },
                                        { "G\xc3\xa9", NULL }, { "Game\nExec=x", NULL } };
  Env env;
  g_autoptr(GError) error = NULL;
  g_autofree char *calls = NULL;

  env_init (&env, "ok");
  for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
      g_assert_false (fdroid_atl_install (env.atl, env.fixture, bad[i], NULL, &error));
      g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY);
      g_clear_error (&error);
    }
  calls = atl_calls (&env);
  g_assert_null (calls);
  env_clear (&env);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/actions/install-records-state", test_install_records_state);
  g_test_add_func ("/actions/install-passes-categories", test_install_passes_categories);
  g_test_add_func ("/actions/install-empty-categories", test_install_empty_categories_pass_no_option);
  g_test_add_func ("/actions/invalid-category-refused", test_invalid_category_refused);
  g_test_add_func ("/actions/install-hash-mismatch-leaves-nothing", test_install_hash_mismatch_leaves_nothing);
  g_test_add_func ("/actions/signer-not-in-list-refused", test_signer_not_in_list_refused_even_when_hash_matches);
  g_test_add_func ("/actions/update-other-signer-refused", test_update_other_signer_refused);
  g_test_add_func ("/actions/update-records-new-permissions", test_update_records_new_permissions);
  g_test_add_func ("/actions/uninstall-forgets-state", test_uninstall_forgets_state);
  g_test_add_func ("/actions/uninstall-hand-installed", test_uninstall_hand_installed);
  g_test_add_func ("/actions/uninstall-error-keeps-state", test_uninstall_error_keeps_state);
  g_test_add_func ("/actions/uninstall-stale-state", test_uninstall_stale_state_forgotten);
  g_test_add_func ("/actions/atl-error-message-propagates", test_atl_error_message_propagates);
  g_test_add_func ("/actions/atl-exit-status-decides", test_atl_exit_status_decides);
  g_test_add_func ("/actions/cancel-during-download", test_cancel_during_download_leaves_nothing);
  g_test_add_func ("/actions/invalid-package-refused", test_invalid_package_refused);
  g_test_add_func ("/actions/launch-missing-desktop-file", test_launch_missing_desktop_file);
  g_test_add_func ("/actions/atl-conf", test_atl_conf_defaults_and_override);
  return g_test_run ();
}
