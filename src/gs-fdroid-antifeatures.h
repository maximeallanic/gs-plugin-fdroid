#pragma once

#include <gnome-software.h>

G_BEGIN_DECLS

/*
 * Anti-features of a catalogue component (its fdroid::anti-features), shown
 * and applied on @app:
 *  - GNOME Software 51 has no field for them. The details page shows the
 *    description, so, when the description was asked for, a short "anti-features"
 *    section is appended to it, in the user's language (fdroid_antifeature_label ()).
 *  - The ones that mean the same as an OARS attribute raise the app's content
 *    rating (table in fdroid-antifeatures.h), so that parental controls apply.
 * Nothing is hidden because of an anti-feature.
 */
void gs_fdroid_antifeatures_apply (GsApp *app, XbNode *component, GsPluginRefineRequireFlags require_flags);

/*
 * Markup (already escaped: GNOME Software shows descriptions and update details
 * with gtk_label_set_markup ()) describing anti-feature @name of @component:
 * the repository's own text in the user's language (the silo is compiled for the
 * user's locales, with the fallback GNOME Software uses for its other localized
 * fields), then the version's reason or, failing that, the repository's
 * description. Only when the repository has no name for it does the plugin's
 * translated label (fdroid_antifeature_label ()) stand in.
 */
char *gs_fdroid_antifeature_markup (XbNode *component, const char *name);

G_END_DECLS
