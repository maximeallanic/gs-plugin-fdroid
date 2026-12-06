/*
 * Signer extraction from the APK Signing Block (APK Signature Scheme v2/v3).
 *
 * Layout, from the end of the file:
 *   ZIP end of central directory record (EOCD), 22 bytes + comment
 *   ZIP central directory                       <- EOCD.cd_offset
 *   APK Signing Block:
 *     u64 size            (bytes after this field)
 *     pairs: u64 length, u32 id, value[length - 4]
 *     u64 size            (must equal the first copy)
 *     "APK Sig Block 42"
 *   ZIP local entries
 * https://source.android.com/docs/security/features/apksigning/v2
 */
#include "fdroid-apk.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib/gi18n-lib.h>
#include <glib/gstdio.h>

#include "fdroid-error.h"

#define EOCD_SIGNATURE 0x06054b50u
#define EOCD_MIN_SIZE 22u
#define EOCD_MAX_COMMENT 65535u
#define BLOCK_FOOTER_SIZE 24u /* trailing u64 size + 16-byte magic */
#define BLOCK_MAGIC "APK Sig Block 42"
#define BLOCK_MAGIC_LEN 16u
#define ID_V2 0x7109871au
#define ID_V3 0xf05368c0u
/* A signing block holds a few certificates; refuse values that would need a
 * large allocation on the strength of attacker-supplied lengths. */
#define MAX_SCHEME_VALUE (16u * 1024u * 1024u)

typedef struct {
  const guint8 *p;
  gsize len;
} Cursor;

static guint32
get_u32 (const guint8 *b)
{
  return (guint32) b[0] | ((guint32) b[1] << 8) | ((guint32) b[2] << 16) | ((guint32) b[3] << 24);
}

static guint64
get_u64 (const guint8 *b)
{
  return (guint64) get_u32 (b) | ((guint64) get_u32 (b + 4) << 32);
}

static gboolean
read_at (int fd, guint8 *buf, gsize len, guint64 offset, const char *path, GError **error)
{
  gsize done = 0;
  while (done < len)
    {
      ssize_t n = pread (fd, buf + done, len - done, (off_t) (offset + done));
      if (n < 0 && errno == EINTR)
        continue;
      if (n < 0)
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED,
                       _("Cannot read %s: %s"), path, g_strerror (errno));
          return FALSE;
        }
      if (n == 0)
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
                       _("%s is truncated"), path);
          return FALSE;
        }
      done += (gsize) n;
    }
  return TRUE;
}

/* Finds the EOCD and returns the central directory offset. */
static gboolean
find_central_directory (int fd, guint64 size, const char *path, guint64 *cd_offset, GError **error)
{
  if (size < EOCD_MIN_SIZE)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
                   _("%s is not an APK: it is too small to be a ZIP archive"), path);
      return FALSE;
    }
  gsize tail_len = (gsize) MIN (size, (guint64) EOCD_MIN_SIZE + EOCD_MAX_COMMENT);
  guint64 tail_start = size - tail_len;
  g_autofree guint8 *tail = g_malloc (tail_len);
  if (!read_at (fd, tail, tail_len, tail_start, path, error))
    return FALSE;

  for (gsize i = tail_len - EOCD_MIN_SIZE + 1; i-- > 0;)
    {
      if (get_u32 (tail + i) != EOCD_SIGNATURE)
        continue;
      guint16 comment_len = (guint16) (tail[i + 20] | (tail[i + 21] << 8));
      if ((guint64) i + EOCD_MIN_SIZE + comment_len != tail_len)
        continue;

      guint32 cd_size = get_u32 (tail + i + 12);
      guint32 cd_off = get_u32 (tail + i + 16);
      guint64 eocd_pos = tail_start + i;
      if (cd_size == 0xffffffffu || cd_off == 0xffffffffu)
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
                       _("%s uses ZIP64, which APK signing does not support"), path);
          return FALSE;
        }
      if ((guint64) cd_off + cd_size > eocd_pos)
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
                       _("%s has a central directory that does not fit in the file"), path);
          return FALSE;
        }
      *cd_offset = cd_off;
      return TRUE;
    }
  g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
               _("%s is not an APK: no ZIP end-of-directory record"), path);
  return FALSE;
}

typedef struct {
  guint64 value_offset[2]; /* v3, v2; valid when value_len[i] > 0 */
  gsize value_len[2];
  gboolean seen[2];
} SchemePairs;

static gboolean
scheme_index (guint32 id, int *index)
{
  if (id == ID_V3)
    *index = 0;
  else if (id == ID_V2)
    *index = 1;
  else
    return FALSE;
  return TRUE;
}

/* Locates the v2 and v3 values; returns FALSE with NOT_SIGNED when the file
 * has no signing block and MALFORMED when the block is inconsistent. */
static gboolean
locate_scheme_pairs (int fd, guint64 cd_offset, const char *path, SchemePairs *out, GError **error)
{
  guint8 footer[BLOCK_FOOTER_SIZE];

  /* Smallest possible block: size field + footer. */
  if (cd_offset < 8 + BLOCK_FOOTER_SIZE)
    goto not_signed;
  if (!read_at (fd, footer, sizeof footer, cd_offset - BLOCK_FOOTER_SIZE, path, error))
    return FALSE;
  if (memcmp (footer + 8, BLOCK_MAGIC, BLOCK_MAGIC_LEN) != 0)
    goto not_signed;

  guint64 block_size = get_u64 (footer);
  /* block_size counts everything after the leading size field. */
  if (block_size < BLOCK_FOOTER_SIZE || block_size > cd_offset - 8)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
                   _("%s has an APK Signing Block with an impossible size"), path);
      return FALSE;
    }
  guint64 block_start = cd_offset - 8 - block_size;
  guint8 head[8];
  if (!read_at (fd, head, sizeof head, block_start, path, error))
    return FALSE;
  if (get_u64 (head) != block_size)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
                   _("%s has an APK Signing Block whose two size fields differ"), path);
      return FALSE;
    }

  guint64 pos = block_start + 8;
  guint64 end = cd_offset - BLOCK_FOOTER_SIZE;
  while (pos < end)
    {
      guint8 ph[12];
      if (end - pos < 12)
        goto bad_pair;
      if (!read_at (fd, ph, sizeof ph, pos, path, error))
        return FALSE;
      guint64 pair_len = get_u64 (ph);
      if (pair_len < 4 || pair_len > end - pos - 8)
        goto bad_pair;
      int idx;
      if (scheme_index (get_u32 (ph + 8), &idx))
        {
          guint64 value_len = pair_len - 4;
          if (out->seen[idx] || value_len > MAX_SCHEME_VALUE)
            goto bad_pair;
          out->seen[idx] = TRUE;
          out->value_offset[idx] = pos + 12;
          out->value_len[idx] = (gsize) value_len;
        }
      pos += 8 + pair_len;
    }
  if (pos != end)
    goto bad_pair;
  return TRUE;

bad_pair:
  g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
               _("%s has an APK Signing Block with a malformed entry"), path);
  return FALSE;
not_signed:
  g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_NOT_SIGNED,
               _("%s has no APK Signature Scheme v2 or v3 signature (JAR-only signing is not accepted)"), path);
  return FALSE;
}

static gboolean
cursor_prefixed (Cursor *c, Cursor *sub)
{
  if (c->len < 4)
    return FALSE;
  guint32 n = get_u32 (c->p);
  if (n > c->len - 4)
    return FALSE;
  sub->p = c->p + 4;
  sub->len = n;
  c->p += 4 + (gsize) n;
  c->len -= 4 + (gsize) n;
  return TRUE;
}

/* The first certificate of the first signer. Both schemes start a signer with
 * signed data = digests, certificates, ... so one walk serves v2 and v3. */
static gboolean
first_certificate (const guint8 *value, gsize len, Cursor *cert)
{
  Cursor all = { value, len }, signers, signer, signed_data, digests, certs;
  return cursor_prefixed (&all, &signers)
         && cursor_prefixed (&signers, &signer)
         && cursor_prefixed (&signer, &signed_data)
         && cursor_prefixed (&signed_data, &digests)
         && cursor_prefixed (&signed_data, &certs)
         && cursor_prefixed (&certs, cert)
         && cert->len > 0;
}

static char *
scheme_certificate_sha256 (int fd, const SchemePairs *pairs, int idx, const char *scheme,
                           const char *path, GError **error)
{
  g_autofree guint8 *value = g_malloc (MAX (pairs->value_len[idx], 1));
  if (!read_at (fd, value, pairs->value_len[idx], pairs->value_offset[idx], path, error))
    return NULL;
  Cursor cert;
  if (!first_certificate (value, pairs->value_len[idx], &cert))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED,
                   _("%s has a malformed %s signer or no certificate in it"), path, scheme);
      return NULL;
    }
  return g_compute_checksum_for_data (G_CHECKSUM_SHA256, cert.p, cert.len);
}

char *
fdroid_apk_signer_sha256 (const char *apk_path, GError **error)
{
  g_return_val_if_fail (apk_path != NULL, NULL);
  g_return_val_if_fail (error == NULL || *error == NULL, NULL);

  int fd = g_open (apk_path, O_RDONLY | O_CLOEXEC, 0);
  if (fd < 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED,
                   _("Cannot open %s: %s"), apk_path, g_strerror (errno));
      return NULL;
    }
  struct stat st;
  if (fstat (fd, &st) != 0 || !S_ISREG (st.st_mode) || st.st_size < 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED,
                   _("%s is not a regular file"), apk_path);
      close (fd);
      return NULL;
    }

  g_autofree char *v3 = NULL;
  g_autofree char *v2 = NULL;
  char *result = NULL;
  guint64 cd_offset = 0;
  SchemePairs pairs = { { 0 }, { 0 }, { FALSE } };

  if (!find_central_directory (fd, (guint64) st.st_size, apk_path, &cd_offset, error)
      || !locate_scheme_pairs (fd, cd_offset, apk_path, &pairs, error))
    goto out;
  if (!pairs.seen[0] && !pairs.seen[1])
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_NOT_SIGNED,
                   _("%s has an APK Signing Block but no v2 or v3 signature in it"), apk_path);
      goto out;
    }
  if (pairs.seen[0]
      && (v3 = scheme_certificate_sha256 (fd, &pairs, 0, "v3", apk_path, error)) == NULL)
    goto out;
  if (pairs.seen[1]
      && (v2 = scheme_certificate_sha256 (fd, &pairs, 1, "v2", apk_path, error)) == NULL)
    goto out;
  /* fdroidserver prefers v3 and refuses an APK whose v2 and v3 certificates differ. */
  if (v3 && v2 && g_strcmp0 (v3, v2) != 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIGNATURE,
                   _("%s has different signing certificates in its v2 and v3 signatures"), apk_path);
      goto out;
    }
  result = g_strdup (v3 ? v3 : v2);

out:
  close (fd);
  return result;
}
