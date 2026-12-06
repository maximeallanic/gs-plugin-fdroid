#pragma once

#include <glib.h>
#include "fdroid-state.h"

G_BEGIN_DECLS

/* What a catalogue entry offers (all borrowed, lists NULL-terminated). */
typedef struct {
  const char *repo;
  gint64 version_code;
  const char *const *signers;       /* lowercase hex SHA-256 of every accepted signing certificate */
  const char *const *permissions;
  const char *const *anti_features;
} FdroidOffer;

typedef enum {
  FDROID_UPDATE_HAND_INSTALLED,     /* put into ATL by hand: never updated */
  FDROID_UPDATE_NOT_NEWER,          /* the offer is not newer than what is installed */
  FDROID_UPDATE_OTHER_REPO,         /* installed from another repository, which keeps supplying updates */
  FDROID_UPDATE_OTHER_REPO_SIGNER,  /* same, and the offer is signed by another key: the two builds cannot replace
                                       each other (a package that two repositories sign differently) */
  FDROID_UPDATE_SIGNER_UNKNOWN,     /* no signer was recorded when it was installed */
  FDROID_UPDATE_SIGNER_MISMATCH,    /* the new version is signed by none of the recorded signer's keys */
  FDROID_UPDATE_AVAILABLE,
} FdroidUpdateVerdict;

/*
 * Decides whether @offer is an update for @installed (rulings R2, R11 and
 * "the repository that installed it keeps supplying its updates"):
 *  - a hand-installed app (FDROID_REPO_LOCAL) is never updated;
 *  - an app installed from a repository only takes updates from that one (the
 *    verdict says whether the other repository would also sign with another key);
 *  - the offered versionCode must be higher;
 *  - the recorded signer must be one of the offer's signers.
 * A g_debug says why when it is not.
 *
 * With FDROID_UPDATE_AVAILABLE, @added_permissions and @added_anti_features
 * (when not NULL) receive the names the offer declares that the installed
 * version did not (NULL-terminated, free with g_strfreev). A list the
 * installed entry does not know counts as empty, so that nothing is ever
 * applied silently on the strength of missing information.
 */
FdroidUpdateVerdict fdroid_update_evaluate (const FdroidInstalled *installed, const FdroidOffer *offer,
                                            char ***added_permissions, char ***added_anti_features);

G_END_DECLS
