#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* Appends the freedesktop categories matching one F-Droid category to @out
 * (a GPtrArray of static strings), a main category first, skipping those
 * already present. Returns FALSE, adding nothing, for an unknown category. */
gboolean fdroid_categories_map (const char *fdroid_category, GPtrArray *out);

/* Adds "Utility" when none of the app's categories was known, so that every
 * app gets a main category. */
void fdroid_categories_fallback (GPtrArray *out);

G_END_DECLS
