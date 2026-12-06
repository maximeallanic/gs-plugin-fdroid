/* App creation: the same package from two repositories is two apps, found by
 * search, installed and updated independently. One silo holds both repositories. */
#include "fdroid-update.h"
#include "gs-fdroid-create.h"
#include "gs-fdroid-listing.h"
#include "gs-fdroid-search.h"
#include "state-env.h"

static GsAppList *
search (GsPlugin *plugin, XbSilo *silo, const char *keyword)
{
  GsAppList *found = gs_app_list_new ();
  const char *keywords[] = { keyword, NULL };
  g_autoptr(GError) error = NULL;

  g_assert_true (gs_fdroid_search (plugin, silo, keywords, found, NULL, &error));
  g_assert_no_error (error);
  return found;
}

/* Every component of the silo as an app, one per repository: what a search no longer lists twice. */
static GsAppList *
all_offers (GsPlugin *plugin, XbSilo *silo)
{
  GsAppList *list = gs_app_list_new ();
  g_autoptr(GPtrArray) components = xb_silo_query (silo, "components/component", 0, NULL);

  g_assert_nonnull (components);
  for (guint i = 0; i < components->len; i++)
    {
      g_autoptr(GError) error = NULL;
      g_autoptr(GsApp) app = gs_fdroid_create_app (plugin, silo, g_ptr_array_index (components, i), &error);

      g_assert_no_error (error);
      gs_app_list_add (list, app);
    }
  return list;
}

static GsApp *
by_origin (GsAppList *list, const char *origin)
{
  for (guint i = 0; i < gs_app_list_length (list); i++)
    if (g_strcmp0 (gs_app_get_origin (gs_app_list_index (list, i)), origin) == 0)
      return gs_app_list_index (list, i);
  return NULL;
}

static void
refine_with (XbSilo *silo, GsApp *app, GHashTable *installed)
{
  g_autoptr(GError) error = NULL;

  g_assert_true (gs_fdroid_refine_app (NULL, app, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION, silo, "",
                                       AS_COMPONENT_SCOPE_USER, NULL, installed, &error));
  g_assert_no_error (error);
}

static void
test_search_two_repos_two_apps (void)
{
  g_autofree char *a = component (ID, 1, "1.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autofree char *b = component (ID, 5, "5.0", DIARY_SHA256, PERM_NET, "", "B");
  g_autoptr(XbSilo) silo = build_silo (a, b);
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autoptr(GsAppList) found = all_offers (plugin, silo);
  g_autoptr(GsAppList) searched = search (plugin, silo, "app");
  GsApp *app_a;
  GsApp *app_b;

  /* a search offers the package once, from the first repository (F-Droid is first in the configuration) */
  g_assert_cmpuint (gs_app_list_length (searched), ==, 1);
  g_assert_cmpstr (gs_app_get_origin (gs_app_list_index (searched, 0)), ==, "A");
  g_assert_cmpuint (gs_app_list_length (found), ==, 2);
  app_a = by_origin (found, "A");
  app_b = by_origin (found, "B");
  g_assert_nonnull (app_a);
  g_assert_nonnull (app_b);
  g_assert_cmpstr (gs_app_get_id (app_a), ==, ID);
  g_assert_cmpstr (gs_app_get_id (app_b), ==, ID);
  g_assert_cmpstr (gs_app_get_unique_id (app_a), !=, gs_app_get_unique_id (app_b));
  g_assert_cmpstr (gs_app_get_unique_id (app_a), ==, "user/tarball/A/" ID "/*");
  g_assert_cmpint (gs_app_get_scope (app_a), ==, AS_COMPONENT_SCOPE_USER);
  g_assert_true (gs_app_has_management_plugin (app_a, plugin));
  /* the cache never hands back the other repository's app */
  {
    g_autoptr(GsAppList) again = all_offers (plugin, silo);

    g_assert_true (by_origin (again, "A") == app_a);
    g_assert_true (by_origin (again, "B") == app_b);
  }
}

static void
test_installed_from_one_repo_only (void)
{
  Env env;
  g_autofree char *a = component (ID, 1, "1.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autofree char *b = component (ID, 5, "5.0", DIARY_SHA256, PERM_NET, "", "B");
  g_autoptr(XbSilo) silo = build_silo (a, b);
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autoptr(GsAppList) found = all_offers (plugin, silo);
  char *perms[] = { (char *) PERM_NET, NULL };
  g_autoptr(GHashTable) t = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, perms, NULL);
  t = scan (&env);
  refine_with (silo, by_origin (found, "B"), t);
  refine_with (silo, by_origin (found, "A"), t);
  g_assert_cmpint (gs_app_get_state (by_origin (found, "A")), ==, GS_APP_STATE_INSTALLED);
  g_assert_cmpint (gs_app_get_state (by_origin (found, "B")), ==, GS_APP_STATE_AVAILABLE);
  g_assert_cmpstr (gs_app_get_version (by_origin (found, "B")), ==, "5.0");
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_updates_listing_only_installing_repo (void)
{
  Env env;
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autofree char *b = component (ID, 9, "9.0", DIARY_SHA256, PERM_NET, "", "B");
  g_autoptr(XbSilo) silo = build_silo (a, b);
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autoptr(GsAppList) updates = gs_app_list_new ();
  g_autoptr(GsAppList) installed_list = gs_app_list_new ();
  g_autoptr(GsAppList) found = all_offers (plugin, silo);
  char *perms[] = { (char *) PERM_NET, NULL };
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GError) error = NULL;

  env_init (&env);
  install_fixture_apk (&env, ID);
  record (&env, "A", 1, DIARY_SHA256, perms, NULL);
  t = scan (&env);
  g_assert_true (gs_fdroid_list_installed (plugin, silo, "", AS_COMPONENT_SCOPE_USER, NULL, t, TRUE, updates, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (gs_app_list_length (updates), ==, 1);
  g_assert_cmpstr (gs_app_get_origin (gs_app_list_index (updates, 0)), ==, "A");
  g_assert_cmpint (gs_app_get_state (gs_app_list_index (updates, 0)), ==, GS_APP_STATE_UPDATABLE_LIVE);
  g_assert_cmpstr (gs_app_get_update_version (gs_app_list_index (updates, 0)), ==, "2.0");
  /* it is the very app a search of repository A returns */
  g_assert_true (gs_app_list_index (updates, 0) == by_origin (found, "A"));
  g_assert_true (gs_fdroid_list_installed (plugin, silo, "", AS_COMPONENT_SCOPE_USER, NULL, t, FALSE, installed_list,
                                           &error));
  g_assert_cmpuint (gs_app_list_length (installed_list), ==, 1);
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

static void
test_hand_installed_has_its_own_unique_id (void)
{
  Env env;
  g_autofree char *a = component (ID, 99, "99.0", DIARY_SHA256, PERM_NET, "", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autoptr(GsAppList) found = all_offers (plugin, silo);
  g_autoptr(GsAppList) installed_list = gs_app_list_new ();
  g_autoptr(GsAppList) updates = gs_app_list_new ();
  g_autoptr(GHashTable) t = NULL;
  g_autoptr(GError) error = NULL;
  GsApp *hand;

  env_init (&env);
  install_fixture_apk (&env, ID);
  t = scan (&env);
  g_assert_true (gs_fdroid_list_installed (plugin, silo, "", AS_COMPONENT_SCOPE_USER, NULL, t, FALSE, installed_list,
                                           &error));
  g_assert_no_error (error);
  g_assert_cmpuint (gs_app_list_length (installed_list), ==, 1);
  hand = gs_app_list_index (installed_list, 0);
  g_assert_cmpstr (gs_app_get_origin (hand), ==, "local");
  g_assert_cmpstr (gs_app_get_unique_id (hand), ==, "user/tarball/local/" ID "/*");
  g_assert_cmpint (gs_app_get_state (hand), ==, GS_APP_STATE_INSTALLED);
  /* not the catalogue's app of the same package, which stays available */
  g_assert_true (hand != by_origin (found, "A"));
  refine_with (silo, by_origin (found, "A"), t);
  g_assert_cmpint (gs_app_get_state (by_origin (found, "A")), ==, GS_APP_STATE_AVAILABLE);
  /* and it gets no update, whatever the catalogue offers */
  g_assert_true (gs_fdroid_list_installed (plugin, silo, "", AS_COMPONENT_SCOPE_USER, NULL, t, TRUE, updates, &error));
  g_assert_cmpuint (gs_app_list_length (updates), ==, 0);
  g_clear_pointer (&t, g_hash_table_unref);
  env_clear (&env);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/apps/search_two_repos_two_apps", test_search_two_repos_two_apps);
  g_test_add_func ("/apps/installed_from_one_repo_only", test_installed_from_one_repo_only);
  g_test_add_func ("/apps/updates_listing_only_installing_repo", test_updates_listing_only_installing_repo);
  g_test_add_func ("/apps/hand_installed_has_its_own_unique_id", test_hand_installed_has_its_own_unique_id);
  return g_test_run ();
}
