/*
 * pod-receipt-escpos.c - text pipeline and ESC/POS byte-stream assembly
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Nothing in this file talks to a printer. It turns text plus a layout into
 * the exact byte stream an ESC/POS device expects, which keeps the whole
 * awkward part of the module testable without hardware.
 *
 * The pipeline mirrors the receipt-print(1) shell script:
 *
 *   strip ANSI -> expand tabs -> transliterate to the code page ->
 *   drop stray control bytes -> reflow and wrap -> frame in ESC/POS
 *
 * Sanitising on the way through is deliberate: piping colourised or even
 * binary output at a thermal printer must not be able to leave it in a
 * strange state.
 */

#include <podomation.h>

#include <string.h>

#include "pod-receipt-private.h"

/* ESC/POS control bytes. */
#define ESC 0x1b
#define GS  0x1d
#define LF  0x0a
#define DLE 0x10
#define EOT 0x04

/*
 * Column counts for the built-in fonts. Measured on a TM-T20IV-SP with a
 * printed ruler: it uses the full 576 dot print area, so font A (12 dots
 * wide) gives 48 columns and font B (9 dots) gives 64. The widely quoted
 * 42/56 figures assume the narrower 512 dot area some models default to --
 * do not "correct" these back without reprinting the ruler.
 */
#define WIDTH_FONT_A 48
#define WIDTH_FONT_B 64

/* A QR payload is limited by the two-byte length field in `GS ( k`. */
#define QR_MAX_PAYLOAD 7092

/* --- small helpers --- */

static void
append_byte(GByteArray *out, guint8 value)
{
    g_byte_array_append(out, &value, 1);
}

static void
append_bytes(GByteArray *out, const guint8 *bytes, gsize len)
{
    if (bytes != NULL && len > 0)
        g_byte_array_append(out, bytes, len);
}

static void
append_str(GByteArray *out, const gchar *text)
{
    if (text != NULL && text[0] != '\0')
        g_byte_array_append(out, (const guint8 *)text, strlen(text));
}

/*
 * Epson code page numbers for `ESC t n`, plus the matching iconv charset.
 */
gboolean
pod_receipt_codepage_id(const gchar  *name,
                        guint        *id,
                        const gchar **charset)
{
    if (name == NULL)
        return FALSE;

    if (g_strcmp0(name, "cp437") == 0)
    {
        if (id != NULL)      *id = 0;
        if (charset != NULL) *charset = "CP437";
        return TRUE;
    }
    if (g_strcmp0(name, "cp1252") == 0)
    {
        if (id != NULL)      *id = 16;
        if (charset != NULL) *charset = "CP1252";
        return TRUE;
    }
    if (g_strcmp0(name, "cp858") == 0)
    {
        if (id != NULL)      *id = 19;
        if (charset != NULL) *charset = "CP858";
        return TRUE;
    }

    return FALSE;
}

/*
 * `GS k m` barcode system id, function B.
 */
gboolean
pod_receipt_barcode_id(const gchar *name, guint *id)
{
    static const struct
    {
        const gchar *name;
        guint        id;
    } table[] = {
        { "upca",    65 },
        { "upce",    66 },
        { "ean13",   67 },
        { "ean8",    68 },
        { "code39",  69 },
        { "itf",     70 },
        { "codabar", 71 },
        { "code93",  72 },
        { "code128", 73 }
    };
    gsize i;

    if (name == NULL)
        return FALSE;

    for (i = 0; i < G_N_ELEMENTS(table); i++)
    {
        if (g_strcmp0(name, table[i].name) == 0)
        {
            if (id != NULL)
                *id = table[i].id;
            return TRUE;
        }
    }

    return FALSE;
}

guint
pod_receipt_font_width(const gchar *font)
{
    if (g_strcmp0(font, "a") == 0)
        return WIDTH_FONT_A;
    return WIDTH_FONT_B;
}

/* --- text pipeline --- */

/*
 * Remove ANSI escape sequences: OSC (titles, hyperlinks), CSI (colour,
 * cursor), two-character sequences, and charset selections.
 *
 * G_REGEX_RAW is load-bearing. It makes the patterns operate on bytes rather
 * than characters, so bracket ranges like [@-~] use byte order and the input
 * does not have to be valid UTF-8 -- which it may well not be, since the
 * whole point is that arbitrary output can be piped here.
 */
gchar *
pod_receipt_strip_ansi(const gchar *text)
{
    static const gchar *patterns[] = {
        "\\x1b\\][^\\x07\\x1b]*(?:\\x07|\\x1b\\\\)",
        "\\x1b\\[[0-9;?]*[ -/]*[@-~]",
        "\\x1b[@-Z\\\\-_]",
        "\\x1b[()][A-Za-z0-9]"
    };
    gchar *current;
    gsize  i;

    if (text == NULL)
        return g_strdup("");

    current = g_strdup(text);

    for (i = 0; i < G_N_ELEMENTS(patterns); i++)
    {
        GRegex *regex;
        gchar  *stripped;

        regex = g_regex_new(patterns[i], G_REGEX_RAW, 0, NULL);
        if (regex == NULL)
            continue;

        stripped = g_regex_replace_literal(regex, current, -1, 0, "", 0, NULL);
        if (stripped != NULL)
        {
            g_free(current);
            current = stripped;
        }

        g_regex_unref(regex);
    }

    return current;
}

/*
 * Transliterate UTF-8 to the printer's code page in three tiers, so that no
 * input can ever abort a print:
 *
 *   1. //TRANSLIT       degrades what it can (em dash, ellipsis, box drawing)
 *   2. fallback ""      additionally drops characters with no representation
 *   3. ASCII only       last resort; the tiers above still fail on invalid
 *                       UTF-8, which is exactly what piping genuinely binary
 *                       data produces
 */
gchar *
pod_receipt_to_codepage(const gchar *text, const gchar *charset)
{
    gchar *translit;
    gchar *result;
    gsize  i;
    gsize  len;
    GString *ascii;

    if (text == NULL)
        return g_strdup("");

    translit = g_strconcat(charset, "//TRANSLIT", NULL);
    result = g_convert(text, -1, translit, "UTF-8", NULL, NULL, NULL);
    g_free(translit);

    if (result != NULL)
        return result;

    result = g_convert_with_fallback(text, -1, charset, "UTF-8", "", NULL, NULL, NULL);
    if (result != NULL)
        return result;

    /* Tier 3: keep tab, newline and printable ASCII, drop everything else. */
    len = strlen(text);
    ascii = g_string_sized_new(len);
    for (i = 0; i < len; i++)
    {
        guchar c = (guchar)text[i];

        if (c == '\t' || c == '\n' || (c >= 0x20 && c <= 0x7e))
            g_string_append_c(ascii, (gchar)c);
    }

    return g_string_free(ascii, FALSE);
}

/*
 * Drop C0 control bytes other than LF, plus DEL. Bytes 0x80-0x9f are left
 * alone: in CP1252 they carry printable characters (curly quotes live at
 * 0x93/0x94).
 */
gchar *
pod_receipt_sanitize_controls(const gchar *text)
{
    GString *out;
    gsize    i;
    gsize    len;

    if (text == NULL)
        return g_strdup("");

    len = strlen(text);
    out = g_string_sized_new(len);

    for (i = 0; i < len; i++)
    {
        guchar c = (guchar)text[i];

        if (c == LF || c >= 0x20)
        {
            if (c != 0x7f)
                g_string_append_c(out, (gchar)c);
        }
    }

    return g_string_free(out, FALSE);
}

/*
 * Expand tabs to the next multiple of @tabs, and drop CR so that CRLF input
 * does not print a stray character at the end of every line.
 */
gchar *
pod_receipt_expand_tabs(const gchar *text, guint tabs)
{
    GString *out;
    gsize    i;
    gsize    len;
    guint    column = 0;

    if (text == NULL)
        return g_strdup("");

    if (tabs == 0)
        tabs = 1;

    len = strlen(text);
    out = g_string_sized_new(len);

    for (i = 0; i < len; i++)
    {
        gchar c = text[i];

        if (c == '\r')
            continue;

        if (c == '\n')
        {
            g_string_append_c(out, c);
            column = 0;
            continue;
        }

        if (c == '\t')
        {
            guint pad = tabs - (column % tabs);
            guint k;

            for (k = 0; k < pad; k++)
                g_string_append_c(out, ' ');
            column += pad;
            continue;
        }

        g_string_append_c(out, c);
        column++;
    }

    return g_string_free(out, FALSE);
}

guint
pod_receipt_longest_line(const gchar *text)
{
    const gchar *p;
    gsize        current = 0;
    gsize        longest = 0;

    if (text == NULL)
        return 0;

    for (p = text; *p != '\0'; p++)
    {
        if (*p == '\n')
        {
            if (current > longest)
                longest = current;
            current = 0;
        }
        else
        {
            current++;
        }
    }

    if (current > longest)
        longest = current;

    return (guint)longest;
}

/*
 * Decide whether the input is source code rather than prose.
 *
 * Reflow is catastrophic for code -- it joins logical lines, so a function
 * becomes one run-on paragraph. Prose almost never ends a line on a bracket
 * or a semicolon while code does so constantly, and that separates the two
 * cleanly: a C file scores around 70%, a recipe around 5%.
 */
gboolean
pod_receipt_looks_like_code(const gchar *text)
{
    gchar **lines;
    guint   total = 0;
    guint   code  = 0;
    guint   i;

    if (text == NULL)
        return FALSE;

    lines = g_strsplit(text, "\n", -1);

    for (i = 0; lines[i] != NULL; i++)
    {
        const gchar *line = lines[i];
        gsize        len;

        /* Blank lines are ignored entirely, as in the shell version. */
        if (line[strspn(line, " \t")] == '\0')
            continue;

        total++;

        len = strlen(line);
        while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t'))
            len--;

        if (len > 0 && strchr(";{}()[]", line[len - 1]) != NULL)
            code++;
    }

    g_strfreev(lines);

    if (total < 3)
        return FALSE;

    return ((code * 100) / total) >= 25;
}

/* Length of a leading list marker, including its trailing whitespace. */
static gsize
list_marker_length(const gchar *rest)
{
    gsize i = 0;

    if (rest == NULL || rest[0] == '\0')
        return 0;

    if (rest[0] == '-' || rest[0] == '*' || rest[0] == '+')
    {
        i = 1;
    }
    else if (g_ascii_isdigit(rest[0]))
    {
        while (g_ascii_isdigit(rest[i]))
            i++;
        if (rest[i] != '.' && rest[i] != ')')
            return 0;
        i++;
    }
    else if (g_ascii_isalpha(rest[0]) && (rest[1] == '.' || rest[1] == ')'))
    {
        i = 2;
    }
    else
    {
        return 0;
    }

    /* A marker only counts if whitespace follows it. */
    if (rest[i] != ' ' && rest[i] != '\t')
        return 0;

    while (rest[i] == ' ' || rest[i] == '\t')
        i++;

    return i;
}

/* Hard-split a token too long to fit on a line of its own. */
static void
emit_chunks(GString *out, const gchar *text, const gchar *indent, guint width)
{
    gsize remaining = strlen(text);
    gsize offset    = 0;

    while (remaining > 0)
    {
        gsize avail;
        gsize room;

        avail = (strlen(indent) < width) ? width - strlen(indent) : width;
        if (avail < 1)
            avail = width;

        room = (remaining < avail) ? remaining : avail;

        g_string_append(out, indent);
        g_string_append_len(out, text + offset, (gssize)room);
        g_string_append_c(out, '\n');

        offset    += room;
        remaining -= room;
    }
}

/*
 * Wrap @text to @width, indenting the first line with @i1 and every
 * continuation with @i2. Equal indents give a plain block; a wider @i2 gives
 * the hanging indent used for list items.
 */
static void
wrap_para(GString     *out,
          const gchar *text,
          const gchar *i1,
          const gchar *i2,
          guint        width)
{
    gchar      **words;
    const gchar *cur;
    GString     *line;
    guint        n = 0;
    guint        k;

    /* A pathological indent would leave no room for content. */
    if (strlen(i1) + 8 >= width)
        i1 = "";
    if (strlen(i2) + 8 >= width)
        i2 = "";

    words = g_strsplit_set(text, " \t", -1);
    cur   = i1;
    line  = g_string_new("");

    for (k = 0; words[k] != NULL; k++)
    {
        const gchar *w = words[k];
        gsize        cand_len;

        if (w[0] == '\0')
            continue;

        n++;

        cand_len = (line->len == 0) ? strlen(w) : line->len + 1 + strlen(w);

        if (strlen(cur) + cand_len <= width)
        {
            if (line->len > 0)
                g_string_append_c(line, ' ');
            g_string_append(line, w);
            continue;
        }

        if (line->len > 0)
        {
            g_string_append(out, cur);
            g_string_append(out, line->str);
            g_string_append_c(out, '\n');
            g_string_truncate(line, 0);
            cur = i2;
        }

        if (strlen(cur) + strlen(w) > width)
        {
            emit_chunks(out, w, cur, width);
            cur = i2;
        }
        else
        {
            g_string_append(line, w);
        }
    }

    if (line->len > 0)
    {
        g_string_append(out, cur);
        g_string_append(out, line->str);
        g_string_append_c(out, '\n');
    }
    else if (n == 0)
    {
        g_string_append_c(out, '\n');
    }

    g_string_free(line, TRUE);
    g_strfreev(words);
}

/* Emit one source line untouched apart from wrapping. */
static void
emit_verbatim(GString     *out,
              const gchar *ind,
              const gchar *rest,
              guint        width)
{
    if (strlen(ind) + strlen(rest) <= width)
    {
        g_string_append(out, ind);
        g_string_append(out, rest);
        g_string_append_c(out, '\n');
    }
    else
    {
        wrap_para(out, rest, ind, ind, width);
    }
}

/*
 * Lay text out for the printer.
 *
 * Two things happen here. Reflow rejoins lines that the *source* hard-wrapped
 * for a screen back into logical paragraphs, so a note wrapped at 70 columns
 * is not re-broken at arbitrary points; the paragraph is then wrapped once, to
 * the printer's real width. Without it a file like
 *
 *     2. Combine hot sauce, butter, vinegar, Worcestershire sauce, cayenne,
 *        garlic powder, and salt in a pot over medium heat.
 *
 * prints as a ragged mix of the source's breaks and ours.
 *
 * List items get a hanging indent so continuations align under the text
 * rather than under the bullet. Fenced blocks, tables, headings and indented
 * code are never joined -- they are emitted line by line, wrapped only if
 * over-long.
 */
gchar *
pod_receipt_format_text(const gchar *text, guint width, gboolean reflow)
{
    gchar    **lines;
    GString   *out;
    GString   *buf;
    gchar     *ind1;
    gchar     *ind2;
    guint      longest;
    guint      fill_min;
    gsize      prev_len = 0;
    gboolean   fence    = FALSE;
    gboolean   open     = FALSE;
    guint      i;
    guint      n_lines;

    if (text == NULL)
        return g_strdup("");

    if (width < 8)
        width = 8;

    longest = pod_receipt_longest_line(text);

    /*
     * A line only continues a paragraph if the line before it was full, which
     * is what made the source break it. The floor stops a list of naturally
     * short lines ("milk", "eggs") being run together.
     */
    fill_min = (longest * 3) / 4;
    if (fill_min < 40)
        fill_min = 40;

    lines = g_strsplit(text, "\n", -1);
    out   = g_string_new("");
    buf   = g_string_new("");
    ind1  = g_strdup("");
    ind2  = g_strdup("");

    /*
     * A trailing newline yields a final empty element from g_strsplit that
     * was never a line of input; dropping it keeps a one-line body from
     * printing a spurious blank line.
     */
    n_lines = g_strv_length(lines);
    if (n_lines > 0 && lines[n_lines - 1][0] == '\0')
        n_lines--;

    for (i = 0; i < n_lines; i++)
    {
        const gchar *line = lines[i];
        gsize        ind_len;
        const gchar *rest;
        gchar       *ind;
        gsize        plen;
        gsize        marker;

        ind_len = strspn(line, " \t");
        ind     = g_strndup(line, ind_len);
        rest    = line + ind_len;

        /*
         * Length of the line before this one, captured before it is
         * overwritten; the join test below needs it.
         */
        plen     = prev_len;
        prev_len = strlen(line);

        if (!reflow)
        {
            emit_verbatim(out, ind, rest, width);
            g_free(ind);
            continue;
        }

        /* Fenced blocks are preformatted; never join anything inside them. */
        if (g_str_has_prefix(rest, "```") || g_str_has_prefix(rest, "~~~"))
        {
            if (open)
            {
                wrap_para(out, buf->str, ind1, ind2, width);
                g_string_truncate(buf, 0);
                open = FALSE;
            }
            g_string_append(out, line);
            g_string_append_c(out, '\n');
            fence = !fence;
            g_free(ind);
            continue;
        }

        if (g_ascii_strncasecmp(rest, "#+begin_", 8) == 0 ||
            g_ascii_strncasecmp(rest, "#+end_", 6) == 0)
        {
            if (open)
            {
                wrap_para(out, buf->str, ind1, ind2, width);
                g_string_truncate(buf, 0);
                open = FALSE;
            }
            g_string_append(out, line);
            g_string_append_c(out, '\n');
            fence = (g_ascii_strncasecmp(rest, "#+begin_", 8) == 0);
            g_free(ind);
            continue;
        }

        if (fence)
        {
            g_string_append(out, line);
            g_string_append_c(out, '\n');
            g_free(ind);
            continue;
        }

        if (rest[0] == '\0')
        {
            if (open)
            {
                wrap_para(out, buf->str, ind1, ind2, width);
                g_string_truncate(buf, 0);
                open = FALSE;
            }
            g_string_append_c(out, '\n');
            g_free(ind);
            continue;
        }

        /*
         * Tables, org directives and keywords, markdown headings, and org
         * drawer lines (:PROPERTIES:, :ID: ..., :END:) all stand alone.
         */
        if (rest[0] == '|' || rest[0] == ':' ||
            (rest[0] == '#' && rest[1] == '+') ||
            (rest[0] == '#' && rest[strspn(rest, "#")] != '\0' &&
             (rest[strspn(rest, "#")] == ' ' || rest[strspn(rest, "#")] == '\t')))
        {
            if (open)
            {
                wrap_para(out, buf->str, ind1, ind2, width);
                g_string_truncate(buf, 0);
                open = FALSE;
            }
            emit_verbatim(out, ind, rest, width);
            g_free(ind);
            continue;
        }

        /*
         * An org heading at column 0. Checked before the bullet rule, which
         * would otherwise claim "* Heading" as a list item.
         */
        if (ind_len == 0 && rest[0] == '*')
        {
            gsize stars = strspn(rest, "*");

            if (rest[stars] == ' ' || rest[stars] == '\t')
            {
                if (open)
                {
                    wrap_para(out, buf->str, ind1, ind2, width);
                    g_string_truncate(buf, 0);
                    open = FALSE;
                }
                emit_verbatim(out, ind, rest, width);
                g_free(ind);
                continue;
            }
        }

        /* Deeply indented text with no paragraph open is a code block. */
        if (ind_len >= 4 && !open)
        {
            emit_verbatim(out, ind, rest, width);
            g_free(ind);
            continue;
        }

        /*
         * A list item opens a paragraph whose continuations hang under the
         * text, not under the marker.
         */
        marker = list_marker_length(rest);
        if (marker > 0)
        {
            GString *hang;
            gsize    k;

            if (open)
            {
                wrap_para(out, buf->str, ind1, ind2, width);
                g_string_truncate(buf, 0);
            }

            hang = g_string_new(ind);
            for (k = 0; k < marker; k++)
                g_string_append_c(hang, ' ');

            g_free(ind1);
            g_free(ind2);
            ind1 = g_strdup(ind);
            ind2 = g_string_free(hang, FALSE);

            g_string_assign(buf, rest);
            open = TRUE;
            g_free(ind);
            continue;
        }

        /* Anything else continues the open paragraph, or starts one. */
        if (open && plen >= fill_min)
        {
            g_string_append_c(buf, ' ');
            g_string_append(buf, rest);
        }
        else
        {
            if (open)
            {
                wrap_para(out, buf->str, ind1, ind2, width);
                g_string_truncate(buf, 0);
            }

            g_free(ind1);
            g_free(ind2);
            ind1 = g_strdup(ind);
            ind2 = g_strdup(ind);

            g_string_assign(buf, rest);
            open = TRUE;
        }

        g_free(ind);
    }

    if (open)
        wrap_para(out, buf->str, ind1, ind2, width);

    g_free(ind1);
    g_free(ind2);
    g_string_free(buf, TRUE);
    g_strfreev(lines);

    return g_string_free(out, FALSE);
}

/* --- ESC/POS assembly --- */

static guint
align_id(const gchar *align)
{
    if (g_strcmp0(align, "center") == 0 || g_strcmp0(align, "centre") == 0)
        return 1;
    if (g_strcmp0(align, "right") == 0)
        return 2;
    return 0;
}

/* Model 2 QR code, centred. Data keeps its UTF-8 bytes so scanned URLs survive. */
static gboolean
emit_qr(GByteArray *out, const gchar *data, guint size, GError **error)
{
    gsize len;
    gsize payload;

    len = strlen(data);
    payload = len + 3;

    if (payload > QR_MAX_PAYLOAD)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "QR payload too large (%" G_GSIZE_FORMAT " bytes, max %d)",
                    payload, QR_MAX_PAYLOAD);
        return FALSE;
    }

    if (size < 1 || size > 16)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "QR size must be 1-16 (got %u)", size);
        return FALSE;
    }

    /* Centre. */
    append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, 1);

    /* Select model 2. */
    append_byte(out, GS); append_byte(out, '('); append_byte(out, 'k');
    append_byte(out, 4); append_byte(out, 0);
    append_byte(out, 49); append_byte(out, 65); append_byte(out, 50); append_byte(out, 0);

    /* Module size. */
    append_byte(out, GS); append_byte(out, '('); append_byte(out, 'k');
    append_byte(out, 3); append_byte(out, 0);
    append_byte(out, 49); append_byte(out, 67); append_byte(out, (guint8)size);

    /* Error correction level. */
    append_byte(out, GS); append_byte(out, '('); append_byte(out, 'k');
    append_byte(out, 3); append_byte(out, 0);
    append_byte(out, 49); append_byte(out, 69); append_byte(out, 49);

    /* Store the data. */
    append_byte(out, GS); append_byte(out, '('); append_byte(out, 'k');
    append_byte(out, (guint8)(payload % 256));
    append_byte(out, (guint8)(payload / 256));
    append_byte(out, 49); append_byte(out, 80); append_byte(out, 48);
    append_bytes(out, (const guint8 *)data, len);

    /* Print it. */
    append_byte(out, GS); append_byte(out, '('); append_byte(out, 'k');
    append_byte(out, 3); append_byte(out, 0);
    append_byte(out, 49); append_byte(out, 81); append_byte(out, 48);

    append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, 0);
    append_byte(out, LF);

    return TRUE;
}

/* Barcode with human readable text below it, centred. */
static gboolean
emit_barcode(GByteArray  *out,
             const gchar *data,
             const gchar *type,
             GError     **error)
{
    gchar *payload;
    gsize  len;
    guint  m;

    if (!pod_receipt_barcode_id(type, &m))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "unknown barcode type '%s' (want upca, upce, ean13, ean8, "
                    "code39, itf, codabar, code93 or code128)",
                    type != NULL ? type : "");
        return FALSE;
    }

    /* CODE128 needs an explicit code set; B covers the printable ASCII range. */
    if (g_strcmp0(type, "code128") == 0)
        payload = g_strconcat("{B", data, NULL);
    else
        payload = g_strdup(data);

    len = strlen(payload);
    if (len < 1 || len > 255)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "barcode payload must be 1-255 bytes (got %" G_GSIZE_FORMAT ")",
                    len);
        g_free(payload);
        return FALSE;
    }

    append_byte(out, GS); append_byte(out, 'h'); append_byte(out, 162);  /* height */
    append_byte(out, GS); append_byte(out, 'w'); append_byte(out, 3);    /* module width */
    append_byte(out, GS); append_byte(out, 'H'); append_byte(out, 2);    /* HRI below */
    append_byte(out, GS); append_byte(out, 'f'); append_byte(out, 0);    /* HRI font A */
    append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, 1);

    append_byte(out, GS); append_byte(out, 'k');
    append_byte(out, (guint8)m); append_byte(out, (guint8)len);
    append_bytes(out, (const guint8 *)payload, len);

    append_byte(out, LF);
    append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, 0);

    g_free(payload);
    return TRUE;
}

GBytes *
pod_receipt_build_cut(guint feed)
{
    GByteArray *out = g_byte_array_new();

    append_byte(out, ESC); append_byte(out, '@');
    append_byte(out, ESC); append_byte(out, 'd'); append_byte(out, (guint8)MIN(feed, 255));
    append_byte(out, GS);  append_byte(out, 'V'); append_byte(out, 'B'); append_byte(out, 0);

    return g_byte_array_free_to_bytes(out);
}

GBytes *
pod_receipt_build_job(const gchar             *text,
                      const PodReceiptLayout  *layout,
                      GError                 **error)
{
    GByteArray  *out;
    const gchar *charset = NULL;
    const gchar *font;
    guint        cp_id   = 0;
    guint        font_id;
    guint        width;
    guint        align;
    gboolean     have_body;
    gchar       *body    = NULL;

    g_return_val_if_fail(layout != NULL, NULL);

    if (!pod_receipt_codepage_id(layout->codepage, &cp_id, &charset))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "unknown code page '%s' (want cp1252, cp437 or cp858)",
                    layout->codepage != NULL ? layout->codepage : "");
        return NULL;
    }

    have_body = (text != NULL && text[0] != '\0');

    /* ---------------------------------------------------------- transform */
    if (have_body)
    {
        gchar    *stripped;
        gchar    *expanded;
        gchar    *encoded;
        gchar    *clean;
        guint     longest;
        gboolean  reflow;

        stripped = pod_receipt_strip_ansi(text);
        expanded = pod_receipt_expand_tabs(stripped, layout->tabs);
        encoded  = pod_receipt_to_codepage(expanded, charset);
        clean    = pod_receipt_sanitize_controls(encoded);

        g_free(stripped);
        g_free(expanded);
        g_free(encoded);

        longest = pod_receipt_longest_line(clean);

        /*
         * Reflow defaults to on, but is skipped for anything that looks like
         * source code unless it was asked for explicitly.
         */
        if (layout->reflow == POD_RECEIPT_REFLOW_AUTO)
            reflow = !pod_receipt_looks_like_code(clean);
        else
            reflow = (layout->reflow == POD_RECEIPT_REFLOW_ON);

        /* Resolve the font now that the text can be measured. */
        font = layout->font;
        if (g_strcmp0(font, "auto") == 0)
            font = (longest <= WIDTH_FONT_A) ? "a" : "b";

        font_id = (g_strcmp0(font, "a") == 0) ? 0 : 1;
        width   = (layout->width > 0) ? layout->width : pod_receipt_font_width(font);

        if (layout->wrap)
        {
            body = pod_receipt_format_text(clean, width, reflow);
            g_free(clean);
        }
        else
        {
            /* Guarantee the last line is terminated so it actually prints. */
            if (clean[0] != '\0' && clean[strlen(clean) - 1] != '\n')
            {
                body = g_strconcat(clean, "\n", NULL);
                g_free(clean);
            }
            else
            {
                body = clean;
            }
        }
    }
    else
    {
        font    = (g_strcmp0(layout->font, "a") == 0) ? "a" : "b";
        font_id = (g_strcmp0(font, "a") == 0) ? 0 : 1;
        width   = (layout->width > 0) ? layout->width : pod_receipt_font_width(font);
    }

    align = align_id(layout->align);
    out   = g_byte_array_new();

    /* ------------------------------------------------------------ framing */
    append_byte(out, ESC); append_byte(out, '@');
    append_byte(out, ESC); append_byte(out, 't'); append_byte(out, (guint8)cp_id);
    append_byte(out, ESC); append_byte(out, 'M'); append_byte(out, (guint8)font_id);
    append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, (guint8)align);
    append_byte(out, ESC); append_byte(out, 'E'); append_byte(out, layout->bold ? 1 : 0);
    append_byte(out, GS);  append_byte(out, '!'); append_byte(out, layout->double_height ? 1 : 0);

    /* ------------------------------------------------- title and timestamp */
    if (layout->title != NULL && layout->title[0] != '\0')
    {
        gchar   *enc_raw;
        gchar   *enc_title;
        GString *rule;
        guint    k;

        enc_raw   = pod_receipt_to_codepage(layout->title, charset);
        enc_title = pod_receipt_sanitize_controls(enc_raw);
        g_free(enc_raw);

        rule = g_string_sized_new(width);
        for (k = 0; k < width; k++)
            g_string_append_c(rule, '-');

        append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, 1);
        append_byte(out, ESC); append_byte(out, 'E'); append_byte(out, 1);
        append_str(out, enc_title);
        append_byte(out, LF);
        append_byte(out, ESC); append_byte(out, 'E'); append_byte(out, 0);

        if (layout->timestamp)
        {
            GDateTime *now   = g_date_time_new_now_local();
            gchar     *stamp = g_date_time_format(now, "%Y-%m-%d %H:%M");

            append_str(out, stamp);
            append_byte(out, LF);

            g_free(stamp);
            g_date_time_unref(now);
        }

        append_str(out, rule->str);
        append_byte(out, LF);
        append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, (guint8)align);

        g_string_free(rule, TRUE);
        g_free(enc_title);
    }
    else if (layout->timestamp)
    {
        GDateTime *now   = g_date_time_new_now_local();
        gchar     *stamp = g_date_time_format(now, "%Y-%m-%d %H:%M");

        append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, 1);
        append_str(out, stamp);
        append_byte(out, LF);
        append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, (guint8)align);

        g_free(stamp);
        g_date_time_unref(now);
    }

    /* --------------------------------------------------------------- body */
    if (body != NULL)
    {
        append_str(out, body);
        g_free(body);
    }

    /* ------------------------------------------------------------- extras */
    if (layout->qr != NULL && layout->qr[0] != '\0')
    {
        append_byte(out, LF);
        if (!emit_qr(out, layout->qr, layout->qr_size, error))
        {
            g_byte_array_unref(out);
            return NULL;
        }
    }

    if (layout->barcode != NULL && layout->barcode[0] != '\0')
    {
        append_byte(out, LF);
        if (!emit_barcode(out, layout->barcode, layout->barcode_type, error))
        {
            g_byte_array_unref(out);
            return NULL;
        }
    }

    /* ---------------------------------------------------------------- end */
    append_byte(out, ESC); append_byte(out, 'E'); append_byte(out, 0);
    append_byte(out, GS);  append_byte(out, '!'); append_byte(out, 0);
    append_byte(out, ESC); append_byte(out, 'a'); append_byte(out, 0);
    append_byte(out, ESC); append_byte(out, 'd'); append_byte(out, (guint8)MIN(layout->feed, 255));

    if (layout->cut)
    {
        append_byte(out, GS); append_byte(out, 'V');
        append_byte(out, 'B'); append_byte(out, 0);
    }

    return g_byte_array_free_to_bytes(out);
}
