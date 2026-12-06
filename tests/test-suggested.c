/* Suggested repositories, IzzyOnDroid's real entry.jar against the pinned
 * fingerprint, and a package that two repositories sign with different keys. */
#include <glib.h>
#include <string.h>

#include "actions-env.h"
#include "fdroid-entry.h"
#include "fdroid-suggested.h"
#include "fdroid-update.h"

#define IZZY_URL "https://apt.izzysoft.de/fdroid/repo"
#define IZZY_SIGNER "1111111111111111111111111111111111111111111111111111111111111111"

static FdroidRepo *
izzy (void)
{
  g_autoptr(GPtrArray) repos = g_ptr_array_new ();
  g_autoptr(GPtrArray) missing = fdroid_suggested_missing (repos);
  FdroidRepo *repo;

  g_assert_cmpuint (missing->len, ==, 1);
  repo = g_ptr_array_steal_index (missing, 0);
  return repo;
}

/* The pinned fingerprint is the one of the signer certificate in the repository's own entry.jar. */
static void
test_izzy_real_entry_jar (void)
{
  const char *dir = g_getenv ("FDROID_TEST_DATA");
  g_autofree char *path = g_build_filename (dir, "entry-izzy.jar", NULL);
  g_autoptr(GError) error = NULL;
  g_autoptr(GMappedFile) map = g_mapped_file_new (path, FALSE, &error);
  g_autoptr(FdroidRepo) repo = izzy ();
  g_autoptr(GBytes) jar = NULL;
  FdroidEntry *e;

  g_assert_no_error (error);
  jar = g_mapped_file_get_bytes (map);
  e = fdroid_entry_verify (jar, repo->fingerprint, &error);
  g_assert_no_error (error);
  g_assert_nonnull (e);
  g_assert_cmpstr (e->index_name, ==, "/index-v2.json");
  fdroid_entry_free (e);
  /* and a repository that signs with another key is refused */
  e = fdroid_entry_verify (jar, FDROID_DEFAULT_REPO_FINGERPRINT, &error);
  g_assert_null (e);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_FINGERPRINT);
}

static void
test_suggested_listed_disabled_until_added (void)
{
  g_autoptr(GPtrArray) repos = g_ptr_array_new_with_free_func ((GDestroyNotify) fdroid_repo_free);
  g_autoptr(FdroidRepo) repo = izzy ();
  g_autoptr(FdroidRepo) found = NULL;
  g_autoptr(FdroidRepo) clash = NULL;
  g_autoptr(GPtrArray) missing = NULL;

  g_assert_false (repo->enabled);
  g_assert_cmpstr (repo->url, ==, IZZY_URL);
  g_assert_nonnull (fdroid_suggested_summary (IZZY_URL));
  g_assert_null (fdroid_suggested_summary ("https://example.org/repo"));

  /* the pinned pair, in any case; any other key or address is not a suggestion */
  found = fdroid_suggested_find (IZZY_URL "/", repo->fingerprint);
  g_assert_nonnull (found);
  g_clear_pointer (&found, fdroid_repo_free);
  g_autofree char *lower = g_ascii_strdown (repo->fingerprint, -1);
  found = fdroid_suggested_find (IZZY_URL, lower);
  g_assert_nonnull (found);
  g_clear_pointer (&found, fdroid_repo_free);
  g_assert_null (fdroid_suggested_find (IZZY_URL, FDROID_DEFAULT_REPO_FINGERPRINT));
  g_assert_null (fdroid_suggested_find ("https://evil.example/repo", repo->fingerprint));

  /* pending: not configured, right pair only (what REMOVE and DISABLE leave alone) */
  g_assert_true (fdroid_suggested_is_pending (repos, IZZY_URL, repo->fingerprint));
  g_assert_false (fdroid_suggested_is_pending (repos, IZZY_URL, FDROID_DEFAULT_REPO_FINGERPRINT));
  g_assert_false (fdroid_suggested_is_pending (repos, "https://example.org/repo", repo->fingerprint));

  /* configured (enabled or not): no longer suggested */
  g_ptr_array_add (repos, fdroid_repo_copy (repo));
  missing = fdroid_suggested_missing (repos);
  g_assert_cmpuint (missing->len, ==, 0);
  g_assert_false (fdroid_suggested_is_pending (repos, IZZY_URL, repo->fingerprint));

  /* a name already taken by another address: not suggested, never replaced */
  g_ptr_array_set_size (repos, 0);
  clash = fdroid_repo_new ("IzzyOnDroid", "https://example.org/other", repo->fingerprint, NULL);
  g_ptr_array_add (repos, g_steal_pointer (&clash));
  g_clear_pointer (&missing, g_ptr_array_unref);
  missing = fdroid_suggested_missing (repos);
  g_assert_cmpuint (missing->len, ==, 0);
}

static void
test_other_repo_other_signer_verdict (void)
{
  const char *const izzy_signers[] = { IZZY_SIGNER, NULL };
  const char *const same_signers[] = { DIARY_SIGNER, NULL };
  FdroidInstalled installed = { .package = (char *) DIARY, .repo = (char *) "F-Droid", .version_code = 41,
                                .signer = (char *) DIARY_SIGNER };
  FdroidOffer offer = { .repo = "IzzyOnDroid", .version_code = 42, .signers = izzy_signers };

  g_assert_cmpint (fdroid_update_evaluate (&installed, &offer, NULL, NULL), ==, FDROID_UPDATE_OTHER_REPO_SIGNER);
  offer.signers = same_signers;
  g_assert_cmpint (fdroid_update_evaluate (&installed, &offer, NULL, NULL), ==, FDROID_UPDATE_OTHER_REPO);
  /* the repository that installed it keeps supplying the update, whatever the other one signs with */
  offer.repo = "F-Droid";
  offer.signers = izzy_signers;
  g_assert_cmpint (fdroid_update_evaluate (&installed, &offer, NULL, NULL), ==, FDROID_UPDATE_SIGNER_MISMATCH);
}

/* Installed from F-Droid, then installed from IzzyOnDroid, which signs with another key: refused before
 * any download, with a message that names both repositories; nothing changes. */
static void
test_install_from_other_repo_other_signer (void)
{
  Env env;
  FdroidInstallRequest req;
  static const char *const izzy_signers[] = { IZZY_SIGNER, NULL };
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;
  g_autofree char *calls = NULL;
  FdroidInstalled *inst;

  env_init (&env, "ok");
  put_installed_apk (&env);
  record (&env, 41, DIARY_SIGNER, NULL);
  t = scan (&env);
  inst = g_hash_table_lookup (t, DIARY);
  g_assert_nonnull (inst);

  req = diary_request (&env, 42);
  req.repo = "IzzyOnDroid";
  req.signers = izzy_signers;
  downloader_calls = 0;
  g_assert_false (fdroid_install_apk (&env.ctx, &req, inst, NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_SIGNER_MISMATCH);
  g_assert_nonnull (strstr (error->message, "F-Droid"));
  g_assert_nonnull (strstr (error->message, "IzzyOnDroid"));
  g_assert_nonnull (strstr (error->message, "Diary"));
  g_assert_cmpint (downloader_calls, ==, 0);
  calls = atl_calls (&env);
  g_assert_null (calls);
  g_clear_pointer (&t, g_hash_table_unref);
  t = scan (&env);
  inst = g_hash_table_lookup (t, DIARY);
  g_assert_cmpstr (inst->repo, ==, "F-Droid");
  g_assert_cmpint (inst->version_code, ==, 41);
  env_clear (&env);
}

/* Same key in both repositories: still not installed twice, and the message says who supplies updates. */
static void
test_install_from_other_repo_same_signer (void)
{
  Env env;
  FdroidInstallRequest req;
  g_autoptr(GError) error = NULL;
  g_autoptr(GHashTable) t = NULL;

  env_init (&env, "ok");
  put_installed_apk (&env);
  record (&env, 41, DIARY_SIGNER, NULL);
  t = scan (&env);
  req = diary_request (&env, 42);
  req.repo = "IzzyOnDroid";
  g_assert_false (fdroid_install_apk (&env.ctx, &req, g_hash_table_lookup (t, DIARY), NULL, NULL, NULL, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_FAILED);
  g_assert_nonnull (strstr (error->message, "F-Droid"));
  g_assert_nonnull (strstr (error->message, "IzzyOnDroid"));
  env_clear (&env);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/suggested/izzy-real-entry-jar", test_izzy_real_entry_jar);
  g_test_add_func ("/suggested/listed-until-added", test_suggested_listed_disabled_until_added);
  g_test_add_func ("/conflict/verdict", test_other_repo_other_signer_verdict);
  g_test_add_func ("/conflict/install-other-signer", test_install_from_other_repo_other_signer);
  g_test_add_func ("/conflict/install-same-signer", test_install_from_other_repo_same_signer);
  return g_test_run ();
}
