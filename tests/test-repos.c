#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include "fdroid-repos.h"

#define DEFAULT_FPR "43238D512C1E5EB2D6569F4A3AFBF5523418B82E0A3ED1552770ABB9A9C9CCAB"
#define OTHER_FPR "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"

/* Scratch directories live under the meson build directory, never in /tmp (RAM). */
static char *
make_scratch_dir (void)
{
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_assert_nonnull (base);
  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  g_autofree char *tmpl = g_build_filename (base, "repos-XXXXXX", NULL);
  char *dir = g_mkdtemp (tmpl);
  g_assert_nonnull (dir);
  return g_strdup (dir);
}

static void
test_repos_default_when_missing (void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *path = g_build_filename (dir, "repos.conf", NULL);

  GPtrArray *repos = fdroid_repos_load (path, &error);
  g_assert_no_error (error);
  g_assert_nonnull (repos);
  g_assert_cmpuint (repos->len, ==, 1);
  FdroidRepo *r = g_ptr_array_index (repos, 0);
  g_assert_cmpstr (r->name, ==, "F-Droid");
  g_assert_cmpstr (r->url, ==, "https://f-droid.org/repo");
  g_assert_cmpstr (r->fingerprint, ==, DEFAULT_FPR);
  g_assert_true (r->enabled);
  g_assert_false (r->removable);
  g_ptr_array_unref (repos);
  g_rmdir (dir);
}

static void
test_repos_roundtrip (void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *path = g_build_filename (dir, "sub", "repos.conf", NULL);

  GPtrArray *repos = fdroid_repos_load (path, &error);
  g_assert_no_error (error);
  ((FdroidRepo *) g_ptr_array_index (repos, 0))->enabled = FALSE;

  FdroidRepo *extra = g_new0 (FdroidRepo, 1);
  extra->name = g_strdup ("Guardian Project \xc3\xa9\xe6\x97\xa5");
  extra->url = g_strdup ("https://guardianproject.info/fdroid/repo");
  extra->fingerprint = g_strdup (OTHER_FPR);
  extra->enabled = TRUE;
  extra->removable = TRUE;
  g_ptr_array_add (repos, extra);

  g_assert_true (fdroid_repos_save (path, repos, &error));
  g_assert_no_error (error);
  g_ptr_array_unref (repos);

  repos = fdroid_repos_load (path, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (repos->len, ==, 2);
  FdroidRepo *a = g_ptr_array_index (repos, 0);
  FdroidRepo *b = g_ptr_array_index (repos, 1);
  g_assert_cmpstr (a->url, ==, "https://f-droid.org/repo");
  g_assert_false (a->enabled);
  g_assert_false (a->removable);
  g_assert_cmpstr (b->name, ==, "Guardian Project \xc3\xa9\xe6\x97\xa5");
  g_assert_cmpstr (b->url, ==, "https://guardianproject.info/fdroid/repo");
  g_assert_cmpstr (b->fingerprint, ==, OTHER_FPR);
  g_assert_true (b->enabled);
  g_assert_true (b->removable);
  g_ptr_array_unref (repos);

  g_unlink (path);
  g_autofree char *sub = g_path_get_dirname (path);
  g_rmdir (sub);
  g_rmdir (dir);
}

static void
test_link_fdroidrepos (void)
{
  g_autoptr(GError) error = NULL;
  FdroidRepo *r = fdroid_repo_from_link (
    "fdroidrepos://example.org/fdroid/repo?fingerprint=" OTHER_FPR, &error);
  g_assert_no_error (error);
  g_assert_nonnull (r);
  g_assert_cmpstr (r->url, ==, "https://example.org/fdroid/repo");
  g_assert_cmpstr (r->fingerprint, ==, OTHER_FPR);
  g_assert_cmpstr (r->name, ==, "example.org");
  g_assert_true (r->enabled);
  g_assert_true (r->removable);
  fdroid_repo_free (r);

  r = fdroid_repo_from_link (
    "https://example.org/repo?fingerprint=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", &error);
  g_assert_no_error (error);
  g_assert_cmpstr (r->url, ==, "https://example.org/repo");
  g_assert_cmpstr (r->fingerprint, ==, OTHER_FPR);
  fdroid_repo_free (r);
}

static void
test_link_rejects_http (void)
{
  g_autoptr(GError) error = NULL;
  FdroidRepo *r = fdroid_repo_from_link (
    "http://example.org/repo?fingerprint=" OTHER_FPR, &error);
  g_assert_null (r);
  g_assert_nonnull (error);
  g_clear_error (&error);

  r = fdroid_repo_from_link ("fdroidrepo://example.org/repo?fingerprint=" OTHER_FPR, &error);
  g_assert_null (r);
  g_assert_nonnull (error);
}

static void
test_link_rejects_no_fingerprint (void)
{
  g_autoptr(GError) error = NULL;
  FdroidRepo *r = fdroid_repo_from_link ("https://example.org/repo", &error);
  g_assert_null (r);
  g_assert_nonnull (error);
  g_clear_error (&error);

  r = fdroid_repo_from_link ("https://example.org/repo?fingerprint=XYZ", &error);
  g_assert_null (r);
  g_assert_nonnull (error);
}

/* "local" marks apps installed by hand: no repository may take that name, and
 * one bad group never takes the other repositories down with it. */
static void
test_repos_refuse_name_local (void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *path = g_build_filename (dir, "repos.conf", NULL);
  g_autofree char *conf = g_strdup_printf (
    "[local]\nurl=https://example.org/a\nfingerprint=%s\n\n"          /* name defaults to the group */
    "[x]\nname=local\nurl=https://example.org/b\nfingerprint=%s\n\n"
    "[bad]\nurl=http://example.org/c\nfingerprint=%s\n\n"
    "[good]\nname=Good\nurl=https://example.org/d\nfingerprint=%s\n", OTHER_FPR, OTHER_FPR, OTHER_FPR, OTHER_FPR);
  g_autofree char *link = g_strdup_printf ("https://local/repo?fingerprint=%s", OTHER_FPR);
  GPtrArray *repos;

  g_assert_true (g_file_set_contents (path, conf, -1, &error));
  g_assert_no_error (error);
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Ignoring repository ?local?*");
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Ignoring repository ?x?*");
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Ignoring repository ?bad?*");
  repos = fdroid_repos_load (path, &error);
  g_test_assert_expected_messages ();
  g_assert_no_error (error);
  g_assert_nonnull (repos);
  /* F-Droid and the valid group; no "local" */
  g_assert_cmpuint (repos->len, ==, 2);
  g_assert_cmpstr (((FdroidRepo *) g_ptr_array_index (repos, 0))->name, ==, "F-Droid");
  g_assert_cmpstr (((FdroidRepo *) g_ptr_array_index (repos, 1))->name, ==, "Good");
  g_ptr_array_unref (repos);
  /* adding one from a link is the user-facing path: an error */
  g_assert_null (fdroid_repo_from_link (link, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK);
  g_unlink (path);
  g_rmdir (dir);
}

static char *
read_text (const char *path)
{
  char *text = NULL;
  g_autoptr(GError) error = NULL;

  g_assert_true (g_file_get_contents (path, &text, NULL, &error));
  g_assert_no_error (error);
  return text;
}

/* Two repositories with one name would share an origin and their unique ids would
 * collapse: the first one is kept. */
static void
test_repos_duplicate_name_keeps_first (void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *path = g_build_filename (dir, "repos.conf", NULL);
  g_autofree char *conf = g_strdup_printf (
    "[a]\nname=Same\nurl=https://example.org/a\nfingerprint=%s\n\n"
    "[b]\nname=Same\nurl=https://example.org/b\nfingerprint=%s\n\n"
    "[c]\nname=Other\nurl=https://EXAMPLE.org/a/\nfingerprint=%s\n", OTHER_FPR, OTHER_FPR, OTHER_FPR);
  GPtrArray *repos;

  g_assert_true (g_file_set_contents (path, conf, -1, &error));
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Ignoring repository ?b?*");
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Ignoring repository ?c?*");
  repos = fdroid_repos_load (path, &error);
  g_test_assert_expected_messages ();
  g_assert_no_error (error);
  g_assert_cmpuint (repos->len, ==, 2);
  g_assert_cmpstr (((FdroidRepo *) g_ptr_array_index (repos, 1))->url, ==, "https://example.org/a");
  g_ptr_array_unref (repos);
  g_unlink (path);
  g_rmdir (dir);
}

/* A group that is skipped is the user's text: saving never drops it. */
static void
test_repos_invalid_group_survives_save (void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *path = g_build_filename (dir, "repos.conf", NULL);
  g_autofree char *conf = g_strdup_printf (
    "# my repositories\n[broken]\nurl=http://example.org/c\nfingerprint=nothex\nnote=keep me\n\n"
    "[dup]\nname=F-Droid\nurl=https://example.org/d\nfingerprint=%s\n\n"
    "[good]\nname=Good\nurl=https://example.org/e\nfingerprint=%s\n", OTHER_FPR, OTHER_FPR);
  g_autofree char *saved = NULL;
  GPtrArray *repos;

  g_assert_true (g_file_set_contents (path, conf, -1, &error));
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Ignoring repository ?broken?*");
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Ignoring repository ?dup?*");
  repos = fdroid_repos_load (path, &error);
  g_test_assert_expected_messages ();
  g_assert_cmpuint (repos->len, ==, 2);
  ((FdroidRepo *) g_ptr_array_index (repos, 1))->enabled = FALSE;
  g_assert_true (fdroid_repos_save (path, repos, &error));
  g_assert_no_error (error);
  saved = read_text (path);
  g_assert_nonnull (strstr (saved, "[broken]"));
  g_assert_nonnull (strstr (saved, "fingerprint=nothex"));
  g_assert_nonnull (strstr (saved, "note=keep me"));
  g_assert_nonnull (strstr (saved, "[dup]"));
  g_assert_nonnull (strstr (saved, "# my repositories"));
  /* and removing a repository removes only its own group */
  g_ptr_array_remove_index (repos, 1);
  g_assert_true (fdroid_repos_save (path, repos, &error));
  g_assert_no_error (error);
  g_clear_pointer (&saved, g_free);
  saved = read_text (path);
  g_assert_null (strstr (saved, "[good]"));
  g_assert_nonnull (strstr (saved, "[broken]"));
  g_ptr_array_unref (repos);
  g_unlink (path);
  g_rmdir (dir);
}

/* Names come from untrusted links: no control character, whatever the script. */
static void
test_repos_name_rules (void)
{
  g_autoptr(GError) error = NULL;
  const char *bad[] = { "bad\nname", "bad\tname", "bad\x7f" "name", "", "   ", "line\xe2\x80\xa8sep", "local",
                        "a\xe2\x80\xae" "b",           /* RLO U+202E */
                        "a\xe2\x81\xa6" "b",           /* LRI U+2066 */
                        "a\xd8\x9c" "b",               /* ALM U+061C */
                        "\xe3\x80\x80" "name",         /* leading ideographic space U+3000 */
                        "name\xe3\x80\x80",            /* trailing */
                        " name",
                        "a\xf3\xa0\x80\x80" "b",     /* unassigned U+E0000 */
                        NULL };
  const char *good[] = { "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", /* Japanese */
                         "\xd9\x85\xd8\xb3\xd8\xaa\xd9\x88\xd8\xaf\xd8\xb9", /* Arabic */
                         "\xd0\xa0\xd0\xb5\xd0\xbf\xd0\xbe", /* Cyrillic */
                         "Guardian Project",
                         "\xd9\x85\xdb\x8c\xe2\x80\x8c\xd8\xae\xd9\x88\xd8\xa7\xd9\x87\xd9\x85", /* Persian with ZWNJ */
                         NULL };

  for (guint i = 0; bad[i] != NULL; i++)
    {
      g_assert_false (fdroid_repo_name_is_valid (bad[i], &error));
      g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME);
      g_clear_error (&error);
    }
  for (guint i = 0; good[i] != NULL; i++)
    {
      g_assert_true (fdroid_repo_name_is_valid (good[i], &error));
      g_assert_no_error (error);
    }
  g_assert_null (fdroid_repo_new ("bad\nname", "https://example.org/r", OTHER_FPR, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME);
}

static void
test_repos_non_latin_name_roundtrip (void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *path = g_build_filename (dir, "repos.conf", NULL);
  GPtrArray *repos = fdroid_repos_load (path, &error);
  FdroidRepo *jp = fdroid_repo_new ("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", "https://example.org/jp", OTHER_FPR, &error);

  g_assert_no_error (error);
  g_assert_nonnull (jp);
  g_ptr_array_add (repos, jp);
  g_assert_true (fdroid_repos_save (path, repos, &error));
  g_ptr_array_unref (repos);
  repos = fdroid_repos_load (path, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (repos->len, ==, 2);
  g_assert_cmpstr (((FdroidRepo *) g_ptr_array_index (repos, 1))->name, ==, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e");
  g_ptr_array_unref (repos);
  g_unlink (path);
  g_rmdir (dir);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/repos/default_when_missing", test_repos_default_when_missing);
  g_test_add_func ("/repos/roundtrip", test_repos_roundtrip);
  g_test_add_func ("/repos/link_fdroidrepos", test_link_fdroidrepos);
  g_test_add_func ("/repos/link_rejects_http", test_link_rejects_http);
  g_test_add_func ("/repos/link_rejects_no_fingerprint", test_link_rejects_no_fingerprint);
  g_test_add_func ("/repos/refuse_name_local", test_repos_refuse_name_local);
  g_test_add_func ("/repos/duplicate_name_keeps_first", test_repos_duplicate_name_keeps_first);
  g_test_add_func ("/repos/invalid_group_survives_save", test_repos_invalid_group_survives_save);
  g_test_add_func ("/repos/name_rules", test_repos_name_rules);
  g_test_add_func ("/repos/non_latin_name_roundtrip", test_repos_non_latin_name_roundtrip);
  return g_test_run ();
}
