#pragma once

#include <glib.h>

G_BEGIN_DECLS

/*
 * Returns the lowercase hex SHA-256 (no separators) of the DER signing
 * certificate of an APK, or NULL with @error set.
 *
 * The value is what fdroidserver publishes as signer.sha256 in index-v2:
 * it reads the APK Signing Block, prefers the v3 block over the v2 block,
 * takes the first certificate of the first signer, and hashes its DER bytes.
 * A v1-only (JAR) or unsigned APK is refused with FDROID_ERROR_APK_NOT_SIGNED;
 * a structurally invalid file with FDROID_ERROR_APK_MALFORMED.
 *
 * The input is untrusted: only the ZIP end record, the signing block pair
 * headers and the one v2/v3 pair are read, every offset and length being
 * checked against the file size.
 */
char *fdroid_apk_signer_sha256 (const char *apk_path, GError **error);

G_END_DECLS
