/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from libbtparse 0.89 (Text::BibTeX 0.89, Gregory P. Ward) and Biber 2.21's lib/Biber/Input/file/bibtex.pm. */
/* The .bib reader of NuTeX's Biber: see biber_bib.h.
 *
 * The first part is libbtparse 0.89 (Text-BibTeX-0.89/btparse/src) rewritten with its state in a struct: the DLG scanner
 * (scan.c, pccts/dlgauto.h) with the generated tables, the lexical actions (lex_auxiliary.c), the PCCTS parser (bibtex.c with
 * the macros of pccts/antlr.h, ast.h, ast.c and err.h), syntax error messages (parse_auxiliary.c), error reporting (error.c),
 * post-processing (postprocess.c), the macro table (macros.c, sym.c) and bt_split_list (names.c). Function names follow
 * libbtparse's so the two can be read side by side. Where libbtparse ends the process (exit, abort, a failed assertion),
 * the parse unwinds to bbt_read_file, which reports BBT_READ_FATAL.
 *
 * The second part is the Perl around it: Text::BibTeX's XS (ast_to_hash) and accessors, and Biber's preprocess_file,
 * parse_decode and the parse loop of cache_data. */
#include "biber_bib.h"

#include "biber_recode.h"
#include "biber_str.h"
#include "biber_uni.h"
#include "biber_xalloc.h"

#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------------------------------
 * libbtparse's constants */

/* Entry metatypes and AST node types (btparse.h). */
typedef enum {
    BT_BTE_UNKNOWN,
    BT_BTE_REGULAR,
    BT_BTE_COMMENT,
    BT_BTE_PREAMBLE,
    BT_BTE_MACRODEF
} BtMetatype;

typedef enum {
    BT_AST_BOGUS,
    BT_AST_ENTRY,
    BT_AST_KEY,
    BT_AST_FIELD,
    BT_AST_STRING,
    BT_AST_NUMBER,
    BT_AST_MACRO
} BtNodetype;

/* String options (btparse.h). */
enum {
    BTO_CONVERT = 1,
    BTO_EXPAND = 2,
    BTO_PASTE = 4,
    BTO_COLLAPSE = 8,
    BTO_NOSTORE = 16,
    BTO_FULL = BTO_CONVERT | BTO_EXPAND | BTO_PASTE | BTO_COLLAPSE,
    BTO_MACRO = BTO_CONVERT | BTO_EXPAND | BTO_PASTE,
    BTO_MINIMAL = 0,
    BTO_STRINGMASK = BTO_CONVERT | BTO_EXPAND | BTO_PASTE | BTO_COLLAPSE
};

/* Error classes (btparse.h, error.c). */
typedef enum {
    BTERR_NOTIFY,
    BTERR_CONTENT,
    BTERR_LEXWARN,
    BTERR_USAGEWARN,
    BTERR_LEXERR,
    BTERR_SYNTAX,
    BTERR_USAGEERR,
    BTERR_INTERNAL,
    BT_NUM_ERRCLASSES
} BtErrclass;

static const char *const bt_errclass_names[BT_NUM_ERRCLASSES] = {
    NULL, "warning", "warning", "warning", "error", "syntax error", "fatal error", "internal error"
};

/* Tokens (tokens.h). */
enum {
    BT_TOK_EOF = 1,
    BT_TOK_AT = 2,
    BT_TOK_COMMENT = 4,
    BT_TOK_NUMBER = 9,
    BT_TOK_NAME = 10,
    BT_TOK_LBRACE = 11,
    BT_TOK_RBRACE = 12,
    BT_TOK_ENTRY_OPEN = 13,
    BT_TOK_ENTRY_CLOSE = 14,
    BT_TOK_EQUALS = 15,
    BT_TOK_HASH = 16,
    BT_TOK_COMMA = 17,
    BT_TOK_STRING = 25,
    BT_NUM_TOKENS = 27
};

/* zztokens[] (err.c) after fix_token_names() (parse_auxiliary.c), which bt_initialize() calls when Text::BibTeX loads. */
static const char *const bt_token_names[BT_NUM_TOKENS] = {
    "Invalid", "@", "\"@\"", "\\n", "COMMENT", "[\\ \\r\\t]+", "~[\\@\\n\\ \\r\\t]+", "\\n", "[\\ \\r\\t]+", "number",
    "name (entry type, key, field, or macro name)", "left brace (\"{\")", "right brace (\"}\")",
    "start of entry (\"{\" or \"(\")", "end of entry (\"}\" or \")\")", "\"=\"", "\"#\"", "\",\"", "\"",
    "\\n~[\\n\\{\\}\\(\\)\"\\]*", "[\\r\\t]", "\\{", "\\}", "\\(", "\\)", "quoted string ({...} or \"...\")",
    "~[\\n\\{\\}\\(\\)\"]+"
};

/* The token sets of err.c (zzSET_SIZE 4 bytes each) and the resynchronisation sets. */
static const unsigned char bt_zzerr1[4] = {0x0, 0x20, 0x0, 0x2};
static const unsigned char bt_zzerr2[4] = {0x0, 0x6, 0x0, 0x0};
static const unsigned char bt_zzerr3[4] = {0x0, 0x46, 0x0, 0x2};
static const unsigned char bt_zzerr4[4] = {0x0, 0x44, 0x0, 0x0};
static const unsigned char bt_zzerr5[4] = {0x0, 0x6, 0x0, 0x2};
static const unsigned char bt_setwd1[BT_NUM_TOKENS] = {0x0, 0x7, 0x6, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x28, 0x38, 0x0, 0x0,
                                                       0x0, 0xd0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x20,
                                                       0x0};
static const unsigned char bt_setwd2[BT_NUM_TOKENS] = {0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
                                                       0x0, 0x7, 0x0, 0x4, 0x7, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
                                                       0x0};

enum {
    BT_LEXBUFSIZE = 2000,     /* ZZLEXBUFSIZE */
    BT_STACKSIZE = 400,       /* ZZA_STACKSIZE and ZZAST_STACKSIZE */
    BT_MAX_ERROR = 1024,      /* MAX_ERROR */
    BT_STRING_SIZE = 400960,  /* the symbol table's string space (macros.c), never reclaimed */
    BT_NUM_MACROS = 5449,     /* the symbol table's hash size (macros.c) */
    BT_DFA_STATES = 38
};

/* The DLG tables of scan.c: the character classes of the three modes (indexed by character + 1, EOF being -1) and the
 * automaton. */
static const unsigned char bt_shift0[257] = {
    0, 5, 5, 5, 5, 5, 5, 5, 5, 5, 4, 2, 5, 5, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 4, 5, 5, 5, 5, 3, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 1, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
};
static const unsigned char bt_shift1[257] = {
    0, 14, 14, 14, 14, 14, 14, 14, 14, 14, 3, 1, 14, 14, 3, 14, 14, 14, 14, 14, 14, 14, 14, 14,
    14, 14, 14, 14, 14, 14, 14, 14, 14, 3, 5, 13, 11, 5, 2, 5, 14, 8, 9, 5, 5, 12, 5, 5,
    5, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 10, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 14, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 6, 5, 7, 5, 14, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
};
static const unsigned char bt_shift2[257] = {
    0, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 1, 3, 3, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 8, 3, 3, 3, 3, 3, 6, 7, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 9, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 4, 3, 5, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
};
static const unsigned char *const bt_shift[3] = {bt_shift0, bt_shift1, bt_shift2};

static const unsigned char bt_dfa[BT_DFA_STATES][16] = {
    {1, 2, 3, 4, 5, 6, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 7, 8, 9, 7, 9, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 5, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 6, 38, 6, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 7, 8, 7, 7, 7, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 7, 8, 9, 7, 9, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 25, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 38},
    {38, 38, 38, 14, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 15, 16, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 16, 16, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 25, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 38},
    {28, 29, 30, 31, 32, 33, 34, 35, 36, 31, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 37, 37, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 31, 31, 38, 38, 38, 38, 38, 31, 38, 38, 38, 38, 38, 38},
    {38, 38, 31, 31, 38, 38, 38, 38, 38, 31, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
    {38, 38, 37, 37, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38},
};

/* accepts[]: the action of each state (0 is zzerraction). */
static const unsigned char bt_accepts[BT_DFA_STATES + 1] = {
    0, 1, 2, 3, 6, 5, 6, 0, 4, 6, 0, 7, 8, 0, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 9, 0, 0, 21, 22, 23, 29, 24, 25, 26, 27, 28, 22, 0
};

/* The first state of each mode (dfa_base[]). */
static const unsigned char bt_dfa_base[3] = {0, 10, 27};

enum {
    BT_MODE_START = 0,
    BT_MODE_LEX_ENTRY = 1,
    BT_MODE_LEX_STRING = 2
};

/* ---------------------------------------------------------------------------------------------------------------------
 * State */

typedef struct BtAst {
    struct BtAst *right;
    struct BtAst *down;
    const char *filename;
    int line;
    int offset;
    BtNodetype nodetype;
    BtMetatype metatype;
    char *text;               /* malloc'd, or NULL */
    struct BtAst *all_next;   /* every node of a parse, for freeing */
} BtAst;

typedef struct {
    int line;
    int offset;
    int token;
    char *text;               /* points into the lexical buffer, as libbtparse's Attrib does */
} BtAttrib;

/* A macro (sym.c's Sym, with its text). */
typedef struct BtMacro {
    char *name;
    char *text;
    unsigned int hash;
    struct BtMacro *next;     /* in its hash chain */
} BtMacro;

struct BbtContext {
    BtMacro *table[BT_NUM_MACROS];
    size_t string_space_used; /* bytes of sym.c's string table used so far (names, NUL included) */
    int resynch_consumed;     /* zzresynch's static "consumed" */
    BStr err;                 /* what libbtparse wrote to stderr */
};

typedef enum {
    BT_TOPLEVEL,
    BT_AFTER_AT,
    BT_AFTER_TYPE,
    BT_IN_COMMENT,
    BT_IN_ENTRY
} BtEntryState;

/* The state of one parse (one file): the globals of libbtparse's scanner and parser. */
typedef struct {
    BbtContext *ctx;
    const char *filename;     /* InputFilename */
    /* input (the FILE*) */
    const unsigned char *in;
    size_t in_n;
    size_t in_pos;
    bool eof_seen;            /* feof() */
    /* DLG */
    unsigned char *lextext;   /* zzlextext (= zztoktext) */
    int bufsize;
    unsigned char *begexpr;
    unsigned char *endexpr;
    unsigned char *nextpos;
    int begcol;
    int endcol;
    int line;
    int real_line;
    int ch;                   /* zzchar */
    int charfull;
    int cls;                  /* zzclass */
    int mode;                 /* zzauto */
    int add_erase;
    int bufovf;
    int token;                /* zztoken: NLA and LA(1) */
    /* lex_auxiliary.c */
    BtEntryState entry_state;
    char entry_opener;
    BtMetatype entry_metatype;
    int junk_count;
    char string_opener;
    int brace_depth;
    int paren_depth;
    int string_start;
    int apparent_runaway;
    /* the parser's stacks */
    int asp;
    BtAttrib astack[BT_STACKSIZE];
    int ast_sp;
    BtAst *ast_stack[BT_STACKSIZE];
    BtAst *all_nodes;
    /* error.c */
    int errclass_counts[BT_NUM_ERRCLASSES];
    /* zzFAIL's static text buffer */
    char fail_text[BT_LEXBUFSIZE + 2];
    /* the unwinding of a fatal error */
    jmp_buf fatal_jump;
    bool can_jump;            /* fatal_jump is set (a parse); false for split_list and add_macro_text */
    char *fatal_message;
    /* the entries converted so far (freed if the parse ends fatally) */
    struct TbRawEntry *raw;
    size_t raw_count;
} Bt;

/* ---------------------------------------------------------------------------------------------------------------------
 * Fatal ends: where libbtparse calls exit() or abort(), or an assertion fails. */

static void bt_fatal(Bt *b, const char *format, ...) __attribute__((noreturn, format(printf, 2, 3)));
static void bt_fatal(Bt *b, const char *format, ...) {
    BStr text = {0};
    va_list args;
    va_start(args, format);
    va_list again;
    va_copy(again, args);
    int n = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (n < 0) {
        va_end(again);
        bstr_adds(&text, "libbtparse stops the run");
    } else {
        bstr_reserve(&text, (size_t)n);
        vsnprintf(text.data, (size_t)n + 1, format, again);
        va_end(again);
        text.length = (size_t)n;
    }
    b->fatal_message = bstr_take(&text);
    longjmp(b->fatal_jump, 1);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * error.c: messages, written as print_error() writes them, into the context's stderr buffer */

/* What vsnprintf(error_buf, MAX_ERROR, fmt, ...) leaves when the format is a message that was itself built by the caller
 * (syntax_error(msg) passes msg as the format): "%%" becomes "%". A message holding another conversion makes libbtparse
 * read arguments that were never passed (undefined behaviour); such text is kept as it is. */
static void bt_format_message(char *out, size_t out_size, const char *message, bool message_is_format) {
    size_t o = 0;
    size_t i = 0;
    while (message[i] != 0 && o + 1 < out_size) {
        if (message_is_format && message[i] == '%' && message[i + 1] == '%') {
            out[o] = '%';
            o += 1;
            i += 2;
            continue;
        }
        out[o] = message[i];
        o += 1;
        i += 1;
    }
    out[o] = 0;
}

/* report_error() + print_error(). `message` is the formatted text (cut at MAX_ERROR - 1 bytes here). */
static void bt_report(Bt *b, BtErrclass errclass, const char *filename, int line, const char *item_desc, int item,
                      const char *message, bool message_is_format) {
    char buffer[BT_MAX_ERROR + 1];
    bt_format_message(buffer, BT_MAX_ERROR, message, message_is_format);
    b->errclass_counts[errclass] += 1;
    BStr *err = &b->ctx->err;
    bool something_printed = false;
    if (filename != NULL) {
        bstr_adds(err, filename);
        something_printed = true;
    }
    if (line > 0) {
        if (something_printed) {
            bstr_adds(err, ", ");
        }
        bstr_printf(err, "line %d", line);
        something_printed = true;
    }
    if (item_desc != NULL && item > 0) {
        if (something_printed) {
            bstr_adds(err, ", ");
        }
        bstr_printf(err, "%s %d", item_desc, item);
        something_printed = true;
    }
    const char *name = bt_errclass_names[errclass];
    if (name != NULL) {
        if (something_printed) {
            bstr_adds(err, ", ");
        }
        bstr_adds(err, name);
        something_printed = true;
    }
    if (something_printed) {
        bstr_adds(err, ": ");
    }
    bstr_adds(err, buffer);
    bstr_addc(err, '\n');
    if (!b->can_jump) {
        /* outside a parse (split_list, add_macro_text): the line only; bbt_split_list handles its abort itself */
        return;
    }
    if (errclass == BTERR_USAGEERR) {
        /* BTACT_CRASH: exit(1) */
        bt_fatal(b, "libbtparse ends the run (exit 1) after: fatal error: %s", buffer);
    }
    if (errclass == BTERR_INTERNAL) {
        /* BTACT_ABORT: abort() */
        bt_fatal(b, "libbtparse aborts the run after: internal error: %s", buffer);
    }
}

/* The same report for a context without a parse (split_list, add_macro_text). */
static void bt_report_ctx(BbtContext *ctx, BtErrclass errclass, const char *filename, int line, const char *item_desc,
                          int item, const char *message) {
    Bt dummy;
    memset(&dummy, 0, sizeof dummy);
    dummy.ctx = ctx;
    bt_report(&dummy, errclass, filename, line, item_desc, item, message, false);
}

static void bt_lexical_warning(Bt *b, const char *message) {
    bt_report(b, BTERR_LEXWARN, b->filename, b->line, NULL, -1, message, false);
}

static void bt_lexical_error(Bt *b, const char *message) {
    bt_report(b, BTERR_LEXERR, b->filename, b->line, NULL, -1, message, false);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * The macro table (macros.c, sym.c) */

/* sym.h's HASH_FUN: h = (h << 1) + tolower(c) over the name's chars (signed, as `char` is on x86-64). */
static unsigned int bt_macro_hash(const char *name) {
    unsigned int h = 0;
    for (const char *p = name; *p != 0; ++p) {
        int c = (signed char)*p;
        if (c >= 'A' && c <= 'Z') {
            c = c - 'A' + 'a';
        }
        h = (h << 1) + (unsigned int)c;
    }
    return h;
}

/* strcasecmp in the C or a UTF-8 locale: ASCII letters only. */
static bool bt_same_name(const char *a, const char *b) {
    size_t i = 0;
    while (true) {
        int x = (unsigned char)a[i];
        int y = (unsigned char)b[i];
        if (x >= 'A' && x <= 'Z') {
            x = x - 'A' + 'a';
        }
        if (y >= 'A' && y <= 'Z') {
            y = y - 'A' + 'a';
        }
        if (x != y) {
            return false;
        }
        if (x == 0) {
            return true;
        }
        i += 1;
    }
}

static BtMacro *bt_macro_get(BbtContext *ctx, const char *name) {
    unsigned int h = bt_macro_hash(name);
    for (BtMacro *m = ctx->table[h % BT_NUM_MACROS]; m != NULL; m = m->next) {
        if (m->hash == h && bt_same_name(name, m->name)) {
            return m;
        }
    }
    return NULL;
}

static void bt_macro_delete(BbtContext *ctx, BtMacro *macro) {
    BtMacro **link = &ctx->table[macro->hash % BT_NUM_MACROS];
    while (*link != NULL && *link != macro) {
        link = &(*link)->next;
    }
    if (*link == macro) {
        *link = macro->next;
    }
    free(macro->name);
    free(macro->text);
    free(macro);
}

/* bt_add_macro_text(). `b` is the parse it comes from (NULL from Perl's add_macro_text). Returns false when sym.c's string
 * table overflows, where the real library prints "sym: string table overflow" and exits. */
static bool bt_add_macro_text(BbtContext *ctx, Bt *b, const char *macro, const char *text, const char *filename,
                              int line) {
    BtMacro *old = bt_macro_get(ctx, macro);
    if (old != NULL) {
        BStr message = {0};
        bstr_printf(&message, "overriding existing definition of macro \"%s\"", macro);
        if (b != NULL) {
            bt_report(b, BTERR_CONTENT, filename, line, NULL, -1, bstr_cstr(&message), false);
        } else {
            bt_report_ctx(ctx, BTERR_CONTENT, filename, line, NULL, -1, bstr_cstr(&message));
        }
        bstr_free(&message);
        bt_macro_delete(ctx, old);
    }
    size_t name_length = strlen(macro);
    /* zzs_strdup: fails when the copy would reach the last two bytes of the table */
    if (ctx->string_space_used + name_length + 2 > BT_STRING_SIZE) {
        return false;
    }
    ctx->string_space_used += name_length + 1;
    BtMacro *m = xcalloc(1, sizeof *m);
    m->name = xstrdup(macro);
    m->text = xstrdup(text);
    m->hash = bt_macro_hash(macro);
    m->next = ctx->table[m->hash % BT_NUM_MACROS];
    ctx->table[m->hash % BT_NUM_MACROS] = m;
    return true;
}

/* bt_macro_text(): the text, or NULL with a warning when the macro is undefined. */
static const char *bt_macro_text(Bt *b, const char *macro, const char *filename, int line) {
    BtMacro *m = bt_macro_get(b->ctx, macro);
    if (m == NULL) {
        BStr message = {0};
        bstr_printf(&message, "undefined macro \"%s\"", macro);
        bt_report(b, BTERR_CONTENT, filename, line, NULL, -1, bstr_cstr(&message), false);
        bstr_free(&message);
        return NULL;
    }
    return m->text;
}

/* bt_macro_length() */
static int bt_macro_length(Bt *b, const char *macro) {
    BtMacro *m = bt_macro_get(b->ctx, macro);
    if (m == NULL) {
        return 0;
    }
    return (int)strlen(m->text);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * The scanner (dlgauto.h, scan.c, lex_auxiliary.c) */

static void bt_getc(Bt *b) {
    if (b->in_pos < b->in_n) {
        b->ch = b->in[b->in_pos];
        b->in_pos += 1;
    } else {
        b->ch = -1;
        b->eof_seen = true;
    }
    b->cls = bt_shift[b->mode][1 + b->ch];
}

static void bt_zzadvance(Bt *b) {
    bt_getc(b);
    b->charfull = 1;
    b->endcol += 1;
}

static void bt_zzmode(Bt *b, int mode) {
    b->mode = mode;
    b->cls = bt_shift[b->mode][1 + b->ch];
}

static void bt_zzskip(Bt *b) {
    b->add_erase = 1;
}

static void bt_zzmore(Bt *b) {
    b->add_erase = 2;
}

/* realloc_lex_buffer(): grows the buffer by `increment` (zeroed) and moves the pointers into it. */
static void bt_realloc_lex_buffer(Bt *b, int increment, unsigned char **lastpos) {
    ptrdiff_t beg = b->begexpr - b->lextext;
    ptrdiff_t end = b->endexpr - b->lextext;
    ptrdiff_t next = b->nextpos - b->lextext;
    b->lextext = xrealloc(b->lextext, (size_t)b->bufsize + (size_t)increment);
    memset(b->lextext + b->bufsize, 0, (size_t)increment);
    b->bufsize += increment;
    if (lastpos != NULL) {
        *lastpos = b->lextext + b->bufsize - 1;
    }
    b->begexpr = b->lextext + beg;
    b->endexpr = b->lextext + end;
    b->nextpos = b->lextext + next;
}

/* lex_auxiliary.h's ZZCOPY: the buffer grows by ZZLEXBUFSIZE when full. */
static void bt_zzcopy(Bt *b, unsigned char **lastpos) {
    if (b->nextpos >= *lastpos) {
        bt_realloc_lex_buffer(b, BT_LEXBUFSIZE, lastpos);
    }
    *b->nextpos = (unsigned char)b->ch;
    b->nextpos += 1;
}

static void bt_zzreplchar(Bt *b, unsigned char c) {
    if (b->begexpr < &b->lextext[b->bufsize - 1]) {
        b->begexpr[0] = c;
        b->begexpr[1] = 0;
    }
    b->endexpr = b->begexpr;
    b->nextpos = b->begexpr + 1;
}

static void bt_initialize_lexer_state(Bt *b) {
    bt_zzmode(b, BT_MODE_START);
    b->entry_state = BT_TOPLEVEL;
    b->entry_opener = 0;
    b->entry_metatype = BT_BTE_UNKNOWN;
    b->junk_count = 0;
}

static void bt_open_brace(Bt *b) {
    b->brace_depth += 1;
    bt_zzmore(b);
}

static void bt_end_string(Bt *b, char end_char) {
    char match = 0;
    if (end_char == '}') {
        match = '{';
    } else if (end_char == ')') {
        match = '(';
    } else {
        match = '"';
    }
    if (b->string_opener != match) {
        bt_fatal(b, "libbtparse aborts the run: assertion failed in end_string() (StringOpener == match)");
    }
    if (b->brace_depth > 0) {
        bt_lexical_error(b, "unbalanced braces: too many {'s");
        b->brace_depth = 0;
    }
    b->string_opener = 0;
    b->string_start = -1;
    b->token = BT_TOK_STRING;
    if (b->entry_state == BT_IN_COMMENT) {
        size_t len = strlen((const char *)b->lextext);
        if (b->lextext[0] == '(') {
            b->lextext[0] = '{';
            b->lextext[len - 1] = '}';
        }
        b->entry_state = BT_TOPLEVEL;
        bt_zzmode(b, BT_MODE_START);
    } else {
        bt_zzmode(b, BT_MODE_LEX_ENTRY);
    }
}

static void bt_start_string(Bt *b, char start_char) {
    b->string_opener = start_char;
    b->brace_depth = 0;
    b->paren_depth = 0;
    b->string_start = b->line;
    b->apparent_runaway = 0;
    if (start_char == '{') {
        bt_open_brace(b);
    }
    if (start_char == '(') {
        b->paren_depth += 1;
    }
    if (start_char == '"' && b->entry_state == BT_IN_COMMENT) {
        bt_lexical_error(b, "comment entries must be delimited by either braces or parentheses");
        b->entry_state = BT_TOPLEVEL;
        bt_zzmode(b, BT_MODE_START);
        return;
    }
    if (b->entry_state != BT_IN_ENTRY && b->entry_state != BT_IN_COMMENT) {
        bt_lexical_warning(b, "start of string seen at weird place");
    }
    bt_zzmore(b);
    bt_zzmode(b, BT_MODE_LEX_STRING);
}

static void bt_at_sign(Bt *b) {
    if (b->entry_state == BT_TOPLEVEL) {
        b->entry_state = BT_AFTER_AT;
        bt_zzmode(b, BT_MODE_LEX_ENTRY);
        if (b->junk_count > 0) {
            char message[64];
            snprintf(message, sizeof message, "%d characters of junk seen at toplevel", b->junk_count);
            bt_lexical_warning(b, message);
            b->junk_count = 0;
        }
    } else {
        bt_lexical_warning(b, "\"@\" in strange place -- should get syntax error");
    }
}

/* strcasecmp(s, word) for an ASCII word. */
static bool bt_equal_ignoring_case(const char *s, const char *word) {
    return bt_same_name(s, word);
}

static void bt_name(Bt *b) {
    switch (b->entry_state) {
    case BT_TOPLEVEL: {
        BStr message = {0};
        bstr_printf(&message, "junk at toplevel (\"%s\")", (const char *)b->lextext);
        bt_report(b, BTERR_INTERNAL, NULL, -1, NULL, -1, bstr_cstr(&message), false);
        bstr_free(&message);
        break;
    }
    case BT_AFTER_AT: {
        const char *etype = (const char *)b->lextext;
        b->entry_state = BT_AFTER_TYPE;
        if (bt_equal_ignoring_case(etype, "comment")) {
            b->entry_metatype = BT_BTE_COMMENT;
            b->entry_state = BT_IN_COMMENT;
        } else if (bt_equal_ignoring_case(etype, "preamble")) {
            b->entry_metatype = BT_BTE_PREAMBLE;
        } else if (bt_equal_ignoring_case(etype, "string")) {
            b->entry_metatype = BT_BTE_MACRODEF;
        } else {
            b->entry_metatype = BT_BTE_REGULAR;
        }
        break;
    }
    case BT_AFTER_TYPE:
        break;
    case BT_IN_COMMENT:
        break;
    case BT_IN_ENTRY:
        break;
    }
}

static void bt_lbrace(Bt *b) {
    if (b->entry_state == BT_IN_ENTRY || b->entry_state == BT_IN_COMMENT) {
        bt_start_string(b, '{');
    } else if (b->entry_state == BT_AFTER_TYPE) {
        b->entry_state = BT_IN_ENTRY;
        b->entry_opener = '{';
        b->token = BT_TOK_ENTRY_OPEN;
    } else {
        bt_lexical_warning(b, "\"{\" in strange place -- should get a syntax error");
    }
}

static void bt_rbrace(Bt *b) {
    if (b->entry_state == BT_IN_ENTRY) {
        if (b->entry_opener == '(') {
            bt_lexical_warning(b, "entry started with \"(\", but ends with \"}\"");
        }
        b->token = BT_TOK_ENTRY_CLOSE;
        bt_initialize_lexer_state(b);
    } else {
        bt_lexical_warning(b, "\"}\" in strange place -- should get a syntax error");
    }
}

static void bt_lparen(Bt *b) {
    if (b->entry_state == BT_IN_COMMENT) {
        bt_start_string(b, '(');
    } else if (b->entry_state == BT_AFTER_TYPE) {
        b->entry_state = BT_IN_ENTRY;
        b->entry_opener = '(';
    } else {
        bt_lexical_warning(b, "\"(\" in strange place -- should get a syntax error");
    }
}

static void bt_rparen(Bt *b) {
    if (b->entry_state == BT_IN_ENTRY) {
        if (b->entry_opener == '{') {
            bt_lexical_warning(b, "entry started with \"{\", but ends with \")\"");
        }
        bt_initialize_lexer_state(b);
    } else {
        bt_lexical_warning(b, "\")\" in strange place -- should get a syntax error");
    }
}

static void bt_close_brace(Bt *b) {
    b->brace_depth -= 1;
    if (b->string_opener == '{' && b->brace_depth == 0) {
        bt_end_string(b, '}');
    } else if (b->brace_depth < 0) {
        bt_lexical_error(b, "unbalanced braces: too many }'s");
        b->brace_depth = 0;
        bt_zzmore(b);
    } else {
        bt_zzmore(b);
    }
}

static void bt_lparen_in_string(Bt *b) {
    b->paren_depth += 1;
    bt_zzmore(b);
}

static void bt_rparen_in_string(Bt *b) {
    b->paren_depth -= 1;
    if (b->string_opener == '(' && b->paren_depth == 0) {
        bt_end_string(b, ')');
    } else {
        bt_zzmore(b);
    }
}

static void bt_quote_in_string(Bt *b) {
    if (b->string_opener == '"' && b->brace_depth == 0) {
        bt_end_string(b, '"');
        return;
    }
    if (b->string_opener != '"' && b->string_opener != '(' && b->string_opener != '{') {
        char message[64];
        snprintf(message, sizeof message, "Illegal string opener \"%c\"", b->string_opener);
        bt_report(b, BTERR_INTERNAL, NULL, -1, NULL, -1, message, false);
    }
    bt_zzmore(b);
}

/* tolower() in the C or a UTF-8 locale. */
static int bt_ascii_lower(int c) {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 'a';
    }
    return c;
}

/* strchr(set, c) != NULL, where c is a converted unsigned char (and strchr finds the terminating NUL for c == 0). */
static bool bt_in_chars(const char *set, int c) {
    if (c == 0) {
        return true;
    }
    return strchr(set, c) != NULL;
}

static void bt_check_runaway_string(Bt *b) {
    static const char *const alpha_chars = "abcdefghijklmnopqrstuvwxyz";
    static const char *const name_chars = "abcdefghijklmnopqrstuvwxyz0123456789:+/'.-";
    unsigned char *s = b->begexpr;
    if (s[0] != '\n') {
        char message[128];
        snprintf(message, sizeof message, "huh? something's wrong (buffer overflow?) near offset %d (line %d)",
                 b->endcol, b->line);
        bt_lexical_warning(b, message);
    } else {
        b->line += 1;
    }
    size_t len = strlen((const char *)s);
    for (size_t i = 0; i < len; ++i) {
        if (s[i] == 9 || s[i] == 10 || s[i] == 11 || s[i] == 12 || s[i] == 13) {
            s[i] = ' ';
        }
    }
    if (!b->apparent_runaway) {
        enum { GUESS_NONE, GUESS_ENTRY, GUESS_FIELD, GUESS_GIVEUP } guess = GUESS_NONE;
        size_t i = 1;
        while (i < len && s[i] == ' ') {
            i += 1;
        }
        if (s[i] == '@') {
            i += 1;
            while (i < len && s[i] == ' ') {
                i += 1;
            }
            guess = GUESS_ENTRY;
        }
        if (bt_in_chars(alpha_chars, bt_ascii_lower(s[i]))) {
            while (i < len && bt_in_chars(name_chars, bt_ascii_lower(s[i]))) {
                i += 1;
            }
            while (i < len && s[i] == ' ') {
                i += 1;
            }
            if (i == len) {
                guess = GUESS_GIVEUP;
            } else if (guess == GUESS_ENTRY) {
                if (s[i] != '{' && s[i] != '(') {
                    guess = GUESS_GIVEUP;
                }
            } else {
                if (s[i] == '=') {
                    guess = GUESS_FIELD;
                } else {
                    guess = GUESS_GIVEUP;
                }
            }
        } else {
            guess = GUESS_GIVEUP;
        }
        if (guess != GUESS_GIVEUP) {
            char message[96];
            snprintf(message, sizeof message, "possible runaway string started at line %d", b->string_start);
            bt_lexical_warning(b, message);
            b->apparent_runaway = 1;
        }
    }
    bt_zzmore(b);
}

/* The actions of scan.c (act1 ... act29, and zzerraction as 0). */
static void bt_action(Bt *b, int action) {
    switch (action) {
    case 0: {
        /* zzerraction: zzerrstd("invalid token"), then zzadvance() (which drops the character after the bad one) */
        bstr_printf(&b->ctx->err, "invalid token near line %d (text was '%s')\n", b->line, (const char *)b->lextext);
        bt_zzadvance(b);
        bt_zzskip(b);
        return;
    }
    case 1:
    case 7:
    case 21:
        b->token = BT_TOK_EOF;
        return;
    case 2:
        b->token = BT_TOK_AT;
        bt_at_sign(b);
        return;
    case 3:
    case 8:
        if (action == 3) {
            b->token = 3;
        } else {
            b->token = 7;
        }
        b->line += 1;
        bt_zzskip(b);
        return;
    case 4:
    case 9:
        b->token = BT_TOK_COMMENT;
        b->line += 1;
        bt_zzskip(b);
        return;
    case 5:
    case 10:
        if (action == 5) {
            b->token = 5;
        } else {
            b->token = 8;
        }
        bt_zzskip(b);
        return;
    case 6:
        b->token = 6;
        b->junk_count += (int)strlen((const char *)b->lextext);
        bt_zzskip(b);
        return;
    case 11:
        b->token = BT_TOK_NUMBER;
        return;
    case 12:
        b->token = BT_TOK_NAME;
        bt_name(b);
        return;
    case 13:
        b->token = BT_TOK_LBRACE;
        bt_lbrace(b);
        return;
    case 14:
        b->token = BT_TOK_RBRACE;
        bt_rbrace(b);
        return;
    case 15:
        b->token = BT_TOK_ENTRY_OPEN;
        bt_lparen(b);
        return;
    case 16:
        b->token = BT_TOK_ENTRY_CLOSE;
        bt_rparen(b);
        return;
    case 17:
        b->token = BT_TOK_EQUALS;
        return;
    case 18:
        b->token = BT_TOK_HASH;
        return;
    case 19:
        b->token = BT_TOK_COMMA;
        return;
    case 20:
        b->token = 18;
        bt_start_string(b, '"');
        return;
    case 22:
        b->token = 19;
        bt_check_runaway_string(b);
        return;
    case 23:
        b->token = 20;
        bt_zzreplchar(b, ' ');
        bt_zzmore(b);
        return;
    case 24:
        b->token = 21;
        bt_open_brace(b);
        return;
    case 25:
        b->token = 22;
        bt_close_brace(b);
        return;
    case 26:
        b->token = 23;
        bt_lparen_in_string(b);
        return;
    case 27:
        b->token = 24;
        bt_rparen_in_string(b);
        return;
    case 28:
        b->token = BT_TOK_STRING;
        bt_quote_in_string(b);
        return;
    case 29:
        b->token = 26;
        bt_zzmore(b);
        return;
    default:
        bt_fatal(b, "libbtparse: unknown scanner action %d", action);
    }
}

/* zzgettok(), the non-interactive automaton of dlgauto.h. */
static void bt_zzgettok(Bt *b) {
    unsigned char *lastpos = NULL;
skip:
    b->real_line = b->line;
    b->bufovf = 0;
    lastpos = &b->lextext[b->bufsize - 1];
    b->nextpos = b->lextext;
    b->begcol = b->endcol + 1;
more:
    b->begexpr = b->nextpos;
    if (!b->charfull) {
        bt_zzadvance(b);
    } else {
        b->endcol += 1;
    }
    int state = bt_dfa_base[b->mode];
    while (true) {
        int newstate = bt_dfa[state][b->cls];
        if (newstate == BT_DFA_STATES) {
            break;
        }
        state = newstate;
        bt_zzcopy(b, &lastpos);
        bt_getc(b);
        b->endcol += 1;
    }
    b->charfull = 1;
    if (state == bt_dfa_base[b->mode]) {
        if (b->nextpos < lastpos) {
            *b->nextpos = (unsigned char)b->ch;
            b->nextpos += 1;
        } else {
            b->bufovf = 1;
        }
        *b->nextpos = 0;
        bt_zzadvance(b);
    } else {
        *b->nextpos = 0;
    }
    b->endcol -= b->charfull;
    b->endexpr = b->nextpos - 1;
    b->add_erase = 0;
    bt_action(b, bt_accepts[state]);
    if (b->add_erase == 1) {
        goto skip;
    }
    if (b->add_erase == 2) {
        goto more;
    }
}

/* ---------------------------------------------------------------------------------------------------------------------
 * The parser's machinery (antlr.h, ast.h, ast.c, err.h) */

static void bt_attr_overflow_check(Bt *b) {
    if (b->asp <= 0) {
        bt_fatal(b, "libbtparse ends the run (an entry too long for its parser stack): %s",
                 "fatal: attrib/AST stack overflow");
    }
}

static void bt_ast_overflow_check(Bt *b) {
    if (b->ast_sp <= 0) {
        bt_fatal(b, "libbtparse ends the run (an entry too long for its parser stack): %s",
                 "fatal: attrib/AST stack overflow");
    }
}

static void bt_make0(Bt *b) {
    bt_attr_overflow_check(b);
    b->asp -= 1;
}

static void bt_ast_push(Bt *b, BtAst *node) {
    bt_ast_overflow_check(b);
    b->ast_sp -= 1;
    b->ast_stack[b->ast_sp] = node;
}

/* zzcr_attr() (lex_auxiliary.c): a string loses its delimiters (in the lexical buffer itself). */
static void bt_zzcr_attr(Bt *b, BtAttrib *a, int tok, char *txt) {
    if (tok == BT_TOK_STRING) {
        size_t len = strlen(txt);
        bool ok = false;
        if (len > 0 && txt[0] == '{' && txt[len - 1] == '}') {
            ok = true;
        }
        if (len > 0 && txt[0] == '"' && txt[len - 1] == '"') {
            ok = true;
        }
        if (!ok) {
            bt_fatal(b, "libbtparse aborts the run: assertion failed in zzcr_attr() (a string without its delimiters)");
        }
        txt[len - 1] = 0;
        txt += 1;
    }
    a->text = txt;
    a->token = tok;
    a->line = b->line;
    a->offset = b->begcol;
}

/* zzMakeAttr */
static void bt_make_attr(Bt *b) {
    bt_attr_overflow_check(b);
    b->asp -= 1;
    bt_zzcr_attr(b, &b->astack[b->asp], b->token, (char *)b->lextext);
}

typedef struct {
    const unsigned char *miss_set;
    int miss_tok;
    int bad_tok;
    char *bad_text;
    int err_k;
    char *miss_text;
    BtAst *sibling;
    BtAst *tail;
} BtRule;

static void bt_rule_init(BtRule *r) {
    r->miss_set = NULL;
    r->miss_tok = 0;
    r->bad_tok = 0;
    r->bad_text = "";
    r->err_k = 1;
    r->miss_text = "";
    r->sibling = NULL;
    r->tail = NULL;
}

/* _zzmatch() */
static bool bt_match(Bt *b, BtRule *r, int t) {
    if (b->token != t) {
        r->bad_text = (char *)b->lextext;
        r->miss_text = (char *)b->lextext;
        r->miss_tok = t;
        r->bad_tok = b->token;
        r->miss_set = NULL;
        return false;
    }
    bt_make_attr(b);
    return true;
}

static void bt_consume(Bt *b) {
    bt_zzgettok(b);
}

/* zzSTR */
static BtAst **bt_str(BtRule *r) {
    if (r->tail == NULL) {
        return &r->sibling;
    }
    return &r->tail->right;
}

static BtAst *bt_new_node(Bt *b) {
    BtAst *n = xcalloc(1, sizeof *n);
    BtAttrib *a = &b->astack[b->asp];
    n->filename = b->filename;
    n->line = a->line;
    n->offset = a->offset;
    n->text = xstrdup(a->text);
    n->all_next = b->all_nodes;
    b->all_nodes = n;
    return n;
}

/* zzsubchild() */
static void bt_subchild(Bt *b, BtAst **root, BtAst **sibling, BtAst **tail) {
    BtAst *n = bt_new_node(b);
    bt_ast_push(b, n);
    if (*tail != NULL) {
        (*tail)->right = n;
    } else {
        *sibling = n;
        if (*root != NULL) {
            (*root)->down = *sibling;
        }
    }
    *tail = n;
    if (*root == NULL) {
        *root = *sibling;
    }
}

/* zzsubroot() */
static void bt_subroot(Bt *b, BtAst **root, BtAst **sibling, BtAst **tail) {
    BtAst *n = bt_new_node(b);
    bt_ast_push(b, n);
    if (*root != NULL) {
        if ((*root)->down == *sibling) {
            *sibling = *root;
            *tail = *root;
        }
    }
    *root = n;
    (*root)->down = *sibling;
}

/* zzlink() */
static void bt_link(BtAst **root, BtAst **sibling, BtAst **tail) {
    if (*sibling == NULL) {
        return;
    }
    if (*root == NULL) {
        *root = *sibling;
    } else if (*root != *sibling) {
        (*root)->down = *sibling;
    }
    if (*tail == NULL) {
        *tail = *sibling;
    }
    while ((*tail)->right != NULL) {
        *tail = (*tail)->right;
    }
}

/* zzEXIT(i): the stacks back to the block's start, and the rule's root pushed. */
static void bt_exit_block(Bt *b, int tasp, int tsp, BtAst *root) {
    b->asp = tasp;
    b->ast_sp = tsp;
    bt_ast_push(b, root);
}

/* zzLOOP(i) */
static void bt_loop_block(Bt *b, int tasp, int tsp) {
    b->asp = tasp;
    b->ast_sp = tsp;
}

static bool bt_set_el(int t, const unsigned char *set) {
    return (set[t >> 3] & (1u << (t & 7))) != 0;
}

static int bt_set_deg(const unsigned char *set) {
    if (set == NULL) {
        return 0;
    }
    int degree = 0;
    for (int i = 0; i < 32; ++i) {
        if (bt_set_el(i, set)) {
            degree += 1;
        }
    }
    return degree;
}

/* zzFAIL(1, set, ...) */
static void bt_zzfail(Bt *b, BtRule *r, const unsigned char *set) {
    b->fail_text[0] = 0;
    size_t free_space = (BT_LEXBUFSIZE + 1) - strlen(b->fail_text);
    strncat(b->fail_text, (const char *)b->lextext, free_space);
    if (bt_set_el(b->token, set)) {
        r->miss_set = NULL;
        r->miss_text = (char *)b->lextext;
        r->bad_tok = b->token;
        r->bad_text = (char *)b->lextext;
        r->err_k = 1;
        return;
    }
    r->miss_set = set;
    r->miss_text = b->fail_text;
    r->bad_tok = b->token;
    r->bad_text = (char *)b->lextext;
    r->err_k = 1;
}

/* strlcat with the full size of dst (parse_auxiliary.c's own). */
static void bt_strlcat(char *dst, const char *src, size_t dsize) {
    size_t dlen = 0;
    while (dlen < dsize && dst[dlen] != 0) {
        dlen += 1;
    }
    if (dlen == dsize) {
        return;
    }
    size_t n = dsize - dlen - 1;
    size_t i = 0;
    while (src[i] != 0 && i < n) {
        dst[dlen + i] = src[i];
        i += 1;
    }
    dst[dlen + i] = 0;
}

/* snprintf(dst, size, "%s"-like text) */
static void bt_put_limited(char *dst, size_t size, const char *text) {
    if (size == 0) {
        return;
    }
    size_t i = 0;
    while (text[i] != 0 && i + 1 < size) {
        dst[i] = text[i];
        i += 1;
    }
    dst[i] = 0;
}

static void bt_append_token_set(char *msg, const unsigned char *set) {
    int printed = 0;
    int degree = bt_set_deg(set);
    for (int e = 0; e < 32; ++e) {
        if (bt_set_el(e, set)) {
            const char *name = "";
            if (e < BT_NUM_TOKENS) {
                name = bt_token_names[e];
            }
            bt_strlcat(msg, name, BT_MAX_ERROR);
            printed += 1;
            if (printed < degree - 1) {
                bt_strlcat(msg, ", ", BT_MAX_ERROR);
            } else if (printed == degree - 1) {
                bt_strlcat(msg, " or ", BT_MAX_ERROR);
            }
        }
    }
}

/* zzsyn() of parse_auxiliary.c (USER_ZZSYN) */
static void bt_zzsyn(Bt *b, int tok, const char *egroup, const unsigned char *eset, int etok, int k,
                     const char *bad_text) {
    char msg[BT_MAX_ERROR];
    msg[0] = 0;
    if (tok == BT_TOK_EOF) {
        bt_strlcat(msg, "at end of input", BT_MAX_ERROR);
    } else {
        BStr found = {0};
        bstr_printf(&found, "found \"%s\"", bad_text);
        bt_put_limited(msg, BT_MAX_ERROR - 1, bstr_cstr(&found));
        bstr_free(&found);
    }
    size_t len = strlen(msg);
    if (etok == 0 && eset == NULL) {
        bt_report(b, BTERR_SYNTAX, b->filename, b->line, NULL, -1, msg, true);
        return;
    }
    bt_strlcat(msg, ", ", BT_MAX_ERROR);
    len += 2;
    if (k != 1) {
        BStr part = {0};
        bstr_printf(&part, "; \"%s\" not", bad_text);
        bt_put_limited(msg + len, BT_MAX_ERROR - len - 1, bstr_cstr(&part));
        bstr_free(&part);
        if (bt_set_deg(eset) > 1) {
            strcat(msg, " in");
        }
        len = strlen(msg);
    }
    if (bt_set_deg(eset) > 0) {
        if (bt_set_deg(eset) == 1) {
            bt_strlcat(msg, "expected ", BT_MAX_ERROR);
        } else {
            bt_strlcat(msg, "expected one of: ", BT_MAX_ERROR);
        }
        bt_append_token_set(msg, eset);
    } else {
        if (BT_MAX_ERROR - len > 0) {
            BStr part = {0};
            bstr_printf(&part, "expected %s", bt_token_names[etok]);
            bt_put_limited(msg + len, BT_MAX_ERROR - len - 1, bstr_cstr(&part));
            bstr_free(&part);
        }
        if (etok == BT_TOK_ENTRY_CLOSE) {
            bt_strlcat(msg, " (skipping to next \"@\")", BT_MAX_ERROR);
            bt_initialize_lexer_state(b);
        }
    }
    len = strlen(msg);
    if (egroup != NULL && strlen(egroup) > 0) {
        BStr part = {0};
        bstr_printf(&part, " in %s", egroup);
        bt_put_limited(msg + len, BT_MAX_ERROR - len - 1, bstr_cstr(&part));
        bstr_free(&part);
    }
    bt_report(b, BTERR_SYNTAX, b->filename, b->line, NULL, -1, msg, true);
}

/* zzresynch(), with its static flag kept in the context for the whole run. */
static void bt_zzresynch(Bt *b, const unsigned char *wd, unsigned char mask) {
    if (!b->ctx->resynch_consumed) {
        bt_consume(b);
        return;
    }
    if ((wd[b->token] & mask) != 0 || b->token == BT_TOK_EOF) {
        b->ctx->resynch_consumed = 0;
        return;
    }
    while ((wd[b->token] & mask) == 0 && b->token != BT_TOK_EOF) {
        bt_consume(b);
    }
    b->ctx->resynch_consumed = 1;
}

/* The failure path of every rule: zzEXIT, zzsyn, zzresynch. */
static void bt_rule_fail(Bt *b, BtRule *r, int tasp, int tsp, BtAst **root, const unsigned char *wd,
                         unsigned char mask) {
    bt_exit_block(b, tasp, tsp, *root);
    bt_zzsyn(b, r->bad_tok, "", r->miss_set, r->miss_tok, r->err_k, r->bad_text);
    bt_zzresynch(b, wd, mask);
}

static void bt_failed_pred(Bt *b, const char *predicate) {
    bstr_printf(&b->ctx->err, "semantic error; failed predicate: '%s'\n", predicate);
}

static void bt_check_field_name(Bt *b, BtAst *field) {
    if (field == NULL || field->nodetype != BT_AST_FIELD) {
        return;
    }
    const char *name = field->text;
    if (name[0] != 0 && strchr("0123456789", name[0]) != NULL) {
        BStr message = {0};
        bstr_printf(&message, "invalid field name \"%s\": cannot start with digit", name);
        bt_report(b, BTERR_SYNTAX, b->filename, b->line, NULL, -1, bstr_cstr(&message), false);
        bstr_free(&message);
    }
}

/* ---------------------------------------------------------------------------------------------------------------------
 * The grammar (bibtex.c) */

static void bt_value(Bt *b, BtAst **root);

static void bt_simple_value(Bt *b, BtAst **root) {
    BtRule r;
    bt_rule_init(&r);
    int tasp1 = b->asp - 1;
    int tsp = b->ast_sp;
    bt_make0(b);
    if (b->token == BT_TOK_STRING) {
        if (!bt_match(b, &r, BT_TOK_STRING)) {
            goto fail;
        }
        bt_subchild(b, root, &r.sibling, &r.tail);
        b->ast_stack[tsp - 1]->nodetype = BT_AST_STRING;
        bt_consume(b);
    } else if (b->token == BT_TOK_NUMBER) {
        if (!bt_match(b, &r, BT_TOK_NUMBER)) {
            goto fail;
        }
        bt_subchild(b, root, &r.sibling, &r.tail);
        b->ast_stack[tsp - 1]->nodetype = BT_AST_NUMBER;
        bt_consume(b);
    } else if (b->token == BT_TOK_NAME) {
        if (!bt_match(b, &r, BT_TOK_NAME)) {
            goto fail;
        }
        bt_subchild(b, root, &r.sibling, &r.tail);
        b->ast_stack[tsp - 1]->nodetype = BT_AST_MACRO;
        bt_consume(b);
    } else {
        bt_zzfail(b, &r, bt_zzerr5);
        goto fail;
    }
    bt_exit_block(b, tasp1, tsp, *root);
    return;
fail:
    bt_rule_fail(b, &r, tasp1, tsp, root, bt_setwd2, 0x4);
}

static void bt_value(Bt *b, BtAst **root) {
    BtRule r;
    bt_rule_init(&r);
    int tasp1 = b->asp - 1;
    int tsp = b->ast_sp;
    bt_make0(b);
    bt_simple_value(b, bt_str(&r));
    bt_link(root, &r.sibling, &r.tail);
    {
        int tasp2 = b->asp - 1;
        int tsp2 = b->ast_sp;
        bt_make0(b);
        while (b->token == BT_TOK_HASH) {
            if (!bt_match(b, &r, BT_TOK_HASH)) {
                goto fail;
            }
            bt_consume(b);
            bt_simple_value(b, bt_str(&r));
            bt_link(root, &r.sibling, &r.tail);
            bt_loop_block(b, tasp2, tsp2);
        }
        bt_exit_block(b, tasp2, tsp2, *root);
    }
    bt_exit_block(b, tasp1, tsp, *root);
    return;
fail:
    bt_rule_fail(b, &r, tasp1, tsp, root, bt_setwd2, 0x2);
}

static void bt_field(Bt *b, BtAst **root) {
    BtRule r;
    bt_rule_init(&r);
    int tasp1 = b->asp - 1;
    int tsp = b->ast_sp;
    bt_make0(b);
    if (!bt_match(b, &r, BT_TOK_NAME)) {
        goto fail;
    }
    bt_subroot(b, root, &r.sibling, &r.tail);
    b->ast_stack[tsp - 1]->nodetype = BT_AST_FIELD;
    bt_check_field_name(b, b->ast_stack[tsp - 1]);
    bt_consume(b);
    if (!bt_match(b, &r, BT_TOK_EQUALS)) {
        goto fail;
    }
    bt_consume(b);
    bt_value(b, bt_str(&r));
    bt_link(root, &r.sibling, &r.tail);
    bt_exit_block(b, tasp1, tsp, *root);
    return;
fail:
    bt_rule_fail(b, &r, tasp1, tsp, root, bt_setwd2, 0x1);
}

static void bt_fields(Bt *b, BtAst **root) {
    BtRule r;
    bt_rule_init(&r);
    int tasp1 = b->asp - 1;
    int tsp = b->ast_sp;
    bt_make0(b);
    if (b->token == BT_TOK_NAME) {
        bt_field(b, bt_str(&r));
        bt_link(root, &r.sibling, &r.tail);
        {
            int tasp2 = b->asp - 1;
            int tsp2 = b->ast_sp;
            bt_make0(b);
            if (b->token == BT_TOK_COMMA) {
                if (!bt_match(b, &r, BT_TOK_COMMA)) {
                    goto fail;
                }
                bt_consume(b);
                bt_fields(b, bt_str(&r));
                bt_link(root, &r.sibling, &r.tail);
            }
            bt_exit_block(b, tasp2, tsp2, *root);
        }
    } else if (b->token == BT_TOK_ENTRY_CLOSE) {
        /* epsilon */
    } else {
        bt_zzfail(b, &r, bt_zzerr4);
        goto fail;
    }
    bt_exit_block(b, tasp1, tsp, *root);
    return;
fail:
    bt_rule_fail(b, &r, tasp1, tsp, root, bt_setwd1, 0x80);
}

static void bt_contents(Bt *b, BtAst **root, BtMetatype metatype) {
    BtRule r;
    bt_rule_init(&r);
    int tasp1 = b->asp - 1;
    int tsp = b->ast_sp;
    bt_make0(b);
    if ((bt_setwd1[b->token] & 0x8) != 0 && metatype == BT_BTE_REGULAR) {
        {
            int tasp2 = b->asp - 1;
            int tsp2 = b->ast_sp;
            bt_make0(b);
            if (b->token == BT_TOK_NAME) {
                if (!bt_match(b, &r, BT_TOK_NAME)) {
                    goto fail;
                }
                bt_subchild(b, root, &r.sibling, &r.tail);
                bt_consume(b);
            } else if (b->token == BT_TOK_NUMBER) {
                if (!bt_match(b, &r, BT_TOK_NUMBER)) {
                    goto fail;
                }
                bt_subchild(b, root, &r.sibling, &r.tail);
                bt_consume(b);
            } else {
                bt_zzfail(b, &r, bt_zzerr2);
                goto fail;
            }
            bt_exit_block(b, tasp2, tsp2, *root);
        }
        b->ast_stack[tsp - 1]->nodetype = BT_AST_KEY;
        if (!bt_match(b, &r, BT_TOK_COMMA)) {
            goto fail;
        }
        bt_consume(b);
        bt_fields(b, bt_str(&r));
        bt_link(root, &r.sibling, &r.tail);
    } else if ((bt_setwd1[b->token] & 0x10) != 0 && metatype == BT_BTE_MACRODEF) {
        bt_fields(b, bt_str(&r));
        bt_link(root, &r.sibling, &r.tail);
    } else if ((bt_setwd1[b->token] & 0x20) != 0 && metatype == BT_BTE_PREAMBLE) {
        bt_value(b, bt_str(&r));
        bt_link(root, &r.sibling, &r.tail);
    } else {
        bt_zzfail(b, &r, bt_zzerr3);
        goto fail;
    }
    bt_exit_block(b, tasp1, tsp, *root);
    return;
fail:
    bt_rule_fail(b, &r, tasp1, tsp, root, bt_setwd1, 0x40);
}

static void bt_body(Bt *b, BtAst **root, BtMetatype metatype) {
    BtRule r;
    bt_rule_init(&r);
    int tasp1 = b->asp - 1;
    int tsp = b->ast_sp;
    bt_make0(b);
    if (b->token == BT_TOK_STRING) {
        if (metatype != BT_BTE_COMMENT) {
            bt_failed_pred(b, "   metatype == BTE_COMMENT ");
        }
        if (!bt_match(b, &r, BT_TOK_STRING)) {
            goto fail;
        }
        bt_subchild(b, root, &r.sibling, &r.tail);
        b->ast_stack[tsp - 1]->nodetype = BT_AST_STRING;
        bt_consume(b);
    } else if (b->token == BT_TOK_ENTRY_OPEN) {
        if (!bt_match(b, &r, BT_TOK_ENTRY_OPEN)) {
            goto fail;
        }
        bt_consume(b);
        bt_contents(b, bt_str(&r), metatype);
        bt_link(root, &r.sibling, &r.tail);
        if (!bt_match(b, &r, BT_TOK_ENTRY_CLOSE)) {
            goto fail;
        }
        bt_consume(b);
    } else {
        bt_zzfail(b, &r, bt_zzerr1);
        goto fail;
    }
    bt_exit_block(b, tasp1, tsp, *root);
    return;
fail:
    bt_rule_fail(b, &r, tasp1, tsp, root, bt_setwd1, 0x4);
}

static void bt_entry(Bt *b, BtAst **root) {
    BtRule r;
    bt_rule_init(&r);
    int tasp1 = b->asp - 1;
    int tsp = b->ast_sp;
    bt_make0(b);
    if (!bt_match(b, &r, BT_TOK_AT)) {
        goto fail;
    }
    bt_consume(b);
    if (!bt_match(b, &r, BT_TOK_NAME)) {
        goto fail;
    }
    bt_subroot(b, root, &r.sibling, &r.tail);
    BtMetatype metatype = b->entry_metatype;
    b->ast_stack[tsp - 1]->nodetype = BT_AST_ENTRY;
    b->ast_stack[tsp - 1]->metatype = metatype;
    bt_consume(b);
    bt_body(b, bt_str(&r), metatype);
    bt_link(root, &r.sibling, &r.tail);
    bt_exit_block(b, tasp1, tsp, *root);
    return;
fail:
    bt_rule_fail(b, &r, tasp1, tsp, root, bt_setwd1, 0x2);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Post-processing (postprocess.c) */

/* strlwr() with tolower() of the C or a UTF-8 locale */
static void bt_strlwr(char *s) {
    for (size_t i = 0; s[i] != 0; ++i) {
        if (s[i] >= 'A' && s[i] <= 'Z') {
            s[i] = (char)(s[i] - 'A' + 'a');
        }
    }
}

static void bt_postprocess_string(char *s, int options) {
    if (s == NULL) {
        return;
    }
    bool collapse = (options & BTO_COLLAPSE) != 0;
    char *i = s;
    char *j = s;
    if (collapse) {
        while (*j == ' ') {
            j += 1;
        }
    }
    while (*j != 0) {
        if (*j == '\r') {
            /* libbtparse skips a CR and copies what follows it even when that is the end of the string; a CR never
             * reaches here (the lexer and Biber's preprocessing turn them into spaces and newlines), so stop instead */
            j += 1;
            if (*j == 0) {
                break;
            }
        }
        if (collapse && *j == ' ' && j > s && *(j - 1) == ' ') {
            while (*j == ' ') {
                j += 1;
            }
            if (*j == 0) {
                break;
            }
        }
        *i = *j;
        i += 1;
        j += 1;
    }
    *i = 0;
    size_t len = strlen(s);
    if (len > 0 && collapse && s[len - 1] == ' ') {
        s[len - 1] = 0;
    }
}

/* bt_postprocess_value(). Returns the new string (malloc'd when `replace` is false or when pasting; otherwise it may be the
 * text in the AST); *must_free tells whether the caller owns it. */
static char *bt_postprocess_value(Bt *b, BtAst *value, int options, bool replace, bool *must_free) {
    *must_free = false;
    if (value == NULL) {
        return NULL;
    }
    if (value->nodetype != BT_AST_STRING && value->nodetype != BT_AST_NUMBER && value->nodetype != BT_AST_MACRO) {
        bt_report(b, BTERR_USAGEERR, NULL, -1, NULL, -1, "bt_postprocess_value: invalid AST node (not a value)",
                  false);
    }
    bool pasting = (options & BTO_PASTE) != 0 && value->right != NULL;
    size_t tot_len = 0;
    char *new_string = NULL;
    if (pasting) {
        for (BtAst *sv = value; sv != NULL; sv = sv->right) {
            if (sv->nodetype == BT_AST_MACRO) {
                tot_len += (size_t)bt_macro_length(b, sv->text);
            } else if (sv->nodetype == BT_AST_STRING || sv->nodetype == BT_AST_NUMBER) {
                if (sv->text != NULL) {
                    tot_len += strlen(sv->text);
                }
            } else {
                char message[64];
                snprintf(message, sizeof message, "simple value has bad nodetype (%d)", (int)sv->nodetype);
                bt_report(b, BTERR_INTERNAL, NULL, -1, NULL, -1, message, false);
            }
        }
        new_string = xcalloc(tot_len + 1, 1);
    }
    int string_opts = options;
    if (pasting) {
        string_opts = options & ~BTO_COLLAPSE;
    }
    if (pasting && (options & (BTO_CONVERT | BTO_EXPAND)) == 0) {
        bt_report(b, BTERR_USAGEERR, NULL, -1, NULL, -1,
                  "bt_postprocess_value(): must convert numbers and expand macros when pasting substrings", false);
    }
    bool new_string_owned = pasting;
    for (BtAst *sv = value; sv != NULL; sv = sv->right) {
        char *tmp = NULL;
        bool free_tmp = false;
        if (sv->nodetype == BT_AST_MACRO && (options & BTO_EXPAND) != 0) {
            const char *macro_text = bt_macro_text(b, sv->text, sv->filename, sv->line);
            if (macro_text != NULL) {
                tmp = xstrdup(macro_text);
                free_tmp = true;
                bt_postprocess_string(tmp, string_opts);
            }
            if (replace) {
                sv->nodetype = BT_AST_STRING;
                free(sv->text);
                sv->text = tmp;
                free_tmp = false;
            }
        } else if (sv->nodetype == BT_AST_STRING && sv->text != NULL) {
            if (replace) {
                tmp = sv->text;
            } else {
                tmp = xstrdup(sv->text);
                free_tmp = true;
            }
            bt_postprocess_string(tmp, string_opts);
        }
        if (sv->nodetype == BT_AST_NUMBER) {
            if (replace && (options & BTO_CONVERT) != 0) {
                sv->nodetype = BT_AST_STRING;
            }
            if (sv->text != NULL) {
                if (replace) {
                    tmp = sv->text;
                } else {
                    tmp = xstrdup(sv->text);
                    free_tmp = true;
                }
            }
        }
        if (pasting) {
            if (tmp != NULL) {
                if (strlen(new_string) + strlen(tmp) > tot_len) {
                    bt_fatal(b, "libbtparse aborts the run: assertion failed in bt_postprocess_value() (pasted "
                                "string longer than computed)");
                }
                strcat(new_string, tmp);
            }
            if (free_tmp) {
                free(tmp);
            }
        } else {
            if (new_string_owned) {
                free(new_string);
            }
            if (tmp != NULL) {
                new_string = tmp;
                new_string_owned = free_tmp;
            } else {
                new_string = xstrdup("");
                new_string_owned = true;
            }
        }
    }
    if (pasting) {
        bt_postprocess_string(new_string, options);
        if (replace) {
            /* the second simple value on are freed with the AST (all_nodes) */
            value->right = NULL;
            free(value->text);
            value->text = new_string;
            new_string_owned = false;
        }
    }
    *must_free = new_string_owned;
    return new_string;
}

static char *bt_postprocess_field(Bt *b, BtAst *field, int options, bool replace, bool *must_free) {
    *must_free = false;
    if (field == NULL) {
        return NULL;
    }
    if (field->nodetype != BT_AST_FIELD) {
        bt_report(b, BTERR_USAGEERR, NULL, -1, NULL, -1, "bt_postprocess_field: invalid AST node (not a field)", false);
    }
    bt_strlwr(field->text);
    return bt_postprocess_value(b, field->down, options, replace, must_free);
}

/* bt_add_macro_value(). bt_parse_entry's options are never BTO_MACRO here (Text::BibTeX sets them to 0), so the value is
 * always worked out with BTO_MACRO without touching the AST: never NULL ("" for an undefined macro alone). */
static void bt_add_macro_value(Bt *b, BtAst *assignment) {
    if (assignment == NULL || assignment->down == NULL) {
        return;
    }
    bool free_text = false;
    char *text = bt_postprocess_field(b, assignment, BTO_MACRO, false, &free_text);
    bool added = bt_add_macro_text(b->ctx, b, assignment->text, text, assignment->filename, assignment->line);
    if (free_text) {
        free(text);
    }
    if (!added) {
        bstr_printf(&b->ctx->err, "sym: string table overflow (%d chars)\n", (int)BT_STRING_SIZE);
        bt_fatal(b, "libbtparse ends the run: sym: string table overflow (%d chars)", (int)BT_STRING_SIZE);
    }
}

static void bt_postprocess_entry(Bt *b, BtAst *top, int options) {
    if (top == NULL) {
        return;
    }
    if (top->nodetype != BT_AST_ENTRY) {
        bt_report(b, BTERR_USAGEERR, NULL, -1, NULL, -1, "bt_postprocess_entry: invalid node type (not entry root)",
                  false);
    }
    bt_strlwr(top->text);
    if (top->down == NULL) {
        return;
    }
    BtAst *cur = top->down;
    if (cur->nodetype == BT_AST_KEY) {
        cur = cur->right;
    }
    switch (top->metatype) {
    case BT_BTE_REGULAR:
    case BT_BTE_MACRODEF:
        while (cur != NULL) {
            bool must_free = false;
            char *s = bt_postprocess_field(b, cur, options, true, &must_free);
            if (must_free) {
                free(s);
            }
            if (top->metatype == BT_BTE_MACRODEF && (options & BTO_NOSTORE) == 0) {
                bt_add_macro_value(b, cur);
            }
            cur = cur->right;
        }
        break;
    case BT_BTE_COMMENT:
    case BT_BTE_PREAMBLE: {
        bool must_free = false;
        char *s = bt_postprocess_value(b, cur, options, true, &must_free);
        if (must_free) {
            free(s);
        }
        break;
    }
    case BT_BTE_UNKNOWN: {
        char message[96];
        snprintf(message, sizeof message, "bt_postprocess_entry: unknown entry metatype (%d)", (int)top->metatype);
        bt_report(b, BTERR_INTERNAL, NULL, -1, NULL, -1, message, false);
        break;
    }
    }
}

/* ---------------------------------------------------------------------------------------------------------------------
 * input.c: bt_parse_entry() over one file */

static void bt_free_nodes(Bt *b) {
    BtAst *n = b->all_nodes;
    while (n != NULL) {
        BtAst *next = n->all_next;
        free(n->text);
        free(n);
        n = next;
    }
    b->all_nodes = NULL;
}

static void bt_start_parse(Bt *b) {
    bt_initialize_lexer_state(b);
    if (b->lextext == NULL) {
        b->lextext = xcalloc(BT_LEXBUFSIZE, 1);
        b->bufsize = BT_LEXBUFSIZE;
    }
    b->line = 1;
    b->charfull = 0;
    b->endcol = 0;
    b->begcol = 0;
    bt_zzgettok(b);
}

static bool bt_parse_status(Bt *b, const int *saved) {
    int ignore = (1 << BTERR_NOTIFY) | (1 << BTERR_CONTENT) | (1 << BTERR_LEXWARN);
    int status = 0;
    for (int i = 0; i < BT_NUM_ERRCLASSES; ++i) {
        if (b->errclass_counts[i] > saved[i]) {
            status |= 1 << i;
        }
    }
    return (status & ~ignore) == 0;
}

/* StringOptions[] as Text::BibTeX's BOOT sets it (bt_set_stringopts(..., 0) for every metatype): bt_parse_entry does the
 * minimal post-processing, and a @string's value is stored as bt_add_macro_value makes it with BTO_MACRO (an undefined
 * macro there gives ""); ast_to_hash then post-processes fully. */
static const int bt_string_options[5] = {0, 0, 0, 0, 0};

/* bt_parse_entry(): the next entry's AST (NULL at the end of the file or after input so bad that no entry starts) and
 * its status. `started` is the static prev_file. */
static BtAst *bt_parse_entry(Bt *b, bool *started, bool *status) {
    int saved[BT_NUM_ERRCLASSES];
    memcpy(saved, b->errclass_counts, sizeof saved);
    if (*started && b->eof_seen) {
        *started = false;
        *status = true;
        return NULL;
    }
    b->ast_sp = BT_STACKSIZE;
    if (!*started) {
        bt_start_parse(b);
        *started = true;
    }
    BtAst *entry_ast = NULL;
    bt_entry(b, &entry_ast);
    b->asp += 1;
    if (entry_ast == NULL) {
        *status = false;
        return NULL;
    }
    bt_postprocess_entry(b, entry_ast, bt_string_options[entry_ast->metatype]);
    *status = bt_parse_status(b, saved);
    return entry_ast;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Text::BibTeX's XS (btxs_support.c: ast_to_hash) and Entry.pm: an entry as Perl holds it (raw bytes, before
 * _process_result decodes them) */

typedef struct {
    char *name;               /* the bytes of the field name */
    char *value;              /* the bytes of the value, or NULL (undef) */
} TbRawField;

typedef struct TbRawEntry {
    BtMetatype metatype;
    char *type;
    char *key;                /* NULL when the hash has no "key" */
    bool status;
    TbRawField *fields;       /* the "fields" list, with the value the "values" hash has for the name */
    size_t field_count;
    char *value;              /* "value" of comments and preambles (NULL for undef) */
} TbRawEntry;

static void tb_raw_entry_free(TbRawEntry *e) {
    free(e->type);
    free(e->key);
    for (size_t i = 0; i < e->field_count; ++i) {
        free(e->fields[i].name);
        free(e->fields[i].value);
    }
    free(e->fields);
    free(e->value);
    memset(e, 0, sizeof *e);
}

/* ast_to_hash(): post-processes again (BTO_FULL, or BTO_MACRO for @string, with BTO_NOSTORE) and converts. */
static void tb_ast_to_hash(Bt *b, BtAst *top, bool status, TbRawEntry *out) {
    memset(out, 0, sizeof *out);
    BtMetatype metatype = BT_BTE_UNKNOWN;
    if (top->nodetype == BT_AST_ENTRY) {
        metatype = top->metatype;
    }
    int options = BTO_FULL;
    if (metatype == BT_BTE_MACRODEF) {
        options = BTO_MACRO;
    }
    bt_postprocess_entry(b, top, options | BTO_NOSTORE);
    out->metatype = metatype;
    out->type = xstrdup(top->text);
    if (metatype == BT_BTE_REGULAR && top->down != NULL && top->down->nodetype == BT_AST_KEY) {
        out->key = xstrdup(top->down->text);
    }
    out->status = status;
    switch (metatype) {
    case BT_BTE_MACRODEF:
    case BT_BTE_REGULAR: {
        size_t cap = 0;
        BtAst *field = NULL;
        if (top->down != NULL) {
            field = top->down;
            if (metatype == BT_BTE_REGULAR && field->nodetype == BT_AST_KEY) {
                field = field->right;
            }
        }
        for (; field != NULL; field = field->right) {
            if (field->text == NULL) {
                continue;
            }
            BtAst *value = field->down;
            if (value != NULL && (value->nodetype != BT_AST_STRING || value->right != NULL)) {
                bt_fatal(b, "BibTeX.xs: internal error in entry post-processing--value for field %s is not a simple "
                            "string", field->text);
            }
            /* hv_store replaces the value of a name seen before; the field list keeps both names */
            char *text = NULL;
            if (value != NULL && value->text != NULL) {
                text = xstrdup(value->text);
            }
            for (size_t i = 0; i < out->field_count; ++i) {
                if (strcmp(out->fields[i].name, field->text) == 0) {
                    free(out->fields[i].value);
                    out->fields[i].value = NULL;
                    if (text != NULL) {
                        out->fields[i].value = xstrdup(text);
                    }
                }
            }
            out->fields = xgrow(out->fields, &cap, out->field_count + 1, sizeof *out->fields, 8);
            out->fields[out->field_count].name = xstrdup(field->text);
            out->fields[out->field_count].value = text;
            out->field_count += 1;
        }
        break;
    }
    case BT_BTE_COMMENT:
    case BT_BTE_PREAMBLE: {
        for (BtAst *v = top->down; v != NULL; v = v->right) {
            if (v->nodetype != BT_AST_STRING) {
                bt_report(b, BTERR_INTERNAL, NULL, -1, NULL, -1, "found comment or preamble with non-string value",
                          false);
            }
        }
        bool must_free = false;
        char *text = bt_postprocess_value(b, top->down, BTO_FULL, false, &must_free);
        if (text != NULL) {
            out->value = xstrdup(text);
        }
        if (must_free) {
            free(text);
        }
        break;
    }
    case BT_BTE_UNKNOWN:
        bt_fatal(b, "unknown entry metatype (%d)", (int)metatype);
    }
}

/* Reads all entries of a buffer as `while (my $entry = Text::BibTeX::Entry->new($bib))` does, into b->raw. */
static void tb_read_entries(Bt *b) {
    size_t cap = 0;
    bool started = false;
    while (true) {
        bool status = true;
        BtAst *top = bt_parse_entry(b, &started, &status);
        if (top == NULL) {
            break;
        }
        b->raw = xgrow(b->raw, &cap, b->raw_count + 1, sizeof *b->raw, 16);
        memset(&b->raw[b->raw_count], 0, sizeof *b->raw);
        b->raw_count += 1;
        tb_ast_to_hash(b, top, status, &b->raw[b->raw_count - 1]);
        bt_free_nodes(b);
    }
    bt_free_nodes(b);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Perl's side: decoding, normalization */

/* The length of the sequence Perl's UTF8SKIP gives for a start byte (Perl's extended UTF-8 goes past 4 bytes). */
static size_t tb_utf8_skip(unsigned char c) {
    if (c < 0xE0) {
        return 2;
    }
    if (c < 0xF0) {
        return 3;
    }
    if (c < 0xF8) {
        return 4;
    }
    if (c < 0xFC) {
        return 5;
    }
    if (c < 0xFE) {
        return 6;
    }
    return 13;
}

/* Encode::decode('utf-8', $bytes), Encode's strict UTF-8 with its default check (process_utf8 in Encode.xs): a sequence
 * that is well formed but not interchangeable (a surrogate, a noncharacter, past U+10FFFF) becomes one U+FFFD; anything
 * else ill-formed becomes one U+FFFD per byte. (Such bytes reach the second parse when latex_decode's \char makes a
 * surrogate or noncharacter: Perl writes them with a warning, in its own UTF-8.) */
static char *tb_decode_utf8(const char *bytes, size_t n, size_t *out_n) {
    const unsigned char *s = (const unsigned char *)bytes;
    BStr out = {0};
    bstr_reserve(&out, n);
    size_t pos = 0;
    while (pos < n) {
        unsigned char c = s[pos];
        if (c < 0x80) {
            bstr_addc(&out, (char)c);
            pos += 1;
            continue;
        }
        if (c < 0xC2) {
            /* a continuation byte, or the start of an overlong sequence */
            bstr_add_cp(&out, 0xFFFD);
            pos += 1;
            continue;
        }
        size_t skip = tb_utf8_skip(c);
        if (skip > 4 || pos + skip > n) {
            bstr_add_cp(&out, 0xFFFD);
            pos += 1;
            continue;
        }
        uint32_t cp = c & (0x7F >> skip);
        bool continuation = true;
        for (size_t k = 1; k < skip; ++k) {
            unsigned char d = s[pos + k];
            if ((d & 0xC0) != 0x80) {
                continuation = false;
                break;
            }
            cp = (cp << 6) | (d & 0x3F);
        }
        uint32_t min = 0x80;
        if (skip == 3) {
            min = 0x800;
        }
        if (skip == 4) {
            min = 0x10000;
        }
        if (!continuation || cp < min) {
            bstr_add_cp(&out, 0xFFFD);
            pos += 1;
            continue;
        }
        bool surrogate = cp >= 0xD800 && cp <= 0xDFFF;
        bool nonchar = (cp >= 0xFDD0 && cp <= 0xFDEF) || (cp & 0xFFFE) == 0xFFFE;
        if (surrogate || nonchar || cp > 0x10FFFF) {
            bstr_add_cp(&out, 0xFFFD);
        } else {
            bstr_add(&out, bytes + pos, skip);
        }
        pos += skip;
    }
    *out_n = out.length;
    return bstr_take(&out);
}

/* _process_result($bytes, 'utf-8', 'NFD') */
static char *tb_result(const char *bytes) {
    if (bytes == NULL) {
        return NULL;
    }
    size_t n = 0;
    char *decoded = tb_decode_utf8(bytes, strlen(bytes), &n);
    size_t out_n = 0;
    char *nfd = bu_nfd(decoded, n, &out_n);
    free(decoded);
    return nfd;
}

/* $entry->get(encode('UTF-8', NFC($name))) where $name came from $entry->fieldlist: the raw value stored under the bytes of
 * NFC(name), or NULL. */
static const char *tb_get_raw(const TbRawEntry *e, const char *name_nfd, bool *found) {
    size_t nfc_n = 0;
    char *nfc = bu_nfc(name_nfd, strlen(name_nfd), &nfc_n);
    const char *value = NULL;
    *found = false;
    for (size_t i = 0; i < e->field_count; ++i) {
        if (strcmp(e->fields[i].name, nfc) == 0) {
            value = e->fields[i].value;
            *found = true;
        }
    }
    free(nfc);
    return value;
}

/* fc($a) eq fc($b) */
static bool tb_fc_equal(const char *a, const char *b) {
    size_t an = 0;
    size_t bn = 0;
    char *fa = bu_fc(a, strlen(a), &an);
    char *fb = bu_fc(b, strlen(b), &bn);
    bool same = an == bn && memcmp(fa, fb, an) == 0;
    free(fa);
    free(fb);
    return same;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * The context */

static const char *const tb_month_names[12] = {"jan", "feb", "mar", "apr", "may", "jun",
                                               "jul", "aug", "sep", "oct", "nov", "dec"};

BbtContext *bbt_context_new(void) {
    static const char *const months[12] = {"January", "February", "March", "April", "May", "June",
                                           "July", "August", "September", "October", "November", "December"};
    BbtContext *ctx = xcalloc(1, sizeof *ctx);
    ctx->resynch_consumed = 1;
    /* Text::BibTeX's _define_months(), run when the module loads (no macro exists yet: no warnings) */
    for (int i = 0; i < 12; ++i) {
        bt_add_macro_text(ctx, NULL, tb_month_names[i], months[i], NULL, 0);
    }
    return ctx;
}

void bbt_context_free(BbtContext *ctx) {
    if (ctx == NULL) {
        return;
    }
    for (size_t i = 0; i < BT_NUM_MACROS; ++i) {
        BtMacro *m = ctx->table[i];
        while (m != NULL) {
            BtMacro *next = m->next;
            free(m->name);
            free(m->text);
            free(m);
            m = next;
        }
    }
    bstr_free(&ctx->err);
    free(ctx);
}

void bbt_stderr_add(BbtContext *ctx, const char *line) {
    bstr_adds(&ctx->err, line);
    bstr_addc(&ctx->err, '\n');
}

void bbt_delete_macro(BbtContext *ctx, const char *macro) {
    BtMacro *m = bt_macro_get(ctx, macro);
    if (m == NULL) {
        return;
    }
    bt_macro_delete(ctx, m);
}

void bbt_delete_all_macros(BbtContext *ctx) {
    for (size_t i = 0; i < BT_NUM_MACROS; ++i) {
        BtMacro *m = ctx->table[i];
        while (m != NULL) {
            BtMacro *next = m->next;
            free(m->name);
            free(m->text);
            free(m);
            m = next;
        }
        ctx->table[i] = NULL;
    }
}

bool bbt_add_macro_text(BbtContext *ctx, const char *macro, const char *text) {
    return bt_add_macro_text(ctx, NULL, macro, text, NULL, 0);
}

char *bbt_stderr_take(BbtContext *ctx, size_t *out_n) {
    *out_n = ctx->err.length;
    return bstr_take(&ctx->err);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Reading the file's bytes in its encoding (File::Slurper::read_text) */

typedef enum {
    TB_ENC_UTF8,
    TB_ENC_LATIN1,
    TB_ENC_ASCII,
    TB_ENC_OTHER
} TbEncoding;

static bool tb_ascii_equal_ignoring_case(const char *a, const char *b) {
    return bt_same_name(a, b);
}

static TbEncoding tb_encoding_kind(const char *encoding) {
    /* File::Slurper uses :utf8_strict for /^utf-?8\b/i */
    if ((encoding[0] == 'u' || encoding[0] == 'U') && (encoding[1] == 't' || encoding[1] == 'T') &&
        (encoding[2] == 'f' || encoding[2] == 'F')) {
        size_t i = 3;
        if (encoding[i] == '-') {
            i += 1;
        }
        if (encoding[i] == '8') {
            unsigned char next = (unsigned char)encoding[i + 1];
            bool word = (next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') || (next >= '0' && next <= '9') ||
                        next == '_' || next >= 0x80;
            if (!word) {
                return TB_ENC_UTF8;
            }
        }
    }
    static const char *const latin1[] = {"latin1", "latin-1", "iso-8859-1", "iso8859-1", "iso_8859-1", "l1"};
    for (size_t i = 0; i < sizeof latin1 / sizeof latin1[0]; ++i) {
        if (tb_ascii_equal_ignoring_case(encoding, latin1[i])) {
            return TB_ENC_LATIN1;
        }
    }
    static const char *const ascii[] = {"ascii", "us-ascii", "ansi_x3.4-1968", "iso-646-us"};
    for (size_t i = 0; i < sizeof ascii / sizeof ascii[0]; ++i) {
        if (tb_ascii_equal_ignoring_case(encoding, ascii[i])) {
            return TB_ENC_ASCII;
        }
    }
    return TB_ENC_OTHER;
}

/* PerlIO::utf8_strict's decoding: NULL and *error set (to the croak text, without Perl's " at FILE line N.") for ill-formed
 * input, a surrogate, a noncharacter or a code point past U+10FFFF. */
static char *tb_read_utf8_strict(const unsigned char *s, size_t n, char **error) {
    *error = NULL;
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i];
        if (c < 0x80) {
            i += 1;
            continue;
        }
        size_t need = 0;
        uint32_t cp = 0;
        unsigned char lo = 0x80;
        unsigned char hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF) {
            need = 1;
            cp = c & 0x1F;
        } else if (c >= 0xE0 && c <= 0xEF) {
            need = 2;
            cp = c & 0x0F;
            if (c == 0xE0) {
                lo = 0xA0;
            }
            if (c == 0xED) {
                hi = 0x9F;
            }
        } else if (c >= 0xF0 && c <= 0xF4) {
            need = 3;
            cp = c & 0x07;
            if (c == 0xF0) {
                lo = 0x90;
            }
            if (c == 0xF4) {
                hi = 0x8F;
            }
        }
        /* the maximal subpart of an ill-formed sequence */
        size_t len = 1;
        bool ok = need > 0;
        if (ok) {
            for (size_t k = 1; k <= need; ++k) {
                if (i + k >= n) {
                    ok = false;
                    break;
                }
                unsigned char d = s[i + k];
                unsigned char low = 0x80;
                unsigned char high = 0xBF;
                if (k == 1) {
                    low = lo;
                    high = hi;
                }
                if (d < low || d > high) {
                    ok = false;
                    break;
                }
                cp = (cp << 6) | (d & 0x3F);
                len += 1;
            }
        }
        if (!ok) {
            BStr message = {0};
            bstr_adds(&message, "Can't decode ill-formed UTF-8 octet sequence <");
            for (size_t k = 0; k < len; ++k) {
                if (k > 0) {
                    bstr_addc(&message, ' ');
                }
                bstr_printf(&message, "%02X", s[i + k]);
            }
            bstr_addc(&message, '>');
            *error = bstr_take(&message);
            return NULL;
        }
        if ((cp >= 0xFDD0 && cp <= 0xFDEF) || (cp & 0xFFFE) == 0xFFFE) {
            BStr message = {0};
            bstr_printf(&message, "Can't interchange noncharacter code point U+%.4X", (unsigned)cp);
            *error = bstr_take(&message);
            return NULL;
        }
        i += len;
    }
    char *out = xmalloc(n + 1);
    memcpy(out, s, n);
    out[n] = 0;
    return out;
}

static char *tb_read_latin1(const unsigned char *s, size_t n, size_t *out_n) {
    BStr out = {0};
    bstr_reserve(&out, n);
    for (size_t i = 0; i < n; ++i) {
        bstr_add_cp(&out, s[i]);
    }
    *out_n = out.length;
    return bstr_take(&out);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Biber's preprocess_file, parse_decode and cache_data loop */

/* Biber's MONTHS (Constants.pm) */
static const char *const tb_month_numbers[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12"};

static void tb_set_message(BbtFile *out, BbtReadStatus status, const char *text) {
    out->status = status;
    free(out->message);
    out->message = xstrdup(text);
}

static bool tb_is_verbatim(const BbtOptions *opt, const char *field) {
    for (size_t i = 0; i < opt->verbatim_count; ++i) {
        if (tb_fc_equal(field, opt->verbatim_fields[i])) {
            return true;
        }
    }
    return false;
}

/* $s =~ s/\R/\n/g: CR LF, and each of LF, VT, FF, CR, NEL, LS, PS, become LF. */
static char *tb_normalise_line_ends(const char *s, size_t n, size_t *out_n) {
    BStr out = {0};
    bstr_reserve(&out, n);
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0x0D && i + 1 < n && s[i + 1] == 0x0A) {
            bstr_addc(&out, '\n');
            i += 2;
            continue;
        }
        if (c >= 0x0A && c <= 0x0D) {
            bstr_addc(&out, '\n');
            i += 1;
            continue;
        }
        if (c == 0xC2 && i + 1 < n && (unsigned char)s[i + 1] == 0x85) {
            bstr_addc(&out, '\n');
            i += 2;
            continue;
        }
        if (c == 0xE2 && i + 2 < n && (unsigned char)s[i + 1] == 0x80 &&
            ((unsigned char)s[i + 2] == 0xA8 || (unsigned char)s[i + 2] == 0xA9)) {
            bstr_addc(&out, '\n');
            i += 3;
            continue;
        }
        bstr_addc(&out, (char)c);
        i += 1;
    }
    *out_n = out.length;
    return bstr_take(&out);
}

static void tb_parse_buffer(BbtContext *ctx, const char *btparse_name, const char *text, size_t n, Bt *b) {
    memset(b, 0, sizeof *b);
    b->ctx = ctx;
    b->filename = btparse_name;
    b->in = (const unsigned char *)text;
    b->in_n = n;
    b->asp = BT_STACKSIZE;
    b->ast_sp = BT_STACKSIZE;
}

static void tb_parse_free(Bt *b) {
    bt_free_nodes(b);
    free(b->lextext);
    b->lextext = NULL;
    free(b->fatal_message);
    b->fatal_message = NULL;
}

/* parse_decode(): the text Biber writes back for the second parse. Returns NULL (with *error) when latex_decode refuses. */
static char *tb_parse_decode(const TbRawEntry *entries, size_t count, const BbtOptions *opt, size_t *out_n,
                             const char **error) {
    BStr lbuf = {0};
    *error = NULL;
    for (size_t i = 0; i < count; ++i) {
        const TbRawEntry *e = &entries[i];
        switch (e->metatype) {
        case BT_BTE_REGULAR: {
            char *type = tb_result(e->type);
            char *key = tb_result(e->key);
            bstr_addc(&lbuf, '@');
            bstr_adds(&lbuf, type);
            bstr_addc(&lbuf, '{');
            if (key != NULL) {
                bstr_adds(&lbuf, key);
            }
            bstr_adds(&lbuf, ",\n");
            free(type);
            free(key);
            for (size_t f = 0; f < e->field_count; ++f) {
                char *name = tb_result(e->fields[f].name);
                bool found = false;
                char *value = tb_result(tb_get_raw(e, name, &found));
                if (value != NULL && !tb_is_verbatim(opt, name)) {
                    size_t decoded_n = 0;
                    char *decoded = brec_latex_decode(opt->recode, value, strlen(value), &decoded_n, error);
                    free(value);
                    value = decoded;
                    if (decoded == NULL) {
                        free(name);
                        bstr_free(&lbuf);
                        return NULL;
                    }
                }
                bstr_adds(&lbuf, "  ");
                bstr_adds(&lbuf, name);
                bstr_adds(&lbuf, " = {");
                if (value != NULL) {
                    bstr_adds(&lbuf, value);
                }
                bstr_adds(&lbuf, "},\n");
                free(name);
                free(value);
            }
            bstr_adds(&lbuf, "\n}\n\n");
            break;
        }
        case BT_BTE_PREAMBLE: {
            char *value = tb_result(e->value);
            bstr_adds(&lbuf, "@PREAMBLE{\"");
            if (value != NULL) {
                bstr_adds(&lbuf, value);
            }
            bstr_adds(&lbuf, "\"}\n");
            free(value);
            break;
        }
        case BT_BTE_COMMENT: {
            char *value = tb_result(e->value);
            bstr_adds(&lbuf, "@COMMENT{");
            if (value != NULL) {
                bstr_adds(&lbuf, value);
            }
            bstr_adds(&lbuf, "}\n");
            free(value);
            break;
        }
        case BT_BTE_MACRODEF: {
            bstr_adds(&lbuf, "@STRING{");
            for (size_t f = 0; f < e->field_count; ++f) {
                char *name = tb_result(e->fields[f].name);
                bool found = false;
                char *value = tb_result(tb_get_raw(e, name, &found));
                bstr_adds(&lbuf, name);
                bstr_adds(&lbuf, " = {");
                if (value != NULL) {
                    bstr_adds(&lbuf, value);
                }
                bstr_addc(&lbuf, '}');
                free(name);
                free(value);
            }
            bstr_adds(&lbuf, "}\n");
            break;
        }
        case BT_BTE_UNKNOWN:
            /* ast_to_hash croaks before an entry of unknown metatype reaches Perl */
            break;
        }
    }
    *out_n = lbuf.length;
    return bstr_take(&lbuf);
}

static void tb_convert_entries(const TbRawEntry *raw, size_t count, BbtFile *out) {
    out->entries = xcalloc(count, sizeof *out->entries);
    out->entry_count = count;
    for (size_t i = 0; i < count; ++i) {
        const TbRawEntry *r = &raw[i];
        BbtEntry *e = &out->entries[i];
        switch (r->metatype) {
        case BT_BTE_UNKNOWN:
            e->metatype = BBT_META_UNKNOWN;
            break;
        case BT_BTE_REGULAR:
            e->metatype = BBT_META_REGULAR;
            break;
        case BT_BTE_COMMENT:
            e->metatype = BBT_META_COMMENT;
            break;
        case BT_BTE_PREAMBLE:
            e->metatype = BBT_META_PREAMBLE;
            break;
        case BT_BTE_MACRODEF:
            e->metatype = BBT_META_MACRODEF;
            break;
        }
        e->type = tb_result(r->type);
        e->key = tb_result(r->key);
        e->parse_ok = r->status;
        e->value = tb_result(r->value);
        e->field_count = r->field_count;
        e->fields = xcalloc(r->field_count + 1, sizeof *e->fields);
        for (size_t f = 0; f < r->field_count; ++f) {
            e->fields[f].name = tb_result(r->fields[f].name);
            bool found = false;
            e->fields[f].value = tb_result(tb_get_raw(r, e->fields[f].name, &found));
        }
    }
}

static void tb_free_raw(TbRawEntry *raw, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        tb_raw_entry_free(&raw[i]);
    }
    free(raw);
}

/* One parse with Text::BibTeX; false (and *fatal) when libbtparse or the XS would end the run. */
static bool tb_parse(BbtContext *ctx, const char *btparse_name, const char *text, size_t n, TbRawEntry **raw,
                     size_t *count, char **fatal) {
    Bt *b = xcalloc(1, sizeof *b);
    tb_parse_buffer(ctx, btparse_name, text, n, b);
    *raw = NULL;
    *count = 0;
    *fatal = NULL;
    if (setjmp(b->fatal_jump) != 0) {
        *fatal = b->fatal_message;
        b->fatal_message = NULL;
        tb_free_raw(b->raw, b->raw_count);
        tb_parse_free(b);
        free(b);
        return false;
    }
    b->can_jump = true;
    tb_read_entries(b);
    *raw = b->raw;
    *count = b->raw_count;
    tb_parse_free(b);
    free(b);
    return true;
}

static bool tb_contains_nul(const char *s, size_t n) {
    return memchr(s, 0, n) != NULL;
}

/* extract_entries' checks and the read of preprocess_file: the file's text in *text_out (malloc'd), or false with out's
 * status and message set. */
static bool tb_decode(const char *path, const char *bytes, size_t n, const char *encoding, BbtFile *out, char **text_out,
                      size_t *text_n_out) {
    BStr message = {0};
    /* extract_entries: check_empty */
    if (n == 0) {
        bstr_printf(&message, "Data source '%s' is empty, ignoring", path);
        tb_set_message(out, BBT_READ_EMPTY, bstr_cstr(&message));
        bstr_free(&message);
        return false;
    }
    TbEncoding kind = tb_encoding_kind(encoding);
    if (kind == TB_ENC_OTHER) {
        bstr_printf(&message, "reading a data file in the encoding '%s' is not supported (UTF-8, latin1 and ascii are)",
                    encoding);
        tb_set_message(out, BBT_READ_UNSUPPORTED, bstr_cstr(&message));
        bstr_free(&message);
        return false;
    }
    /* extract_entries: slurp_switchr($filename, $encoding), then the "@" check; preprocess_file reads again, ascii as
     * UTF-8 */
    char *text = NULL;
    size_t text_n = 0;
    if (kind == TB_ENC_ASCII) {
        for (size_t i = 0; i < n; ++i) {
            if ((unsigned char)bytes[i] >= 0x80) {
                bstr_printf(&message, "Data file '%s' cannot be read in encoding '%s': ascii \"\\x%02X\" does not map to "
                                      "Unicode",
                            path, encoding, (unsigned)(unsigned char)bytes[i]);
                tb_set_message(out, BBT_READ_ERROR, bstr_cstr(&message));
                bstr_free(&message);
                return false;
            }
        }
    }
    if (kind == TB_ENC_LATIN1) {
        text = tb_read_latin1((const unsigned char *)bytes, n, &text_n);
    } else {
        char *error = NULL;
        text = tb_read_utf8_strict((const unsigned char *)bytes, n, &error);
        if (text == NULL) {
            bstr_printf(&message, "Data file '%s' cannot be read in encoding '%s': %s", path, encoding, error);
            free(error);
            tb_set_message(out, BBT_READ_ERROR, bstr_cstr(&message));
            bstr_free(&message);
            return false;
        }
        text_n = n;
    }
    /* `unless (eval {$tbuf = slurp_switchr(...)->$*})` is also false for a file that is just "0", with an empty $@ */
    if (text_n == 1 && text[0] == '0') {
        free(text);
        bstr_printf(&message, "Data file '%s' cannot be read in encoding '%s': ", path, encoding);
        tb_set_message(out, BBT_READ_ERROR, bstr_cstr(&message));
        bstr_free(&message);
        return false;
    }
    if (memchr(text, '@', text_n) == NULL) {
        free(text);
        bstr_printf(&message, "Data source '%s' contains no BibTeX entries/macros, ignoring", path);
        tb_set_message(out, BBT_READ_NO_AT, bstr_cstr(&message));
        bstr_free(&message);
        return false;
    }
    if (tb_contains_nul(text, text_n)) {
        free(text);
        bstr_printf(&message, "the data file '%s' holds a NUL character, which is not supported", path);
        tb_set_message(out, BBT_READ_UNSUPPORTED, bstr_cstr(&message));
        bstr_free(&message);
        return false;
    }
    bstr_free(&message);
    *text_out = text;
    *text_n_out = text_n;
    return true;
}

BbtReadStatus bbt_check_file(const char *path, const char *bytes, size_t n, const char *encoding, char **message) {
    BbtFile out;
    memset(&out, 0, sizeof out);
    out.status = BBT_READ_OK;
    char *text = NULL;
    size_t text_n = 0;
    *message = NULL;
    if (!tb_decode(path, bytes, n, encoding, &out, &text, &text_n)) {
        *message = out.message;
        return out.status;
    }
    free(text);
    return BBT_READ_OK;
}

void bbt_read_file(BbtContext *ctx, const char *path, const char *bytes, size_t n, const char *encoding,
                   const char *btparse_name, const BbtOptions *opt, BbtFile *out) {
    memset(out, 0, sizeof *out);
    out->status = BBT_READ_OK;
    BStr message = {0};
    char *text = NULL;
    size_t text_n = 0;
    if (!tb_decode(path, bytes, n, encoding, out, &text, &text_n)) {
        bstr_free(&message);
        return;
    }
    /* preprocess_file: NFD, the BOM, line ends */
    size_t nfd_n = 0;
    char *nfd = bu_nfd(text, text_n, &nfd_n);
    free(text);
    size_t start = 0;
    if (nfd_n >= 3 && (unsigned char)nfd[0] == 0xEF && (unsigned char)nfd[1] == 0xBB && (unsigned char)nfd[2] == 0xBF) {
        start = 3;
    }
    size_t buf_n = 0;
    char *buf = tb_normalise_line_ends(nfd + start, nfd_n - start, &buf_n);
    free(nfd);
    /* parse_decode: the first parse */
    TbRawEntry *raw = NULL;
    size_t raw_count = 0;
    char *fatal = NULL;
    if (!tb_parse(ctx, btparse_name, buf, buf_n, &raw, &raw_count, &fatal)) {
        free(buf);
        tb_set_message(out, BBT_READ_FATAL, fatal);
        free(fatal);
        return;
    }
    free(buf);
    const char *decode_error = NULL;
    size_t lbuf_n = 0;
    char *lbuf = tb_parse_decode(raw, raw_count, opt, &lbuf_n, &decode_error);
    tb_free_raw(raw, raw_count);
    if (lbuf == NULL) {
        tb_set_message(out, BBT_READ_UNSUPPORTED, decode_error);
        return;
    }
    if (!opt->nostdmacros) {
        for (int i = 0; i < 12; ++i) {
            if (!bt_add_macro_text(ctx, NULL, tb_month_names[i], tb_month_numbers[i], NULL, 0)) {
                free(lbuf);
                bstr_printf(&ctx->err, "sym: string table overflow (%d chars)\n", (int)BT_STRING_SIZE);
                tb_set_message(out, BBT_READ_FATAL, "libbtparse ends the run: sym: string table overflow");
                return;
            }
        }
    }
    /* write_text of the decoded buffer: a surrogate or noncharacter from \char is written (in Perl's UTF-8, with a Perl
     * warning that Biber ignores) and read back by the second parse as it is */
    if (tb_contains_nul(lbuf, lbuf_n)) {
        free(lbuf);
        bstr_printf(&message, "the data file '%s' decodes to a NUL character (\\char0), which is not supported", path);
        tb_set_message(out, BBT_READ_UNSUPPORTED, bstr_cstr(&message));
        bstr_free(&message);
        return;
    }
    /* cache_data: the second parse */
    if (!tb_parse(ctx, btparse_name, lbuf, lbuf_n, &raw, &raw_count, &fatal)) {
        free(lbuf);
        tb_set_message(out, BBT_READ_FATAL, fatal);
        free(fatal);
        return;
    }
    free(lbuf);
    tb_convert_entries(raw, raw_count, out);
    tb_free_raw(raw, raw_count);
}

void bbt_file_free(BbtFile *file) {
    for (size_t i = 0; i < file->entry_count; ++i) {
        BbtEntry *e = &file->entries[i];
        free(e->type);
        free(e->key);
        free(e->value);
        for (size_t f = 0; f < e->field_count; ++f) {
            free(e->fields[f].name);
            free(e->fields[f].value);
        }
        free(e->fields);
    }
    free(file->entries);
    free(file->message);
    memset(file, 0, sizeof *file);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * split_list (names.c: bt_split_list) */

static void tb_name_warning(BbtContext *ctx, const char *message) {
    /* name_loc: filename NULL, line 0, "name" with number 0: neither is printed */
    bt_report_ctx(ctx, BTERR_CONTENT, NULL, 0, "name", 0, message);
}

char **bbt_split_list(BbtContext *ctx, const char *value, const char *delim, size_t *out_count, bool *out_fatal) {
    *out_count = 0;
    *out_fatal = false;
    size_t nfc_n = 0;
    char *string = bu_nfc(value, strlen(value), &nfc_n);
    /* the XS takes a char*: the text stops at a NUL */
    int string_len = (int)strlen(string);
    int delim_len = (int)strlen(delim);
    if (string_len == 0 || delim_len == 0) {
        free(string);
        return NULL;
    }
    int maxdiv = string_len / delim_len + 1;
    int *start = xcalloc((size_t)maxdiv + 1, sizeof *start);
    int *stop = xcalloc((size_t)maxdiv + 1, sizeof *stop);
    int depth = 0;
    int i = 0;
    int j = 0;
    int inword = 1;
    int numdiv = 0;
    start[0] = 0;
    while (i < string_len) {
        if (depth == 0 && !inword && bt_ascii_lower((unsigned char)string[i]) == (unsigned char)delim[j]) {
            j += 1;
            i += 1;
            if (j == delim_len && string[i] == ' ') {
                stop[numdiv] = i - delim_len - 1;
                numdiv += 1;
                i += 1;
                start[numdiv] = i;
                j = 0;
            }
        } else {
            char c = string[i];
            if (c == '{') {
                depth += 1;
            } else if (c == '}') {
                if (depth > 0) {
                    depth -= 1;
                } else {
                    tb_name_warning(ctx, "unmatched '}' (ignoring)");
                }
            }
            inword = (i < string_len) && (string[i] != ' ');
            i += 1;
            j = 0;
        }
    }
    if (depth != 0) {
        tb_name_warning(ctx, "unmatched '{' (ignoring)");
    }
    stop[numdiv] = string_len;
    size_t count = (size_t)numdiv + 1;
    char **parts = xcalloc(count, sizeof *parts);
    for (size_t k = 0; k < count; ++k) {
        if (stop[k] > start[k]) {
            size_t part_n = 0;
            char *part = tb_decode_utf8(string + start[k], (size_t)(stop[k] - start[k]), &part_n);
            parts[k] = bu_nfd(part, part_n, &part_n);
            free(part);
        } else if (stop[k] < start[k]) {
            /* the XS gives undef, which _process_result turns into "" (NFD(undef), with a Perl warning) */
            parts[k] = xstrdup("");
            bt_report_ctx(ctx, BTERR_CONTENT, NULL, 0, "substring", (int)k + 1, "empty substring");
        } else {
            /* internal_error() aborts the process */
            char message[64];
            snprintf(message, sizeof message, "stop == start for substring %d", (int)k);
            bt_report_ctx(ctx, BTERR_INTERNAL, NULL, -1, NULL, -1, message);
            bbt_parts_free(parts, count);
            free(start);
            free(stop);
            free(string);
            *out_fatal = true;
            return NULL;
        }
    }
    free(start);
    free(stop);
    free(string);
    *out_count = count;
    return parts;
}

void bbt_parts_free(char **parts, size_t count) {
    if (parts == NULL) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        free(parts[i]);
    }
    free(parts);
}
