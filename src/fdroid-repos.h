#pragma once

#include <glib.h>
#include "fdroid-error.h"

G_BEGIN_DECLS

#define FDROID_DEFAULT_REPO_NAME "F-Droid"
#define FDROID_DEFAULT_REPO_URL "https://f-droid.org/repo"
#define FDROID_DEFAULT_REPO_FINGERPRINT \
  "43238D512C1E5EB2D6569F4A3AFBF5523418B82E0A3ED1552770ABB9A9C9CCAB"

/* Origin label of an app that was put into ATL by hand: no repository may use
 * this name, so that an installed app can never be mistaken for one that a
 * repository installed (fdroid_repo_from_link () refuses it with an error; fdroid_repos_load () skips
 * such a group with a warning, as it does any invalid group). */
#define FDROID_REPO_NAME_LOCAL "local"

/* A repository name is display data and the origin of its apps. It comes from
 * a link or a file the user did not write, so it is checked, in any script. */
#define FDROID_REPO_NAME_MAX_CHARS 128

typedef struct {
  char *name;
  char *url;
  char *fingerprint; /* 64 upper-case hex characters, SHA-256 of the signer certificate */
  gboolean enabled;
  gboolean removable;
  char *source_group; /* group of repos.conf this was read from, NULL when not saved yet */
} FdroidRepo;

void fdroid_repo_free (FdroidRepo *repo);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (FdroidRepo, fdroid_repo_free)

/* A name is valid when it is UTF-8, 1..FDROID_REPO_NAME_MAX_CHARS characters,
 * not only white space, free of control characters and line or paragraph
 * separators, and not FDROID_REPO_NAME_LOCAL. No other rule: any script goes. */
gboolean fdroid_repo_name_is_valid (const char *name, GError **error);

gboolean fdroid_fingerprint_is_valid (const char *fingerprint); /* 64 hexadecimal digits */

/* A new enabled, removable repository; every field is checked (valid name, https
 * url, 64-digit fingerprint). The url loses its trailing slashes. */
FdroidRepo *fdroid_repo_new (const char *name, const char *url, const char *fingerprint, GError **error);
FdroidRepo *fdroid_repo_copy (const FdroidRepo *repo);
GPtrArray *fdroid_repos_copy (GPtrArray *repos);

/* Whether two URLs name the same repository (scheme and host are not case
 * sensitive, trailing slashes do not count). */
gboolean fdroid_repo_urls_equal (const char *a, const char *b);

/* The repository in @repos that @candidate may not coexist with (same name:
 * their unique ids would collapse; or same URL), or NULL. */
const FdroidRepo *fdroid_repos_find_conflict (GPtrArray *repos, const FdroidRepo *candidate);
const FdroidRepo *fdroid_repos_find_by_url (GPtrArray *repos, const char *url);

/* Array of FdroidRepo*, freed with fdroid_repo_free. A group that is invalid
 * (bad url or fingerprint, bad or reserved name, a name or url already taken
 * by an earlier group) is skipped with a g_warning; only an unreadable file is
 * an error. The default repository is always present (first, and it wins any
 * name clash); a missing file yields only that one. */
GPtrArray *fdroid_repos_load (const char *path, GError **error);

/* Writes @repos into the file atomically. What the file holds and @repos do not
 * describe is kept as it is: a group that load skipped, comments, unknown keys.
 * A repository that load accepted and @repos no longer holds loses its group.
 * Sets source_group of the repositories that had none. An unreadable file is
 * an error, never overwritten. */
gboolean fdroid_repos_save (const char *path, GPtrArray *repos, GError **error);

/* fdroidrepos://host/path?fingerprint=HEX or https://host/path?fingerprint=HEX */
FdroidRepo *fdroid_repo_from_link (const char *link, GError **error);

G_END_DECLS
