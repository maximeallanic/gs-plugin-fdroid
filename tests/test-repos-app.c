/* The repository GsApps of GNOME Software's Repositories dialog, the links that
 * offer a repository, and what a disabled repository leaves installed. */
#include "fdroid-state.h"
#include "fdroid-suggested.h"
#include "gs-fdroid-listing.h"
#include "gs-fdroid-repo-app.h"
#include "repos-env.h"

static void
test_repository_app (void)
{
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autoptr(FdroidRepo) repo = fixture_repo ("Fixture", FIXTURE_URL);
  g_autoptr(GsApp) on = gs_fdroid_repo_app_new (plugin, repo, GS_APP_STATE_INSTALLED);
  g_autoptr(GsApp) off = gs_fdroid_repo_app_new (plugin, repo, GS_APP_STATE_AVAILABLE);
  g_autoptr(FdroidRepo) back = NULL;
  g_autoptr(GError) error = NULL;

  g_assert_cmpint (gs_app_get_kind (on), ==, AS_COMPONENT_KIND_REPOSITORY);
  g_assert_true (gs_app_has_management_plugin (on, plugin));
  g_assert_cmpstr (gs_app_get_name (on), ==, "Fixture");
  g_assert_cmpstr (gs_app_get_url (on, AS_URL_KIND_HOMEPAGE), ==, FIXTURE_URL);
  g_assert_cmpint (gs_app_get_state (on), ==, GS_APP_STATE_INSTALLED);
  g_assert_cmpint (gs_app_get_state (off), ==, GS_APP_STATE_AVAILABLE);
  /* the fingerprint the user is asked to trust is shown */
  g_assert_nonnull (strstr (gs_app_get_description (on), fixture_fpr));
  back = gs_fdroid_repo_app_get_repo (on, &error);
  g_assert_no_error (error);
  g_assert_cmpstr (back->url, ==, FIXTURE_URL);
  g_assert_cmpstr (back->name, ==, "Fixture");
  g_assert_cmpstr (back->fingerprint, ==, fixture_fpr);
  /* an app of another plugin or kind is no repository of ours */
  {
    g_autoptr(GsApp) other = gs_app_new ("org.example.app");

    g_assert_null (gs_fdroid_repo_app_get_repo (other, &error));
    g_assert_nonnull (error);
  }
}

/* The Repositories dialog also lists the suggested repositories that are not configured, available, and
 * the app carries what the one-click enable needs (and the plugin re-checks it against its own table). */
static void
test_suggested_apps (void)
{
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autoptr(GPtrArray) repos = g_ptr_array_new_with_free_func ((GDestroyNotify) fdroid_repo_free);
  g_autoptr(GsAppList) list = gs_app_list_new ();
  g_autoptr(FdroidRepo) back = NULL;
  g_autoptr(GError) error = NULL;
  GsApp *app;

  g_ptr_array_add (repos, fixture_repo ("Fixture", FIXTURE_URL));
  gs_fdroid_repo_apps_add_suggested (plugin, repos, list);
  g_assert_cmpuint (gs_app_list_length (list), ==, 1);
  app = gs_app_list_index (list, 0);
  g_assert_cmpstr (gs_app_get_name (app), ==, "IzzyOnDroid");
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_AVAILABLE);
  g_assert_true (gs_app_has_management_plugin (app, plugin));
  g_assert_nonnull (strstr (gs_app_get_summary (app), "F-Droid"));
  back = gs_fdroid_repo_app_get_repo (app, &error);
  g_assert_no_error (error);
  g_assert_nonnull (fdroid_suggested_find (back->url, back->fingerprint));

  /* once configured (even disabled) it is the configured one that is listed */
  g_ptr_array_add (repos, g_steal_pointer (&back));
  g_clear_object (&list);
  list = gs_app_list_new ();
  gs_fdroid_repo_apps_add_suggested (plugin, repos, list);
  g_assert_cmpuint (gs_app_list_length (list), ==, 0);
}

static void
test_link_gives_app_without_adding (void)
{
  Fixture f;
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autofree char *link = g_strconcat (FIXTURE_LINK_PREFIX, fixture_fpr, NULL);
  g_autofree char *https_link = g_strconcat ("https://fixture.test/repo?fingerprint=", fixture_fpr, NULL);
  g_autoptr(GsApp) app = NULL;
  g_autoptr(GError) error = NULL;
  gboolean handled = FALSE;

  fixture_init (&f);
  app = gs_fdroid_repo_app_for_link (plugin, f.store.repos, link, &handled, &error);
  g_assert_no_error (error);
  g_assert_true (handled);
  g_assert_nonnull (app);
  g_assert_cmpint (gs_app_get_kind (app), ==, AS_COMPONENT_KIND_REPOSITORY);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_AVAILABLE_LOCAL);
  g_assert_cmpstr (gs_app_get_url (app, AS_URL_KIND_HOMEPAGE), ==, FIXTURE_URL);
  /* nothing was added, written or downloaded */
  g_assert_cmpuint (f.store.repos->len, ==, 1);
  g_assert_false (g_file_test (f.conf, G_FILE_TEST_EXISTS));
  g_assert_cmpuint (requests->len, ==, 0);
  g_clear_object (&app);

  /* https://...?fingerprint= is accepted too */
  app = gs_fdroid_repo_app_for_link (plugin, f.store.repos, https_link, &handled, &error);
  g_assert_no_error (error);
  g_assert_true (handled);
  g_assert_nonnull (app);
  g_clear_object (&app);

  /* a repository already configured comes back in its real state */
  {
    g_autoptr(FdroidRepo) repo = fixture_repo ("Fixture", FIXTURE_URL);

    g_assert_true (gs_fdroid_repos_add (&f.store, repo, NULL, &error));
    g_assert_no_error (error);
  }
  app = gs_fdroid_repo_app_for_link (plugin, f.store.repos, link, &handled, &error);
  g_assert_no_error (error);
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_INSTALLED);
  g_clear_object (&app);

  /* a URL that is not ours is not an error: other plugins answer it */
  app = gs_fdroid_repo_app_for_link (plugin, f.store.repos, "https://example.org/page", &handled, &error);
  g_assert_no_error (error);
  g_assert_false (handled);
  g_assert_null (app);
  app = gs_fdroid_repo_app_for_link (plugin, f.store.repos, "flatpak+https://example.org/x.flatpakref", &handled,
                                     &error);
  g_assert_no_error (error);
  g_assert_false (handled);
  /* but a link that says fdroidrepos and is broken is */
  app = gs_fdroid_repo_app_for_link (plugin, f.store.repos, "fdroidrepos://example.org/repo?fingerprint=abc",
                                     &handled, &error);
  g_assert_null (app);
  g_assert_true (handled);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK);
  fixture_clear (&f);
}

/* An app installed from a repository that is now disabled stays installed and
 * is never offered an update (the catalogue no longer holds that repository). */
static void
test_installed_from_disabled_repo_stays_installed (void)
{
  Env env;
  g_autofree char *only_a = component (ID, 9, "9.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autoptr(XbSilo) silo = build_silo (only_a, NULL);
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autoptr(GsAppList) installed_list = gs_app_list_new ();
  g_autoptr(GsAppList) updates = gs_app_list_new ();
  char *perms[] = { (char *) PERM_NET, NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GError) error = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "Disabled", 1, DIARY_SHA256, perms, NULL);
  t = scan (&env);
  g_assert_true (gs_fdroid_list_installed (plugin, silo, "", AS_COMPONENT_SCOPE_USER, NULL, t, FALSE, installed_list,
                                           &error));
  g_assert_no_error (error);
  g_assert_cmpuint (gs_app_list_length (installed_list), ==, 1);
  g_assert_cmpint (gs_app_get_state (gs_app_list_index (installed_list, 0)), ==, GS_APP_STATE_INSTALLED);
  g_assert_cmpstr (gs_app_get_origin (gs_app_list_index (installed_list, 0)), ==, "Disabled");
  g_assert_true (gs_fdroid_list_installed (plugin, silo, "", AS_COMPONENT_SCOPE_USER, NULL, t, TRUE, updates, &error));
  g_assert_cmpuint (gs_app_list_length (updates), ==, 0);
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

int
main (int argc, char **argv)
{
  g_autoptr(GError) error = NULL;
  int rc;

  g_test_init (&argc, &argv, NULL);
  repos_env_init ();
  g_test_add_func ("/repos-app/repository_app", test_repository_app);
  g_test_add_func ("/repos-app/suggested_apps", test_suggested_apps);
  g_test_add_func ("/repos-app/link_gives_app_without_adding", test_link_gives_app_without_adding);
  g_test_add_func ("/repos-app/installed_from_disabled_repo", test_installed_from_disabled_repo_stays_installed);
  rc = g_test_run ();
  repos_env_clear ();
  return rc;
}
