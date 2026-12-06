#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* Converts an index v2 description (plain text with blank-line paragraphs and
 * "* " bullets, or simple HTML) into AppStream markup made only of <p>, <ul>,
 * <li>, <em> and <code> (an HTML <ol> becomes a <ul>). All text is XML-escaped; no HTML is passed
 * through. Returns an empty string when nothing remains. */
char *fdroid_description_to_appstream (const char *text);

G_END_DECLS
