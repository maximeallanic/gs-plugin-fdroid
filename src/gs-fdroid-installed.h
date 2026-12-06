#pragma once

#include <gnome-software.h>
#include "fdroid-state.h"

G_BEGIN_DECLS

/*
 * Applies what the installed-state scan says about @app:
 *  - GS_APP_STATE_INSTALLED;
 *  - GS_APP_STATE_UPDATABLE_LIVE when a catalogue entry is an update for the
 *    installed version (fdroid_update_evaluate ()), with the update version,
 *    the permissions it adds, and an update description that lists what it
 *    adds. An update that adds an Android permission or an anti-feature also
 *    gets GS_APP_QUIRK_NEW_PERMISSIONS, which makes GNOME Software wait for the
 *    user's click instead of applying it automatically.
 * The installed version's name is set from the state when it is known.
 */
gboolean gs_fdroid_installed_apply (GsApp *app, XbSilo *silo, const FdroidInstalled *installed, GError **error);

/* GsAppPermissions flags for an Android permission, GS_APP_PERMISSIONS_FLAGS_NONE
 * when none of them means the same (the full name is still listed in the update
 * description). */
GsAppPermissionsFlags gs_fdroid_android_permission_flags (const char *permission);

/* The ';'-separated list in the custom value @key of a catalogue @component
 * (fdroid::signer, fdroid::permissions, fdroid::anti-features), without empty
 * entries; an absent key is the empty list. NULL-terminated, g_strfreev (). */
char **gs_fdroid_component_list (XbNode *component, const char *key);

G_END_DECLS
