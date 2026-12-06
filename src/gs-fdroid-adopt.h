#pragma once

#include <xmlb.h>

#include "fdroid-state.h"

G_BEGIN_DECLS

/*
 * Adopts the hand-installed entries of @installed (from fdroid_state_scan ())
 * that a catalogue of @silo published: an APK in ATL whose SHA-256 is the
 * fdroid::apk-sha256 of a component with its package name is that very
 * release, whoever installed it (typically the F-Droid client running in ATL).
 * Its state is recorded in @state_path as if the plugin had installed it, so
 * that the catalogue page shows it installed, removable and updatable, and the
 * entry in @installed is replaced. An APK that matches no catalogue release
 * stays hand-installed: nothing else tells its version reliably.
 *
 * Hashes are remembered per path and file state (inode, size, mtime and
 * ctime to the nanosecond), so each APK is read once and a rewritten file is
 * read again. A match that cannot be recorded (unwritable state file) is
 * logged and the app stays hand-installed; FALSE (with @error) is only for a
 * failure of the catalogue query.
 */
gboolean gs_fdroid_adopt_hand_installed (XbSilo *silo, const char *atl_data_base, const char *state_path,
                                         GHashTable *installed, GError **error);

G_END_DECLS
