#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

/* @repo_anti_features is the index's repo.antiFeatures (or NULL): the localized
 * names and descriptions of the anti-features, written beside the version's own
 * localized reasons as <fdroid-anti-feature> elements, every locale kept.
 *
 * Appends the AppStream <component> of one index v2 package to @xml.
 * *written is FALSE (and nothing is appended) when the package has no complete
 * version that runs here (nativecode empty or containing x86_64); the highest
 * runnable versionCode wins (ruling R8, index v2 has no suggestedVersionCode). A malformed package is an error. */
gboolean fdroid_component_append (GString *xml,
                                  const char *package_id,
                                  JsonObject *package,
                                  const char *repo_name,
                                  const char *repo_url,
                                  JsonObject *repo_anti_features,
                                  gboolean *written,
                                  GError **error);

G_END_DECLS
