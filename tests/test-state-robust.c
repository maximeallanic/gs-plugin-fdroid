/* A bad or unreadable state.conf never takes the store down, and is never overwritten. */
#include "state-env.h"

static void
write_state (Env *env, const char *text)
{
  g_autofree char *state_dir = g_path_get_dirname (env->state);
  g_autoptr(GError) error = NULL;

  g_assert_cmpint (g_mkdir_with_parents (state_dir, 0700), ==, 0);
  g_assert_true (g_file_set_contents (env->state, text, -1, &error));
  g_assert_no_error (error);
}

static void
test_scan_bad_entry_is_skipped (void)
{
  Env env;
  g_autoptr(GHashTable) t = NULL;
  FdroidInstalled *inst;

  env_init (&env);
  install_fixture_apk (&env, "org.bad");
  install_fixture_apk (&env, "org.good");
  write_state (&env, "[org.bad]\nrepo=A\nversion-code=not-a-number\n\n"
                     "[org.good]\nrepo=A\nversion-code=7\n");
  /* the warning names the package and the key */
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*entry org.bad, key version-code*");
  t = scan (&env);
  g_test_assert_expected_messages ();
  g_assert_cmpuint (g_hash_table_size (t), ==, 2);
  inst = g_hash_table_lookup (t, "org.good");
  g_assert_cmpstr (inst->repo, ==, "A");
  g_assert_cmpint (inst->version_code, ==, 7);
  /* the APK is still there: installed, by hand */
  inst = g_hash_table_lookup (t, "org.bad");
  g_assert_cmpstr (inst->repo, ==, "local");
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_scan_garbage_state_and_record_refuses (void)
{
  Env env;
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GError) error = NULL;
  g_autofree char *after = NULL;
  FdroidInstalled e = { .package = (char *) ID, .repo = (char *) "A", .version_code = 3 };

  env_init (&env);
  install_fixture_apk (&env, ID);
  write_state (&env, "this is not a key file");
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Cannot read installed-state file*");
  t = scan (&env);
  g_test_assert_expected_messages ();
  g_assert_cmpstr (((FdroidInstalled *) g_hash_table_lookup (t, ID))->repo, ==, "local");
  /* recording must not destroy what it cannot read */
  g_assert_false (fdroid_state_record (env.state, &e, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG);
  g_assert_true (g_file_get_contents (env.state, &after, NULL, NULL));
  g_assert_cmpstr (after, ==, "this is not a key file");
  g_clear_error (&error);
  g_assert_false (fdroid_state_forget (env.state, ID, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG);
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_record_refuses_repo_local (void)
{
  Env env;
  g_autoptr(GError) error = NULL;
  FdroidInstalled e = { .package = (char *) ID, .repo = (char *) "local", .version_code = 3 };

  env_init (&env);
  g_assert_false (fdroid_state_record (env.state, &e, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG);
  env_clear (&env);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/state/scan_bad_entry_is_skipped", test_scan_bad_entry_is_skipped);
  g_test_add_func ("/state/scan_garbage_state_and_record_refuses", test_scan_garbage_state_and_record_refuses);
  g_test_add_func ("/state/record_refuses_repo_local", test_record_refuses_repo_local);
  return g_test_run ();
}
