/*
 * pod-cmacs-module.c - cmacs module: descriptor tables, helpers, boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains:
 *   - the event and handler descriptor tables that drive both dispatch and
 *     introspection (so the LSP/CLI hints can never drift from behaviour)
 *   - shared D-Bus / GVariant helpers used by the source and handler
 *   - GObject type registration, properties, lifecycle
 *   - PodModule virtual method overrides (help generated from the tables)
 *
 * Event source logic: pod-cmacs-source.c
 * Event handler logic: pod-cmacs-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-cmacs-private.h"

/* ================================================================== */
/* Event descriptor table                                             */
/* ================================================================== */

static const PodEventDataFieldInfo f_path[] = {
    { "path", "string", "Absolute file path" }
};
static const PodEventDataFieldInfo f_name[] = {
    { "name", "string", "Buffer name" }
};
static const PodEventDataFieldInfo f_frame[] = {
    { "frame", "string", "Frame identifier" }
};
static const PodEventDataFieldInfo f_buffer_prev[] = {
    { "name",     "string", "Buffer now current" },
    { "previous", "string", "Buffer that was current before" }
};
static const PodEventDataFieldInfo f_buffer_file[] = {
    { "name", "string", "Buffer name" },
    { "file", "string", "File the buffer was saved to" }
};
static const PodEventDataFieldInfo f_project[] = {
    { "root",     "string", "New project root directory" },
    { "previous", "string", "Previous project root" }
};
static const PodEventDataFieldInfo f_window[] = {
    { "buffer", "string", "Selected window's buffer" },
    { "frame",  "string", "Frame containing the window" }
};
static const PodEventDataFieldInfo f_text_changed[] = {
    { "name",   "string",  "Buffer that changed" },
    { "beg",    "integer", "Start position of the change" },
    { "end",    "integer", "End position of the change" },
    { "length", "integer", "Length of the changed region" }
};
static const PodEventDataFieldInfo f_browser_state[] = {
    { "buffer", "string", "Browser buffer" },
    { "state",  "string", "Load state" }
};
static const PodEventDataFieldInfo f_browser_uri[] = {
    { "buffer", "string", "Browser buffer" },
    { "uri",    "string", "Current URI" }
};
static const PodEventDataFieldInfo f_browser_title[] = {
    { "buffer", "string", "Browser buffer" },
    { "title",  "string", "Page title" }
};
static const PodEventDataFieldInfo f_browser_buffer[] = {
    { "buffer", "string", "Browser buffer" }
};
static const PodEventDataFieldInfo f_ai_message[] = {
    { "room",   "string", "Chat room/buffer" },
    { "sender", "string", "Message sender" },
    { "text",   "string", "Message text" }
};
static const PodEventDataFieldInfo f_function[] = {
    { "function", "string", "C function that was patched" }
};
static const PodEventDataFieldInfo f_line[] = {
    { "line", "string", "Logged *Messages* line" }
};
static const PodEventDataFieldInfo f_firehose[] = {
    { "category",     "string", "Event category (e.g. \"file\")" },
    { "name",         "string", "Event name within the category (e.g. \"opened\")" },
    { "detail",       "string", "Optional detail string" },
    { "event_type",   "string", "\"category/name\" taxonomy string" },
    { "timestamp_us", "string", "Server timestamp in microseconds" }
};

const CmacsEventDesc cmacs_event_table[] = {
    { "Events", "FileOpened",      "on_file_opened",       "A file was opened",                 f_path,          G_N_ELEMENTS(f_path) },
    { "Events", "FileSaved",       "on_file_saved",        "A file was saved",                  f_path,          G_N_ELEMENTS(f_path) },
    { "Events", "FileClosed",      "on_file_closed",       "A file was closed",                 f_path,          G_N_ELEMENTS(f_path) },
    { "Events", "BufferCreated",   "on_buffer_created",    "A buffer was created",              f_name,          G_N_ELEMENTS(f_name) },
    { "Events", "BufferKilled",    "on_buffer_killed",     "A buffer was killed",               f_name,          G_N_ELEMENTS(f_name) },
    { "Events", "BufferSwitched",  "on_buffer_switched",   "The current buffer changed",        f_buffer_prev,   G_N_ELEMENTS(f_buffer_prev) },
    { "Events", "BufferSaved",     "on_buffer_saved",      "A buffer was saved to a file",      f_buffer_file,   G_N_ELEMENTS(f_buffer_file) },
    { "Events", "BufferModified",  "on_buffer_modified",   "A buffer became modified",          f_name,          G_N_ELEMENTS(f_name) },
    { "Events", "BufferUnmodified","on_buffer_unmodified", "A buffer became unmodified",        f_name,          G_N_ELEMENTS(f_name) },
    { "Events", "ProjectSwitched", "on_project_switched",  "The active project changed",        f_project,       G_N_ELEMENTS(f_project) },
    { "Events", "WindowSelectionChanged", "on_window_selection_changed", "Window selection changed", f_window, G_N_ELEMENTS(f_window) },
    { "Events", "FrameOpened",     "on_frame_opened",      "A frame was opened",                f_frame,         G_N_ELEMENTS(f_frame) },
    { "Events", "FrameClosed",     "on_frame_closed",      "A frame was closed",                f_frame,         G_N_ELEMENTS(f_frame) },
    { "Events", "FrameFocused",    "on_frame_focused",     "A frame gained focus",              f_frame,         G_N_ELEMENTS(f_frame) },
    { "Events", "FrameUnfocused",  "on_frame_unfocused",   "A frame lost focus",                f_frame,         G_N_ELEMENTS(f_frame) },
    { "Events", "EditorStartup",   "on_editor_startup",    "The editor started up",             NULL,            0 },
    { "Events", "EditorShutdown",  "on_editor_shutdown",   "The editor is shutting down",       NULL,            0 },
    { "Events", "TextChanged",     "on_text_changed",      "Buffer text changed in a region",   f_text_changed,  G_N_ELEMENTS(f_text_changed) },
    { "Events", "BrowserLoadChanged", "on_browser_load_changed", "Browser load state changed",  f_browser_state, G_N_ELEMENTS(f_browser_state) },
    { "Events", "BrowserUriChanged",  "on_browser_uri_changed",  "Browser URI changed",         f_browser_uri,   G_N_ELEMENTS(f_browser_uri) },
    { "Events", "BrowserTitleChanged","on_browser_title_changed","Browser page title changed",  f_browser_title, G_N_ELEMENTS(f_browser_title) },
    { "Events", "BrowserCrashed",  "on_browser_crashed",   "Browser page crashed",              f_browser_buffer,G_N_ELEMENTS(f_browser_buffer) },
    { "Events", "AiMessage",       "on_ai_message",        "An AI chat message arrived",        f_ai_message,    G_N_ELEMENTS(f_ai_message) },
    { "Events", "PatchApplied",    "on_patch_applied",     "A C patch was applied",             f_function,      G_N_ELEMENTS(f_function) },
    { "BufferManager", "BufferAdded",   "on_buffer_added",   "A buffer was added",              f_name,          G_N_ELEMENTS(f_name) },
    { "BufferManager", "BufferRemoved", "on_buffer_removed", "A buffer was removed",            f_name,          G_N_ELEMENTS(f_name) },
    { "Log", "MessageLogged",      "on_message_logged",    "A line was logged to *Messages*",   f_line,          G_N_ELEMENTS(f_line) },
    { "Events", "Event",           "on_event",             "Firehose: any editor event",        f_firehose,      G_N_ELEMENTS(f_firehose) },
    { NULL, NULL, NULL, NULL, NULL, 0 }
};

/* ================================================================== */
/* Handler descriptor table                                           */
/* ================================================================== */

/* Shared return-field arrays (reply child i -> returns[i].name). */
static const PodHandlerReturnInfo r_result[] = {
    { "result", "string", "Method result (string, or newline-joined list)" }
};
static const PodHandlerReturnInfo r_result_int[] = {
    { "result", "integer", "Numeric result" }
};
static const PodHandlerReturnInfo r_ok[] = {
    { "ok", "string", "\"true\" on success" }
};
static const PodHandlerReturnInfo r_exists[] = {
    { "exists", "string", "\"true\" if it exists" }
};
static const PodHandlerReturnInfo r_modified[] = {
    { "modified", "string", "\"true\" if the buffer is modified" }
};
static const PodHandlerReturnInfo r_point[] = {
    { "line", "integer", "1-based line number" },
    { "col",  "integer", "0-based column" }
};

/* Shared single-argument param arrays. */
static const PodHandlerParamInfo p_buffer[] = {
    { "buffer", "string", "Buffer name (empty = current)", FALSE }
};
static const PodHandlerParamInfo p_path[] = {
    { "path", "string", "File path", TRUE }
};
static const PodHandlerParamInfo p_path_opt[] = {
    { "path", "string", "File path (empty = current)", FALSE }
};
static const PodHandlerParamInfo p_name[] = {
    { "name", "string", "Name", TRUE }
};
static const PodHandlerParamInfo p_text[] = {
    { "text", "string", "Text", TRUE }
};
static const PodHandlerParamInfo p_pattern[] = {
    { "pattern", "string", "Pattern (regexp)", TRUE }
};
static const PodHandlerParamInfo p_symbol[] = {
    { "symbol", "string", "Symbol name", TRUE }
};
static const PodHandlerParamInfo p_count[] = {
    { "count", "integer", "Number of items", FALSE }
};
static const PodHandlerParamInfo p_file_opt[] = {
    { "file", "string", "File path (empty = whole tree)", FALSE }
};
static const PodHandlerParamInfo p_selection[] = {
    { "selection", "string", "X11 selection name", TRUE }
};
static const PodHandlerParamInfo p_command[] = {
    { "command", "string", "Interactive command symbol", TRUE }
};
static const PodHandlerParamInfo p_code[] = {
    { "code", "string", "Elisp expression to evaluate", TRUE }
};
static const PodHandlerParamInfo p_keys[] = {
    { "keys", "string", "Key sequence, e.g. \"C-x C-s\"", TRUE }
};
static const PodHandlerParamInfo p_variable[] = {
    { "variable", "string", "Variable name", TRUE }
};
static const PodHandlerParamInfo p_prefix[] = {
    { "prefix", "string", "Completion prefix", TRUE }
};
static const PodHandlerParamInfo p_namespace[] = {
    { "namespace", "string", "GObject Introspection namespace", TRUE }
};

/* Multi-argument param arrays. */
static const PodHandlerParamInfo p_set_content[] = {
    { "buffer",  "string", "Buffer name (empty = current)", FALSE },
    { "content", "string", "New buffer content", TRUE }
};
static const PodHandlerParamInfo p_edit_exact[] = {
    { "buffer", "string", "Buffer name (empty = current)", FALSE },
    { "old",    "string", "Exact text to find", TRUE },
    { "new",    "string", "Replacement text", TRUE },
    { "all",    "bool",   "Replace all matches (true) or the first", FALSE }
};
static const PodHandlerParamInfo p_edit_replace[] = {
    { "buffer",      "string", "Buffer name (empty = current)", FALSE },
    { "pattern",     "string", "Regexp pattern", TRUE },
    { "replacement", "string", "Replacement text", TRUE }
};
static const PodHandlerParamInfo p_edit_search[] = {
    { "buffer",  "string", "Buffer name (empty = current)", FALSE },
    { "pattern", "string", "Regexp pattern", TRUE }
};
static const PodHandlerParamInfo p_search_replace[] = {
    { "pattern",     "string", "Pattern to replace", TRUE },
    { "replacement", "string", "Replacement text", TRUE }
};
static const PodHandlerParamInfo p_goto_line[] = {
    { "buffer", "string",  "Buffer name (empty = current)", FALSE },
    { "line",   "integer", "Line number", TRUE }
};
static const PodHandlerParamInfo p_get_org[] = {
    { "buffer",    "string",  "Buffer name (empty = current)", FALSE },
    { "match",     "string",  "Heading match pattern", FALSE },
    { "max_depth", "integer", "Maximum heading depth", FALSE },
    { "body",      "bool",    "Include section bodies", FALSE },
    { "props",     "bool",    "Include properties", FALSE }
};
static const PodHandlerParamInfo p_insert_org[] = {
    { "buffer",  "string", "Buffer name (empty = current)", FALSE },
    { "content", "string", "Org content to insert", TRUE },
    { "options", "string", "Options as \"k=v;k=v\" (heading, position, ...)", FALSE }
};
static const PodHandlerParamInfo p_gi_require[] = {
    { "namespace", "string", "GObject namespace", TRUE },
    { "version",   "string", "Namespace version", TRUE }
};
static const PodHandlerParamInfo p_gi_call[] = {
    { "namespace", "string", "GObject namespace", TRUE },
    { "function",  "string", "Function name", TRUE },
    { "args",      "string", "Zero or more string arguments", FALSE }
};
static const PodHandlerParamInfo p_insert[] = {
    { "text",   "string", "Text to insert at point", TRUE },
    { "buffer", "string", "Buffer name (empty = current)", FALSE }
};
static const PodHandlerParamInfo p_delete[] = {
    { "start",  "integer", "Region start position", TRUE },
    { "end",    "integer", "Region end position", TRUE },
    { "buffer", "string",  "Buffer name (empty = current)", FALSE }
};
static const PodHandlerParamInfo p_get_line[] = {
    { "line",   "integer", "1-based line number", TRUE },
    { "buffer", "string",  "Buffer name (empty = current)", FALSE }
};
static const PodHandlerParamInfo p_append[] = {
    { "text",   "string", "Text to append at end of buffer", TRUE },
    { "buffer", "string", "Buffer name (empty = current)", FALSE }
};
static const PodHandlerParamInfo p_goto_xy[] = {
    { "line", "integer", "1-based line number", TRUE },
    { "col",  "integer", "0-based column", TRUE }
};
static const PodHandlerParamInfo p_region[] = {
    { "start", "integer", "Region start position", TRUE },
    { "end",   "integer", "Region end position", TRUE }
};
static const PodHandlerParamInfo p_put_selection[] = {
    { "selection", "string", "X11 selection name", TRUE },
    { "text",      "string", "Text to set", TRUE }
};
static const PodHandlerParamInfo p_config_set[] = {
    { "variable", "string", "Variable name", TRUE },
    { "value",    "string", "Value", TRUE }
};
static const PodHandlerParamInfo p_font[] = {
    { "family", "string",  "Font family", TRUE },
    { "size",   "integer", "Font size (pt)", TRUE }
};
static const PodHandlerParamInfo p_grep[] = {
    { "pattern",   "string", "Pattern to grep for", TRUE },
    { "directory", "string", "Directory to search", TRUE }
};
static const PodHandlerParamInfo p_project_find[] = {
    { "filename",  "string", "Filename to find", TRUE },
    { "directory", "string", "Directory to search", TRUE }
};
static const PodHandlerParamInfo p_write_file[] = {
    { "path",    "string", "File path", TRUE },
    { "content", "string", "File content", TRUE }
};
static const PodHandlerParamInfo p_vc_log[] = {
    { "count", "integer", "Number of commits", TRUE },
    { "file",  "string",  "File path (empty = whole tree)", FALSE }
};
static const PodHandlerParamInfo p_call[] = {
    { "interface", "string", "Interface suffix (e.g. \"Edit\") or full name", TRUE },
    { "method",    "string", "D-Bus method name", TRUE },
    { "signature", "string", "Input tuple signature, e.g. \"(xxs)\"", TRUE },
    { "args",      "string", "GVariant text matching signature, e.g. \"(10, 20, '')\"", FALSE }
};

#define HROW(h, ifc, m, sig, d, p, r) \
    { h, ifc, m, sig, d, p, G_N_ELEMENTS(p), r, G_N_ELEMENTS(r) }
#define HROW_NP(h, ifc, m, sig, d, r) \
    { h, ifc, m, sig, d, NULL, 0, r, G_N_ELEMENTS(r) }
#define HROW_NR(h, ifc, m, sig, d, p) \
    { h, ifc, m, sig, d, p, G_N_ELEMENTS(p), NULL, 0 }

const CmacsHandlerDesc cmacs_handler_table[] = {
    /* Core (org.cmacs.Editor1) */
    HROW   ("eval",              NULL, "Eval",            "(s)",   "Evaluate an Elisp expression",             p_code,       r_result),
    HROW_NR("find_file",         NULL, "FindFile",        "(s)",   "Open a file by path",                      p_path),
    HROW_NR("message",           NULL, "Message",         "(s)",   "Show a message in the minibuffer",         p_text),
    HROW   ("gi_require",        NULL, "GiRequire",       "(ss)",  "Load a GObject Introspection namespace",   p_gi_require, r_ok),
    HROW   ("gi_call",           NULL, "GiCall",          "(ssas)","Call a GObject Introspection function",     p_gi_call,    r_result),
    HROW   ("gi_list_functions", NULL, "GiListFunctions", "(s)",   "List functions in a GI namespace",          p_namespace,  r_result),

    /* Events (org.cmacs.Editor1.Events) */
    HROW_NP("event_types",  "Events", "EventTypes", "()",  "List the event taxonomy",            r_result),
    HROW_NP("categories",   "Events", "Categories", "()",  "List enabled event categories",      r_result),
    HROW   ("recent",       "Events", "Recent",     "(i)", "Tail recent events as JSON",         p_count, r_result),

    /* Edit (org.cmacs.Editor1.Edit) */
    HROW   ("get_content",     "Edit", "GetContent",    "(s)",     "Get a buffer's content",                p_buffer,       r_result),
    HROW   ("set_content",     "Edit", "SetContent",    "(ss)",    "Replace a buffer's content",            p_set_content,  r_result),
    HROW   ("edit_exact",      "Edit", "EditExact",     "(sssb)",  "Replace exact text in a buffer",        p_edit_exact,   r_result),
    HROW   ("edit_replace",    "Edit", "Replace",       "(sss)",   "Regexp replace in a buffer",            p_edit_replace, r_result),
    HROW   ("edit_search",     "Edit", "Search",        "(ss)",    "Regexp search in a buffer",             p_edit_search,  r_result),
    HROW   ("goto_line",       "Edit", "GotoLine",      "(si)",    "Go to a line number",                   p_goto_line,    r_result),
    HROW   ("get_org_content", "Edit", "GetOrgContent", "(ssibb)", "Extract an org tree as JSON",           p_get_org,      r_result),
    HROW   ("insert_org",      "Edit", "InsertOrg",     "(ssa{ss})","Insert an org block with options",     p_insert_org,   r_result),

    /* Input (org.cmacs.Editor1.Input) */
    HROW   ("send_keys",       "Input", "SendKeys",       "(s)", "Execute a keyboard macro",          p_keys,    r_ok),
    HROW   ("execute_command", "Input", "ExecuteCommand", "(s)", "Run an interactive command",        p_command, r_result),

    /* Text (org.cmacs.Editor1.Text) */
    HROW   ("insert",   "Text", "Insert", "(ss)",  "Insert text at point",         p_insert,   r_result),
    HROW   ("delete",   "Text", "Delete", "(xxs)", "Delete a region, return text", p_delete,   r_result),
    HROW   ("get_line", "Text", "Line",   "(xs)",  "Get a line by number",         p_get_line, r_result),
    HROW   ("append",   "Text", "Append", "(ss)",  "Append text to a buffer",      p_append,   r_result),

    /* BufferManager (org.cmacs.Editor1.BufferManager) */
    HROW_NP("list_buffers",    "BufferManager", "List",        "()",  "List all buffer names",        r_result),
    HROW   ("buffer_exists",   "BufferManager", "Find",        "(s)", "Check a buffer exists",        p_buffer, r_exists),
    HROW_NP("current_buffer",  "BufferManager", "Current",     "()",  "Get the current buffer name",  r_result),
    HROW   ("buffer_filename", "BufferManager", "FilenameFor", "(s)", "Get a buffer's file path",     p_buffer, r_result),
    HROW   ("buffer_point",    "BufferManager", "PointFor",    "(s)", "Get a buffer's point",         p_buffer, r_result_int),
    HROW   ("buffer_modified", "BufferManager", "ModifiedP",   "(s)", "Is a buffer modified?",        p_buffer, r_modified),
    HROW   ("kill_buffer",     "BufferManager", "Kill",        "(s)", "Kill a buffer",                p_buffer, r_ok),
    HROW_NP("save_current",    "BufferManager", "SaveCurrent", "()",  "Save the current buffer",      r_ok),
    HROW   ("create_buffer",   "BufferManager", "Create",      "(s)", "Create a buffer",              p_name,   r_ok),
    HROW   ("switch_buffer",   "BufferManager", "Switch",      "(s)", "Switch to a buffer",           p_name,   r_ok),
    HROW   ("save_buffer",     "BufferManager", "Save",        "(s)", "Save a buffer to its file",    p_name,   r_ok),

    /* Nav (org.cmacs.Editor1.Nav) */
    HROW_NP("point", "Nav", "Point", "()",   "Current line and column", r_point),
    HROW   ("goto",  "Nav", "Goto",  "(xx)", "Go to line and column",   p_goto_xy, r_result),

    /* File (org.cmacs.Editor1.File) */
    HROW   ("file_open",    "File", "Open",   "(s)", "Open a file",                 p_path,     r_result),
    HROW   ("file_save",    "File", "Save",   "(s)", "Save a file (empty=current)", p_path_opt, r_result),
    HROW   ("file_close",   "File", "Close",  "(s)", "Close a buffer (empty=current)", p_buffer, r_result),
    HROW   ("recent_files", "File", "Recent", "(i)", "List recent file paths",      p_count,    r_result),

    /* Search (org.cmacs.Editor1.Search) */
    HROW   ("search",         "Search", "Search",  "(s)",  "Find a pattern, return count", p_pattern,      r_result),
    HROW   ("search_replace", "Search", "Replace", "(ss)", "Replace a pattern",            p_search_replace, r_result),
    HROW   ("occur",          "Search", "Occur",   "(s)",  "List all matches",             p_pattern,      r_result),

    /* Clipboard (org.cmacs.Editor1.Clipboard) */
    HROW   ("copy",           "Clipboard", "Copy",         "(xx)", "Copy a region to the kill ring", p_region,        r_result),
    HROW   ("cut",            "Clipboard", "Cut",          "(xx)", "Cut a region to the kill ring",  p_region,        r_result),
    HROW_NP("paste",          "Clipboard", "Paste",        "()",   "Paste from the kill ring",       r_result),
    HROW_NP("clipboard_list", "Clipboard", "List",         "()",   "List kill-ring entries",         r_result),
    HROW   ("clipboard_put",  "Clipboard", "Put",          "(s)",  "Add text to the kill ring",      p_text,          r_result),
    HROW   ("put_selection",  "Clipboard", "PutSelection", "(ss)", "Set a named X11 selection",      p_put_selection, r_result),
    HROW_NP("clipboard_get",  "Clipboard", "Get",          "()",   "Get the clipboard text",         r_result),
    HROW   ("get_selection",  "Clipboard", "GetSelection", "(s)",  "Get a named X11 selection",      p_selection,     r_result),

    /* Bookmark (org.cmacs.Editor1.Bookmark) */
    HROW   ("bookmark_set",    "Bookmark", "Set",    "(s)", "Set a bookmark at point", p_name, r_result),
    HROW_NP("bookmark_list",   "Bookmark", "List",   "()",  "List bookmarks",          r_result),
    HROW   ("bookmark_jump",   "Bookmark", "Jump",   "(s)", "Jump to a bookmark",      p_name, r_result),
    HROW   ("bookmark_delete", "Bookmark", "Delete", "(s)", "Delete a bookmark",       p_name, r_result),

    /* Config (org.cmacs.Editor1.Config) */
    HROW   ("config_set", "Config", "Set",   "(ss)", "Set a variable",      p_config_set, r_result),
    HROW   ("config_get", "Config", "Get",   "(s)",  "Get a variable",      p_variable,   r_result),
    HROW   ("theme",      "Config", "Theme", "(s)",  "Load a theme",        p_name,       r_result),
    HROW   ("font",       "Config", "Font",  "(si)", "Set the font",        p_font,       r_result),
    HROW   ("mode",       "Config", "Mode",  "(s)",  "Enable a major mode", p_name,       r_result),

    /* Package (org.cmacs.Editor1.Package) */
    HROW   ("package_install", "Package", "Install", "(s)", "Install a package",       p_name, r_result),
    HROW   ("package_remove",  "Package", "Remove",  "(s)", "Remove a package",        p_name, r_result),
    HROW_NP("package_list",    "Package", "List",    "()",  "List installed packages", r_result),
    HROW_NP("package_refresh", "Package", "Refresh", "()",  "Refresh package lists",   r_result),

    /* Project (org.cmacs.Editor1.Project) */
    HROW   ("grep",         "Project", "Grep",      "(ss)", "Grep a directory",           p_grep,         r_result),
    HROW   ("project_find", "Project", "Find",      "(ss)", "Find a file in a directory", p_project_find, r_result),
    HROW_NP("project_root", "Project", "Root",      "()",   "Project root directory",     r_result),
    HROW   ("compile",      "Project", "Compile",   "(s)",  "Run a compile command",      p_command,      r_result),
    HROW_NP("next_error",   "Project", "NextError", "()",   "Jump to the next error",     r_result),
    HROW_NP("prev_error",   "Project", "PrevError", "()",   "Jump to the previous error", r_result),
    HROW_NP("list_files",   "Project", "ListFiles", "()",   "List project files",         r_result),
    HROW   ("read_file",    "Project", "ReadFile",  "(s)",  "Read a file's content",      p_path,         r_result),
    HROW   ("write_file",   "Project", "WriteFile", "(ss)", "Write a file's content",     p_write_file,   r_ok),

    /* VC (org.cmacs.Editor1.VC) */
    HROW_NP("vc_status", "VC", "Status", "()",   "VCS status output",  r_result),
    HROW   ("vc_diff",   "VC", "Diff",   "(s)",  "Diff a file or tree", p_file_opt, r_result),
    HROW   ("vc_log",    "VC", "Log",    "(is)", "Git log",             p_vc_log,   r_result),
    HROW   ("vc_blame",  "VC", "Blame",  "(s)",  "Git blame a file",    p_path,     r_result),

    /* Debug (org.cmacs.Editor1.Debug) */
    HROW_NP("backtrace",         "Debug", "Backtrace",        "()",  "Current call stack",      r_result),
    HROW_NP("memory_info",       "Debug", "MemoryInfo",       "()",  "GC and memory stats",     r_result),
    HROW_NP("list_hooks",        "Debug", "ListHooks",        "()",  "Active hooks",            r_result),
    HROW_NP("describe_mode",     "Debug", "DescribeMode",     "()",  "Major and minor modes",   r_result),
    HROW   ("describe_function", "Debug", "DescribeFunction", "(s)", "Help for a function",     p_symbol, r_result),
    HROW   ("describe_variable", "Debug", "DescribeVariable", "(s)", "Help for a variable",     p_symbol, r_result),
    HROW   ("apropos",           "Debug", "Apropos",          "(s)", "Symbols matching a pattern", p_pattern, r_result),
    HROW   ("completions",       "Debug", "Completions",      "(s)", "Completions for a prefix", p_prefix, r_result),
    HROW_NP("profiler_start",    "Debug", "ProfilerStart",    "()",  "Start the CPU profiler",  r_result),
    HROW_NP("profiler_stop",     "Debug", "ProfilerStop",     "()",  "Stop the profiler",       r_result),
    HROW_NP("profiler_report",   "Debug", "ProfilerReport",   "()",  "Profiler report",         r_result),

    /* Instance (org.cmacs.Editor1.Instance) */
    HROW_NP("info",     "Instance", "Info",     "()", "Instance info as JSON",      r_result),
    HROW_NP("features", "Instance", "Features", "()", "Compiled-in feature list",   r_result),

    /* Log (org.cmacs.Editor1.Log) */
    HROW   ("recent_messages", "Log", "RecentMessages", "(i)", "Tail of *Messages*", p_count, r_result),

    /* Generic escape hatch (any interface, incl. build-gated subsystems) */
    HROW   ("call", NULL, NULL, NULL, "Call any cmacs D-Bus method by signature", p_call, r_result),

    { NULL, NULL, NULL, NULL, NULL, NULL, 0, NULL, 0 }
};

#undef HROW
#undef HROW_NP
#undef HROW_NR

/* ================================================================== */
/* Shared helpers                                                     */
/* ================================================================== */

gchar *
pod_cmacs_full_iface(const gchar *suffix)
{
    if (suffix == NULL || *suffix == '\0')
        return g_strdup(CMACS_IFACE_CORE);
    return g_strconcat(CMACS_IFACE_CORE ".", suffix, NULL);
}

const CmacsEventDesc *
pod_cmacs_event_lookup(const gchar *member)
{
    guint i;

    if (member == NULL)
        return NULL;
    for (i = 0; cmacs_event_table[i].event_name != NULL; i++)
        if (g_strcmp0(cmacs_event_table[i].member, member) == 0)
            return &cmacs_event_table[i];
    return NULL;
}

const CmacsHandlerDesc *
pod_cmacs_handler_lookup(const gchar *handler)
{
    guint i;

    if (handler == NULL)
        return NULL;
    for (i = 0; cmacs_handler_table[i].handler != NULL; i++)
        if (g_strcmp0(cmacs_handler_table[i].handler, handler) == 0)
            return &cmacs_handler_table[i];
    return NULL;
}

void
pod_cmacs_add_sv(GVariantBuilder *b,
                 const gchar     *name,
                 GVariant        *value)
{
    if (value == NULL)
    {
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name), g_variant_new_string(""));
        return;
    }

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ||
        g_variant_is_of_type(value, G_VARIANT_TYPE_OBJECT_PATH) ||
        g_variant_is_of_type(value, G_VARIANT_TYPE_SIGNATURE))
    {
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name),
                              pod_variant_new_string_lossy(g_variant_get_string(value, NULL)));
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
    {
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name),
                              pod_variant_new_string_lossy(g_variant_get_boolean(value)
                                                       ? "true" : "false"));
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
    {
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name),
                              g_variant_new_int32(g_variant_get_int32(value)));
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32))
    {
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name),
                              g_variant_new_int32((gint)g_variant_get_uint32(value)));
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
    {
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name),
                              g_variant_new_int32((gint)g_variant_get_int64(value)));
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64))
    {
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name),
                              g_variant_new_int32((gint)g_variant_get_uint64(value)));
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
    {
        gchar *s = g_strdup_printf("%g", g_variant_get_double(value));
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name), pod_variant_new_string_lossy(s));
        g_free(s);
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING_ARRAY))
    {
        gchar **sv     = g_variant_dup_strv(value, NULL);
        gchar  *joined = g_strjoinv("\n", sv);
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name), pod_variant_new_string_lossy(joined));
        g_free(joined);
        g_strfreev(sv);
    }
    else
    {
        gchar *p = g_variant_print(value, FALSE);
        g_variant_builder_add(b, "{@sv}", pod_variant_new_string_lossy(name), pod_variant_new_string_lossy(p));
        g_free(p);
    }
}

gchar *
pod_cmacs_member_to_event(const gchar *member)
{
    GString     *out;
    const gchar *p;

    if (member == NULL || *member == '\0')
        return g_strdup("on_event");

    out = g_string_new("on");
    for (p = member; *p != '\0'; p++)
    {
        if (g_ascii_isupper(*p))
        {
            g_string_append_c(out, '_');
            g_string_append_c(out, g_ascii_tolower(*p));
        }
        else
        {
            g_string_append_c(out, *p);
        }
    }
    return g_string_free(out, FALSE);
}

GDBusConnection *
pod_cmacs_connection(PodCmacsModule *self)
{
    if (self->connection == NULL)
        self->connection = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    return self->connection;
}

/* ================================================================== */
/* GObject type registration                                          */
/* ================================================================== */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodCmacsModule, pod_cmacs_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_cmacs_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_cmacs_module_event_handler_init))

enum
{
    PROP_0,
    PROP_BUS_NAME,
    N_CMACS_PROPERTIES
};

static GParamSpec *cmacs_properties[N_CMACS_PROPERTIES] = { NULL };

/* ================================================================== */
/* PodModule virtual method overrides                                 */
/* ================================================================== */

static const gchar *
pod_cmacs_module_get_name(PodModule *module)
{
    (void)module;
    return "cmacs";
}

static const gchar *
pod_cmacs_module_get_description(PodModule *module)
{
    (void)module;
    return "cmacs editor bridge: D-Bus event source (files, buffers, text, "
           "frames) and command handler (eval, edit, navigate, ...)";
}

static const gchar *
pod_cmacs_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  cmacs:\n"
        "    enabled: true\n";
}

/*
 * Generate the EVENTS and HANDLERS sections of the help text from the
 * descriptor tables so help, LSP hints, and runtime behaviour share one
 * source of truth. Cached for the module's lifetime.
 */
static const gchar *
pod_cmacs_module_get_help(PodModule *module)
{
    static gsize  once = 0;
    static gchar *help = NULL;

    (void)module;

    if (g_once_init_enter(&once))
    {
        GString *s = g_string_new(NULL);
        guint    i;
        guint    j;

        g_string_append(s,
            "CONFIG\n"
            "  cmacs:\n"
            "    enabled: true\n"
            "\n"
            "  No module-level YAML configuration. Target a specific editor\n"
            "  instance via the DSL constructor argument.\n"
            "\n"
            "CONSTRUCTOR\n"
            "  new([bus_name])   Connect to a cmacs editor on the session bus\n"
            "    bus_name (string, optional): D-Bus well-known name of the target\n"
            "      instance. Default: org.cmacs.Editor (the primary instance). Use\n"
            "      a per-PID name like org.cmacs.Editor.Pid12345 to target one.\n"
            "\n"
            "EVENTS (source)\n");

        for (i = 0; cmacs_event_table[i].event_name != NULL; i++)
        {
            const CmacsEventDesc *e = &cmacs_event_table[i];

            g_string_append_printf(s, "  %-26s %s\n", e->event_name, e->desc);
            if (e->n_fields > 0)
            {
                g_string_append(s, "    Data: ");
                for (j = 0; j < e->n_fields; j++)
                    g_string_append_printf(s, "%s%s (%s)",
                                           j > 0 ? ", " : "",
                                           e->fields[j].name,
                                           e->fields[j].type_name);
                g_string_append_c(s, '\n');
            }
        }

        g_string_append(s,
            "\n"
            "  Any cmacs signal not listed above surfaces as on_<member> (snake\n"
            "  case) carrying arg0..argN. The on_event firehose carries every\n"
            "  editor event; match it and read event->category / event->name.\n"
            "\n"
            "HANDLERS\n");

        for (i = 0; cmacs_handler_table[i].handler != NULL; i++)
        {
            const CmacsHandlerDesc *h = &cmacs_handler_table[i];

            g_string_append_printf(s, "  %s(", h->handler);
            for (j = 0; j < h->n_params; j++)
                g_string_append_printf(s, "%s%s", j > 0 ? ", " : "",
                                       h->params[j].name);
            g_string_append_printf(s, ")  %s\n", h->desc);

            if (h->n_returns > 0)
            {
                g_string_append(s, "    -> { ");
                for (j = 0; j < h->n_returns; j++)
                    g_string_append_printf(s, "%s%s", j > 0 ? ", " : "",
                                           h->returns[j].name);
                g_string_append(s, " }\n");
            }
        }

        g_string_append(s,
            "\n"
            "EXAMPLES\n"
            "  pod c = cmacs->new();                 # the primary instance\n"
            "  pod c2 = cmacs->new(\"org.cmacs.Editor.Pid12345\");\n"
            "\n"
            "  # React to editor activity\n"
            "  c->on_file_opened    => log->write_info(\"opened {event->path}\");\n"
            "  c->on_buffer_switched\n"
            "    => log->write_info(\"buffer {event->previous} -> {event->name}\");\n"
            "\n"
            "  # Drive the editor\n"
            "  c->on_file_opened => cmacs->message(\"loaded {event->path}\");\n"
            "  res r := timer->on_tick => cmacs->eval(\"(buffer-name)\");\n"
            "  c->on_x => cmacs->edit_exact(\"\", \"TODO\", \"DONE\", \"true\");\n"
            "\n"
            "NOTES\n"
            "  - Connects to the session bus. cmacs registers org.cmacs.Editor for\n"
            "    the primary instance; pass a per-PID name to target another.\n"
            "  - Booleans in event data are the strings \"true\"/\"false\" so they\n"
            "    compare cleanly in where-guards (event->modified == \"true\").\n"
            "  - eval runs arbitrary Elisp; call(iface, method, sig, args) invokes\n"
            "    any cmacs D-Bus method (e.g. build-gated browser/compositor APIs)\n"
            "    by signature, e.g. cmacs->call(\"Text\", \"Delete\", \"(xxs)\",\n"
            "    \"(10, 20, '')\").\n"
            "  - Event matching is by string; to bind a derived name with a hyphen\n"
            "    quote it, and prefer the on_event firehose for broad matches.\n");

        help = g_string_free(s, FALSE);
        g_once_init_leave(&once, 1);
    }

    return help;
}

static gboolean
pod_cmacs_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_cmacs_module_deactivate(PodModule *module)
{
    PodCmacsModule *self = POD_CMACS_MODULE(module);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_cmacs_module_configure(PodModule *module,
                           gpointer   config)
{
    /* No module-level config; per-pod options come via the constructor. */
    (void)module;
    (void)config;
}

static PodModule *
pod_cmacs_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    const gchar *bus_name = CMACS_DEFAULT_BUS;

    (void)self;
    (void)constructor_name;   /* always "new" */

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);

        if (arg != NULL && *arg != '\0')
            bus_name = arg;
    }

    return POD_MODULE(g_object_new(POD_TYPE_CMACS_MODULE,
                                   "bus-name", bus_name,
                                   NULL));
}

static const PodConstructorParamInfo cmacs_constructor_params[] = {
    {
        "bus_name",
        "string",
        "D-Bus well-known name of the target cmacs instance. Default: "
        "org.cmacs.Editor (the primary instance).",
        FALSE   /* optional */
    }
};

static const PodConstructorParamInfo *
pod_cmacs_module_get_constructor_params(PodModule *self,
                                        guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(cmacs_constructor_params);
    return cmacs_constructor_params;
}

/* ================================================================== */
/* GObject boilerplate                                                */
/* ================================================================== */

static void
pod_cmacs_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodCmacsModule *self = POD_CMACS_MODULE(object);

    switch (prop_id)
    {
    case PROP_BUS_NAME:
        g_value_set_string(value, self->bus_name);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_cmacs_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodCmacsModule *self = POD_CMACS_MODULE(object);

    switch (prop_id)
    {
    case PROP_BUS_NAME:
        g_free(self->bus_name);
        self->bus_name = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_cmacs_module_dispose(GObject *object)
{
    PodCmacsModule *self = POD_CMACS_MODULE(object);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    g_clear_object(&self->connection);

    G_OBJECT_CLASS(pod_cmacs_module_parent_class)->dispose(object);
}

static void
pod_cmacs_module_finalize(GObject *object)
{
    PodCmacsModule *self = POD_CMACS_MODULE(object);

    g_clear_pointer(&self->bus_name, g_free);

    G_OBJECT_CLASS(pod_cmacs_module_parent_class)->finalize(object);
}

static void
pod_cmacs_module_class_init(PodCmacsModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_cmacs_module_get_property;
    object_class->set_property = pod_cmacs_module_set_property;
    object_class->dispose      = pod_cmacs_module_dispose;
    object_class->finalize     = pod_cmacs_module_finalize;

    module_class->get_name               = pod_cmacs_module_get_name;
    module_class->get_description         = pod_cmacs_module_get_description;
    module_class->get_config_example     = pod_cmacs_module_get_config_example;
    module_class->get_help               = pod_cmacs_module_get_help;
    module_class->activate               = pod_cmacs_module_activate;
    module_class->deactivate             = pod_cmacs_module_deactivate;
    module_class->configure              = pod_cmacs_module_configure;
    module_class->create_instance        = pod_cmacs_module_create_instance;
    module_class->get_constructor_params = pod_cmacs_module_get_constructor_params;

    cmacs_properties[PROP_BUS_NAME] =
        g_param_spec_string("bus-name",
                            "Bus name",
                            "D-Bus well-known name of the target cmacs instance",
                            CMACS_DEFAULT_BUS,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class,
                                      N_CMACS_PROPERTIES,
                                      cmacs_properties);
}

static void
pod_cmacs_module_init(PodCmacsModule *self)
{
    self->bus_name        = NULL;   /* set via construct property */
    self->monitoring      = FALSE;
    self->connection      = NULL;
    self->subscription_id = 0;
}

/* ================================================================== */
/* Module entry point                                                 */
/* ================================================================== */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_CMACS_MODULE;
}
