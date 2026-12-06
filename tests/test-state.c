/* Installed state and updates, and what an update may not do silently. No
 * GNOME Software process: see state-env.h. */
#include "fdroid-update.h"
#include "state-env.h"

/* ---- state -------------------------------------------------------------- */

static void
test_scan_local_apk (void)
{
  Env env;
  g_autoptr(GHashTable) t = NULL;
  FdroidInstalled *inst;

  env_init (&env);
  install_fixture_apk (&env, "org.billthefarmer.diary");
  t = scan (&env);
  g_assert_cmpuint (g_hash_table_size (t), ==, 1);
  inst = g_hash_table_lookup (t, "org.billthefarmer.diary");
  g_assert_nonnull (inst);
  g_assert_cmpstr (inst->repo, ==, "local");
  g_assert_cmpint (inst->version_code, ==, 0);
  /* the APK is never opened: nothing is read from it */
  g_assert_null (inst->signer);
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_record_forget (void)
{
  Env env;
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GError) error = NULL;
  char *perms[] = { (char *) PERM_NET, (char *) PERM_CAMERA, NULL };
  char *no_afs[] = { NULL };
  FdroidInstalled *inst;
  g_autofree char *state_dir = NULL;
  g_autoptr(GDir) dir = NULL;
  GStatBuf st;
  guint n_files = 0;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "F-Droid", 42, DIARY_SHA256, perms, no_afs);

  state_dir = g_path_get_dirname (env.state);
  g_assert_cmpint (g_stat (state_dir, &st), ==, 0);
  g_assert_cmpint (st.st_mode & 0777, ==, 0700);
  /* atomic: nothing but the final file is left behind */
  dir = g_dir_open (state_dir, 0, &error);
  g_assert_no_error (error);
  while (g_dir_read_name (dir) != NULL)
    n_files++;
  g_assert_cmpuint (n_files, ==, 1);

  t = scan (&env);
  inst = g_hash_table_lookup (t, ID);
  g_assert_nonnull (inst);
  g_assert_cmpstr (inst->repo, ==, "F-Droid");
  g_assert_cmpint (inst->version_code, ==, 42);
  g_assert_cmpstr (inst->version, ==, "1.0");
  g_assert_cmpstr (inst->signer, ==, DIARY_SHA256);
  g_assert_cmpstrv (inst->permissions, perms);
  /* an empty list is known-empty, not unknown */
  g_assert_nonnull (inst->anti_features);
  g_assert_cmpuint (g_strv_length (inst->anti_features), ==, 0);
  g_clear_pointer (&t, g_hash_table_unref);

  g_assert_true (fdroid_state_forget (env.state, ID, &error));
  g_assert_no_error (error);
  /* forgetting what is not there is fine */
  g_assert_true (fdroid_state_forget (env.state, ID, &error));
  g_assert_no_error (error);
  t = scan (&env);
  inst = g_hash_table_lookup (t, ID);
  g_assert_cmpstr (inst->repo, ==, "local");
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_scan_skips_non_regular_files (void)
{
  Env env;
  g_autoptr(GHashTable) t = NULL;
  g_autofree char *fifo = NULL;
  g_autofree char *dirpath = NULL;
  g_autofree char *link = NULL;
  g_autofree char *target = NULL;

  env_init (&env);
  fifo = apk_path (&env, "org.fifo");
  dirpath = apk_path (&env, "org.dir");
  link = apk_path (&env, "org.link");
  target = apk_path (&env, "org.real");
  install_fixture_apk (&env, "org.real");
  /* opening a FIFO would block the scan for ever */
  g_assert_cmpint (mkfifo (fifo, 0600), ==, 0);
  g_assert_cmpint (g_mkdir (dirpath, 0700), ==, 0);
  g_assert_cmpint (symlink (target, link), ==, 0);

  t = scan (&env);
  g_assert_cmpuint (g_hash_table_size (t), ==, 1);
  g_assert_nonnull (g_hash_table_lookup (t, "org.real"));
  g_clear_pointer (&t, g_hash_table_unref);
  g_assert_cmpint (g_remove (link), ==, 0);
  g_assert_cmpint (g_rmdir (dirpath), ==, 0);
  g_assert_cmpint (g_remove (fifo), ==, 0);
  env_clear (&env);
}

/* ---- updates ------------------------------------------------------------ */

static void
test_updatable (void)
{
  Env env;
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  char *perms[] = { (char *) PERM_NET, NULL };
  char *afs[] = { NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, perms, afs);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_UPDATABLE_LIVE);
  g_assert_cmpstr (gs_app_get_update_version (app), ==, "2.0");
  g_assert_cmpstr (gs_app_get_version (app), ==, "1.0");
  /* nothing added: the automatic updater may apply it */
  g_assert_false (gs_app_has_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS));
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_up_to_date_and_not_installed (void)
{
  Env env;
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  char *perms[] = { (char *) PERM_NET, NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;
  g_autoptr(GsApp) other = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 2, DIARY_SHA256, perms, NULL);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_INSTALLED);
  g_clear_pointer (&t, g_hash_table_unref);
  /* nothing installed: available */
  t = scan (&env);
  g_hash_table_remove_all (t);
  other = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (other), ==, GS_APP_STATE_AVAILABLE);
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_new_permissions_quirk (void)
{
  Env env;
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, PERM_NET ";" PERM_CAMERA, "", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  char *perms[] = { (char *) PERM_NET, NULL };
  char *afs[] = { NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;
  g_autoptr(GsAppPermissions) added = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, perms, afs);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_UPDATABLE_LIVE);
  g_assert_true (gs_app_has_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS));
  /* the camera maps to a device, the permission already held is not repeated */
  added = gs_app_dup_update_permissions (app);
  g_assert_nonnull (added);
  g_assert_cmpint (gs_app_permissions_get_flags (added), ==, GS_APP_PERMISSIONS_FLAGS_DEVICES);
  /* and the full name is in the details the Updates page shows */
  g_assert_nonnull (strstr (gs_app_get_update_details_markup (app), PERM_CAMERA));
  g_assert_null (strstr (gs_app_get_update_details_markup (app), PERM_NET));
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_new_anti_feature_quirk (void)
{
  Env env;
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, PERM_NET, "Tracking;Ads", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  char *perms[] = { (char *) PERM_NET, NULL };
  char *had_ads[] = { (char *) "Ads", NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;
  const char *details;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, perms, had_ads);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_UPDATABLE_LIVE);
  g_assert_true (gs_app_has_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS));
  details = gs_app_get_update_details_markup (app);
  g_assert_nonnull (strstr (details, "Tracks and reports your activity"));
  g_assert_null (strstr (details, "advertising"));
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_unknown_baseline_needs_consent (void)
{
  Env env;
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;

  env_init (&env);
  /* installed by an older plugin: no permissions or anti-features recorded */
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, NULL, NULL);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_UPDATABLE_LIVE);
  g_assert_true (gs_app_has_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS));
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_other_repo_no_update (void)
{
  Env env;
  g_autofree char *b = component (ID, 5, "5.0", DIARY_SHA256, PERM_NET, "", "B");
  g_autoptr(XbSilo) silo = build_silo (NULL, b);
  char *perms[] = { (char *) PERM_NET, NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, perms, NULL);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_INSTALLED);
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_installing_repo_supplies_the_update (void)
{
  Env env;
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autofree char *b = component (ID, 9, "9.0", DIARY_SHA256, PERM_NET, "", "B");
  g_autoptr(XbSilo) silo = build_silo (a, b);
  char *perms[] = { (char *) PERM_NET, NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, perms, NULL);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_UPDATABLE_LIVE);
  g_assert_cmpstr (gs_app_get_update_version (app), ==, "2.0");
  g_assert_cmpstr (gs_app_get_origin (app), ==, "A");
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_signer_mismatch_not_updatable (void)
{
  Env env;
  g_autofree char *a = component (ID, 2, "2.0", OTHER_SHA256, PERM_NET, "", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  char *perms[] = { (char *) PERM_NET, NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, perms, NULL);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_INSTALLED);
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_hand_installed_never_updated (void)
{
  Env env;
  /* same signer, higher version: still no update for an app put there by hand */
  g_autofree char *a = component (ID, 99, "99.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GsApp) app = NULL;
  FdroidInstalled *inst;
  const char *signers[] = { DIARY_SHA256, NULL };
  FdroidOffer offer = { .repo = "A", .version_code = 99, .signers = signers };

  env_init (&env);
  install_fixture_apk (&env, ID);
  t = scan (&env);
  inst = g_hash_table_lookup (t, ID);
  g_assert_cmpint (fdroid_update_evaluate (inst, &offer, NULL, NULL), ==, FDROID_UPDATE_HAND_INSTALLED);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION | GS_PLUGIN_REFINE_REQUIRE_FLAGS_ORIGIN);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_INSTALLED);
  g_assert_cmpstr (gs_app_get_origin (app), ==, "local");
  g_assert_false (gs_app_has_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS));
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_hand_installed_junk_apk_is_listed (void)
{
  Env env;
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(XbSilo) silo = build_silo (NULL, NULL);
  g_autoptr(GsApp) app = NULL;

  env_init (&env);
  /* never parsed: whatever the file holds, it is installed */
  install_bytes (&env, ID, "this is plainly not an APK\n", 27);
  t = scan (&env);
  app = refine (silo, t, GS_PLUGIN_REFINE_REQUIRE_FLAGS_ID);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_INSTALLED);
  g_assert_cmpstr (gs_app_get_origin (app), ==, "local");
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

/* An app that was installed and was then removed outside the plugin (e.g. a
 * plain `--uninstall`) must not keep claiming to be installed. */
static void
test_stale_installed_state_corrected (void)
{
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  g_autoptr(XbSilo) empty = build_silo (NULL, NULL);
  g_autoptr(GHashTable) none = g_hash_table_new (g_str_hash, g_str_equal);
  GsAppState stale[] = { GS_APP_STATE_INSTALLED, GS_APP_STATE_UPDATABLE_LIVE };

  for (guint i = 0; i < G_N_ELEMENTS (stale); i++)
    {
      g_autoptr(GsApp) listed = gs_app_new (ID);
      g_autoptr(GsApp) unlisted = gs_app_new (ID);
      g_autoptr(GError) error = NULL;

      /* offered by a catalogue: available again */
      gs_app_set_state (listed, GS_APP_STATE_INSTALLED);
      if (stale[i] == GS_APP_STATE_UPDATABLE_LIVE)
        gs_app_set_state (listed, GS_APP_STATE_UPDATABLE_LIVE);
      g_assert_true (gs_fdroid_refine_app (NULL, listed, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION, silo, "",
                                           AS_COMPONENT_SCOPE_USER, NULL, none, &error));
      g_assert_no_error (error);
      g_assert_cmpint (gs_app_get_state (listed), ==, GS_APP_STATE_AVAILABLE);

      /* not in any catalogue either: nothing to install */
      gs_app_set_state (unlisted, GS_APP_STATE_INSTALLED);
      if (stale[i] == GS_APP_STATE_UPDATABLE_LIVE)
        gs_app_set_state (unlisted, GS_APP_STATE_UPDATABLE_LIVE);
      g_assert_true (gs_fdroid_refine_app (NULL, unlisted, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION, empty, "",
                                           AS_COMPONENT_SCOPE_USER, NULL, none, &error));
      g_assert_no_error (error);
      g_assert_cmpint (gs_app_get_state (unlisted), ==, GS_APP_STATE_UNAVAILABLE);
    }
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/state/scan_local_apk", test_scan_local_apk);
  g_test_add_func ("/state/record_forget", test_record_forget);
  g_test_add_func ("/state/scan_skips_non_regular_files", test_scan_skips_non_regular_files);
  g_test_add_func ("/state/hand_installed_never_updated", test_hand_installed_never_updated);
  g_test_add_func ("/state/hand_installed_junk_apk_is_listed", test_hand_installed_junk_apk_is_listed);
  g_test_add_func ("/state/stale_installed_state_corrected", test_stale_installed_state_corrected);
  g_test_add_func ("/state/updatable", test_updatable);
  g_test_add_func ("/state/up_to_date_and_not_installed", test_up_to_date_and_not_installed);
  g_test_add_func ("/state/new_permissions_quirk", test_new_permissions_quirk);
  g_test_add_func ("/state/new_anti_feature_quirk", test_new_anti_feature_quirk);
  g_test_add_func ("/state/unknown_baseline_needs_consent", test_unknown_baseline_needs_consent);
  g_test_add_func ("/state/other_repo_no_update", test_other_repo_no_update);
  g_test_add_func ("/state/installing_repo_supplies_the_update", test_installing_repo_supplies_the_update);
  g_test_add_func ("/state/signer_mismatch_not_updatable", test_signer_mismatch_not_updatable);
  return g_test_run ();
}
