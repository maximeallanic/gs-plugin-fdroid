#pragma once

/* Builders for crafted APK-shaped byte strings used by test-apk.c. */
#include <string.h>
#include <glib.h>

#define ID_V2 0x7109871au
#define ID_V3 0xf05368c0u
#define ID_OTHER 0x42726577u /* verity padding block, ignored by the parser */

/* Little-endian writers for crafted inputs. */
static inline void
put_u32 (GByteArray *a, guint32 v)
{
  for (int i = 0; i < 4; i++)
    {
      guint8 b = (v >> (8 * i)) & 0xff;
      g_byte_array_append (a, &b, 1);
    }
}

static inline void
put_u64 (GByteArray *a, guint64 v)
{
  for (int i = 0; i < 8; i++)
    {
      guint8 b = (v >> (8 * i)) & 0xff;
      g_byte_array_append (a, &b, 1);
    }
}

static inline void
put_bytes (GByteArray *a, const GByteArray *b)
{
  g_byte_array_append (a, b->data, b->len);
}

static inline void
put_prefixed (GByteArray *a, const GByteArray *b)
{
  put_u32 (a, b->len);
  put_bytes (a, b);
}

/* One signer: signed data = digests, certificates, attributes. */
static inline GByteArray *
make_signer (const char **certs, guint n_certs)
{
  g_autoptr(GByteArray) cert_seq = g_byte_array_new ();
  for (guint i = 0; i < n_certs; i++)
    {
      g_autoptr(GByteArray) c = g_byte_array_new ();
      g_byte_array_append (c, (const guint8 *) certs[i], strlen (certs[i]));
      put_prefixed (cert_seq, c);
    }
  g_autoptr(GByteArray) digests = g_byte_array_new ();
  g_autoptr(GByteArray) attrs = g_byte_array_new ();
  g_autoptr(GByteArray) signed_data = g_byte_array_new ();
  put_prefixed (signed_data, digests);
  put_prefixed (signed_data, cert_seq);
  put_prefixed (signed_data, attrs);
  g_autoptr(GByteArray) signer = g_byte_array_new ();
  put_prefixed (signer, signed_data);
  put_u32 (signer, 0); /* signatures */
  put_u32 (signer, 0); /* public key */
  return g_steal_pointer (&signer);
}

/* The value of a v2/v3 pair: a length-prefixed sequence of length-prefixed signers. */
static inline GByteArray *
make_signers_value (GByteArray **signers, guint n)
{
  g_autoptr(GByteArray) seq = g_byte_array_new ();
  for (guint i = 0; i < n; i++)
    put_prefixed (seq, signers[i]);
  GByteArray *value = g_byte_array_new ();
  put_prefixed (value, seq);
  return value;
}

static inline GByteArray *
make_simple_value (const char *cert)
{
  const char *certs[] = { cert };
  g_autoptr(GByteArray) signer = make_signer (certs, 1);
  return make_signers_value (&signer, 1);
}

typedef struct {
  guint32 id;
  GByteArray *value;
} Pair;

typedef struct {
  guint64 front_size;   /* size field before the pairs; 0 = computed */
  guint64 back_size;    /* size field in the footer; 0 = computed */
  const char *magic;    /* NULL = the real one */
  gboolean raw_pair_len_override;
  guint64 first_pair_len;
} BlockOpts;

static inline GByteArray *
make_block (const Pair *pairs, guint n, const BlockOpts *o)
{
  g_autoptr(GByteArray) body = g_byte_array_new ();
  for (guint i = 0; i < n; i++)
    {
      guint64 len = pairs[i].value->len + 4;
      if (i == 0 && o && o->raw_pair_len_override)
        len = o->first_pair_len;
      put_u64 (body, len);
      put_u32 (body, pairs[i].id);
      put_bytes (body, pairs[i].value);
    }
  guint64 size = body->len + 24;
  GByteArray *blk = g_byte_array_new ();
  put_u64 (blk, (o && o->front_size) ? o->front_size : size);
  put_bytes (blk, body);
  put_u64 (blk, (o && o->back_size) ? o->back_size : size);
  const char *magic = (o && o->magic) ? o->magic : "APK Sig Block 42";
  g_byte_array_append (blk, (const guint8 *) magic, 16);
  return blk;
}

typedef struct {
  guint64 cd_offset_override;   /* 0 = computed */
  guint32 cd_size_override;     /* 0 = computed */
  guint16 comment_len_claimed;  /* written in the EOCD */
  guint16 comment_len_real;     /* bytes actually appended */
} ZipOpts;

/* A file shaped like an APK: local data, optional signing block, a dummy
 * central directory and the end record. The parser never reads the central
 * directory contents, only its offset. */
static inline GByteArray *
make_apk (const GByteArray *block, const ZipOpts *z)
{
  GByteArray *a = g_byte_array_new ();
  for (int i = 0; i < 100; i++)
    {
      guint8 b = (i < 4) ? "PK\3\4"[i] : 'x';
      g_byte_array_append (a, &b, 1);
    }
  if (block)
    put_bytes (a, block);
  guint64 cd_offset = a->len;
  for (int i = 0; i < 46; i++)
    {
      guint8 b = 0;
      g_byte_array_append (a, &b, 1);
    }
  put_u32 (a, 0x06054b50);
  put_u32 (a, 0);
  put_u32 (a, 0x00010001);
  put_u32 (a, (z && z->cd_size_override) ? z->cd_size_override : 46);
  put_u32 (a, (z && z->cd_offset_override) ? (guint32) z->cd_offset_override : (guint32) cd_offset);
  guint16 claimed = z ? z->comment_len_claimed : 0;
  guint8 c[2] = { claimed & 0xff, claimed >> 8 };
  g_byte_array_append (a, c, 2);
  for (guint i = 0; z && i < z->comment_len_real; i++)
    {
      guint8 b = 'c';
      g_byte_array_append (a, &b, 1);
    }
  return a;
}

