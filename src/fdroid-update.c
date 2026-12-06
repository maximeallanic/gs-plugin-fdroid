#include "fdroid-update.h"

static gboolean
list_contains (const char *const *list, const char *item, gboolean ignore_case)
{
  for (guint i = 0; list != NULL && list[i] != NULL; i++)
    if (ignore_case ? g_ascii_strcasecmp (list[i], item) == 0 : g_str_equal (list[i], item))
      return TRUE;
  return FALSE;
}

/* Names of @now that are not in @before; @before NULL = nothing known. */
static char **
added_names (const char *const *before, const char *const *now)
{
  g_autoptr(GPtrArray) added = g_ptr_array_new_with_free_func (g_free);

  for (guint i = 0; now != NULL && now[i] != NULL; i++)
    {
      if (list_contains (before, now[i], FALSE) || g_ptr_array_find_with_equal_func (added, now[i], g_str_equal, NULL))
        continue;
      g_ptr_array_add (added, g_strdup (now[i]));
    }
  g_ptr_array_add (added, NULL);
  return (char **) g_ptr_array_free (g_steal_pointer (&added), FALSE);
}

FdroidUpdateVerdict
fdroid_update_evaluate (const FdroidInstalled *installed, const FdroidOffer *offer, char ***added_permissions,
                        char ***added_anti_features)
{
  if (g_strcmp0 (installed->repo, FDROID_REPO_LOCAL) == 0)
    return FDROID_UPDATE_HAND_INSTALLED;
  if (g_strcmp0 (installed->repo, offer->repo) != 0)
    {
      g_debug ("%s: installed from repository %s, not taking the update offered by %s", installed->package,
               installed->repo, offer->repo != NULL ? offer->repo : "?");
      /* a recorded signer that the offer does not carry: the two repositories sign this package differently */
      if (installed->signer != NULL && offer->signers != NULL && offer->signers[0] != NULL &&
          !list_contains (offer->signers, installed->signer, TRUE))
        return FDROID_UPDATE_OTHER_REPO_SIGNER;
      return FDROID_UPDATE_OTHER_REPO;
    }
  if (offer->version_code <= installed->version_code)
    return FDROID_UPDATE_NOT_NEWER;

  if (installed->signer == NULL)
    {
      g_debug ("%s: no update offered, no signer was recorded when it was installed", installed->package);
      return FDROID_UPDATE_SIGNER_UNKNOWN;
    }
  if (!list_contains (offer->signers, installed->signer, TRUE))
    {
      g_debug ("%s: no update offered, the new version is signed by a different key than the installed one (%s)",
               installed->package, installed->signer);
      return FDROID_UPDATE_SIGNER_MISMATCH;
    }

  if (added_permissions != NULL)
    *added_permissions = added_names ((const char *const *) installed->permissions, offer->permissions);
  if (added_anti_features != NULL)
    *added_anti_features = added_names ((const char *const *) installed->anti_features, offer->anti_features);
  return FDROID_UPDATE_AVAILABLE;
}
