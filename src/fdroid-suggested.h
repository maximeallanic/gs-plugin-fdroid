#pragma once

#include <glib.h>
#include "fdroid-repos.h"

G_BEGIN_DECLS

/*
 * Repositories offered to the user without being configured: listed in the
 * Repositories dialog as available, one click away from being added. Nothing is
 * fetched or trusted until then; enabling one adds it like any repository, so
 * its entry.jar is verified against the fingerprint below first.
 *
 * Only repositories whose fingerprint was read out of their published entry.jar
 * belong here (tests/test-entry.c checks IzzyOnDroid's against a copy of it).
 */

/* The suggested repositories that @repos does not hold yet (same address) and
 * that do not clash with a name already taken. Array of FdroidRepo*, disabled,
 * freed with fdroid_repo_free. */
GPtrArray *fdroid_suggested_missing (GPtrArray *repos);

/* The suggested repository with this address and fingerprint (any case), or
 * NULL: what ENABLE may add on its own, as opposed to a link the user pasted. */
FdroidRepo *fdroid_suggested_find (const char *url, const char *fingerprint);

/* Whether @url and @fingerprint name a suggested repository that @repos does not hold: nothing to remove
 * or disable, it stays on offer. */
gboolean fdroid_suggested_is_pending (GPtrArray *repos, const char *url, const char *fingerprint);

/* Short translated description of the suggested repository at @url, or NULL. */
const char *fdroid_suggested_summary (const char *url);

G_END_DECLS
