#include "fdroid-suggested.h"

#include <glib/gi18n.h>

typedef struct {
  const char *name;
  const char *url;
  const char *fingerprint;
  const char *summary;
} Suggested;

static const Suggested suggestions[] = {
  /* Fingerprint: SHA-256 of the signer certificate in https://apt.izzysoft.de/fdroid/repo/entry.jar, read with openssl
   * on 2026-11-25 and equal to the one the repository publishes. */
  { "IzzyOnDroid", "https://apt.izzysoft.de/fdroid/repo",
    "3BF0D6ABFEAE2F401707B6D966BE743BF0EEE49C2561B9BA39073711F628937A",
    N_("More free Android apps than F-Droid, taken from the developers' own releases. Some apps are also in "
       "F-Droid, signed with another key: the two versions do not replace each other.") },
};

GPtrArray *
fdroid_suggested_missing (GPtrArray *repos)
{
  GPtrArray *out = g_ptr_array_new_with_free_func ((GDestroyNotify) fdroid_repo_free);

  for (guint i = 0; i < G_N_ELEMENTS (suggestions); i++)
    {
      g_autoptr(FdroidRepo) repo = fdroid_repo_new (suggestions[i].name, suggestions[i].url,
                                                    suggestions[i].fingerprint, NULL);

      if (repo == NULL || fdroid_repos_find_conflict (repos, repo) != NULL)
        continue;
      repo->enabled = FALSE;
      g_ptr_array_add (out, g_steal_pointer (&repo));
    }
  return out;
}

FdroidRepo *
fdroid_suggested_find (const char *url, const char *fingerprint)
{
  for (guint i = 0; i < G_N_ELEMENTS (suggestions); i++)
    if (fdroid_repo_urls_equal (suggestions[i].url, url) &&
        g_ascii_strcasecmp (suggestions[i].fingerprint, fingerprint) == 0)
      return fdroid_repo_new (suggestions[i].name, suggestions[i].url, suggestions[i].fingerprint, NULL);
  return NULL;
}

const char *
fdroid_suggested_summary (const char *url)
{
  for (guint i = 0; i < G_N_ELEMENTS (suggestions); i++)
    if (fdroid_repo_urls_equal (suggestions[i].url, url))
      return _(suggestions[i].summary);
  return NULL;
}

gboolean
fdroid_suggested_is_pending (GPtrArray *repos, const char *url, const char *fingerprint)
{
  g_autoptr(FdroidRepo) suggested = fdroid_suggested_find (url, fingerprint);

  return suggested != NULL && fdroid_repos_find_by_url (repos, url) == NULL;
}
