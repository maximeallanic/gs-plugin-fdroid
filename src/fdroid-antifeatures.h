#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* User-facing, translated one-line description of an F-Droid anti-feature
 * (the key of the index's antiFeatures object, as carried by the catalogue's
 * fdroid::anti-features). A name this table does not know is returned as is,
 * so a newer index never shows an empty line. The index's own per-language
 * descriptions are not in the catalogue. */
const char *fdroid_antifeature_label (const char *name);

/*
 * OARS 1.1 content attribute that carries the same meaning as an
 * anti-feature, so that GNOME Software's parental controls apply. Only
 * attributes that really mean the same thing are mapped:
 *
 *   NSFW      sex-nudity        intense    F-Droid: "contains content that is not
 *                                           suitable for all audiences"; the worst
 *                                           case is assumed because the index does
 *                                           not say what kind (also written by the
 *                                           catalogue converter)
 *   Ads       money-advertising moderate   the app shows adverts for specific
 *                                           brands and products
 *   Tracking  social-info       moderate   "sharing user information with 3rd
 *                                           parties"
 *
 * Every other anti-feature (NonFree*, UpstreamNonFree, NoSourceSince,
 * KnownVuln, ...) is about licensing or maintenance, has no OARS equivalent
 * and is left out. Nothing is ever hidden because of an anti-feature.
 *
 * Returns FALSE when @name has no OARS equivalent.
 */
gboolean fdroid_antifeature_oars (const char *name, const char **attribute_id, const char **value);

G_END_DECLS
