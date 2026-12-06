#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* TRUE when @c is allowed in an XML 1.0 document (tab, LF, CR, U+0020-U+D7FF,
 * U+E000-U+FFFD, U+10000-U+10FFFF). U+FFFE and U+FFFF are not. */
gboolean fdroid_xml_char_valid (gunichar c);

/* Appends @s to @out escaped for XML text or attribute values, dropping every
 * character XML 1.0 forbids and any invalid UTF-8 byte. */
void fdroid_xml_escape (GString *out, const char *s);

G_END_DECLS
