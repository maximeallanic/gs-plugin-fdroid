#pragma once

#include <glib.h>
#include "fdroid-error.h"

G_BEGIN_DECLS

typedef struct {
  char *name;   /* path relative to the repository, e.g. "/index-v2.json" */
  char *sha256; /* lower-case hex */
  guint64 size;
} FdroidFileRef;

typedef struct {
  char *index_name;
  char *index_sha256;
  guint64 index_size;
  gint64 timestamp;
  GHashTable *diffs; /* "timestamp" (string) -> FdroidFileRef* */
} FdroidEntry;

void fdroid_file_ref_free (FdroidFileRef *ref);
void fdroid_entry_free (FdroidEntry *entry);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (FdroidEntry, fdroid_entry_free)

/* Verify a signed entry.jar and return its parsed entry.json, or NULL with
 * @error set. The signer certificate's SHA-256 must equal @fingerprint (hex,
 * any case); the PKCS#7 signature must cover the META-INF signature file (.SF), which must carry
 * the digest of MANIFEST.MF, which must carry the digest of entry.json. */
FdroidEntry *fdroid_entry_verify (GBytes *jar, const char *fingerprint, GError **error);

/* Parse and type-check an entry.json document. It does NOT authenticate
 * anything: only call it on data that fdroid_entry_verify () has checked
 * (exposed for tests). Hashes come back lower-case. */
FdroidEntry *fdroid_entry_parse_json (GBytes *json, GError **error);

G_END_DECLS
