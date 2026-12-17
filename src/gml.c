/* GML lexer and parser (GM6 dialect). Produces an AST (gml.h); gmleval.c runs it.
 * GML is sloppy on purpose: semicolons are optional, '=' is assignment at the start of a statement and comparison
 * inside an expression, 'if x y+=1' needs no parentheses, begin/end and then/do are optional words. */
#include "gml.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static void* xcalloc(size_t n, size_t sz) { void* p = calloc(n ? n : 1, sz ? sz : 1); if (!p) { fprintf(stderr, "out of memory\n"); exit(1); } return p; }

/* ------------------------------------------------------------------ strings */
Str* str_new(const char* s, int len) {
    Str* r = xcalloc(1, sizeof(Str) + (size_t)len);
    r->rc = 1; r->len = len;
    if (s) memcpy(r->s, s, (size_t)len);
    r->s[len] = 0;
    return r;
}
Val vcopy(Val v) { if (v.t == V_STR) v.s->rc++; return v; }
void vfree(Val v) { if (v.t == V_STR && --v.s->rc == 0) free(v.s); }
Val vstr_c(const char* c) { return vstr(str_new(c, (int)strlen(c))); }
const char* vcstr(Val* v) { return v->t == V_STR ? v->s->s : ""; }

/* ------------------------------------------------------------------ symbols */
static char** g_symname; static int g_nsym, g_symcap;
static int* g_symhash; static int g_hashcap;
static unsigned hash_str(const char* s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }
static void sym_rehash(int cap) {
    int i;
    free(g_symhash);
    g_symhash = xcalloc((size_t)cap, sizeof(int));
    g_hashcap = cap;
    for (i = 0; i < g_nsym; i++) {
        unsigned h = hash_str(g_symname[i]) & (unsigned)(cap - 1);
        while (g_symhash[h]) h = (h + 1) & (unsigned)(cap - 1);
        g_symhash[h] = i + 1;
    }
}
int sym_intern(const char* name) {
    unsigned h;
    if (!g_hashcap) {
        int i;
        static const char* const bn[] = {
#define X(n) #n,
            BUILTIN_VARS(X)
#undef X
        };
        g_symcap = 1024; g_symname = xcalloc((size_t)g_symcap, sizeof(char*));
        sym_rehash(4096);
        for (i = 0; i < BV_COUNT; i++) { g_symname[g_nsym++] = strdup(bn[i]); }
        sym_rehash(4096);
    }
    h = hash_str(name) & (unsigned)(g_hashcap - 1);
    while (g_symhash[h]) {
        if (!strcmp(g_symname[g_symhash[h] - 1], name)) return g_symhash[h] - 1;
        h = (h + 1) & (unsigned)(g_hashcap - 1);
    }
    if (g_nsym == g_symcap) { g_symcap *= 2; g_symname = realloc(g_symname, (size_t)g_symcap * sizeof(char*)); }
    g_symname[g_nsym] = strdup(name);
    g_symhash[h] = ++g_nsym;
    if (g_nsym * 2 > g_hashcap) sym_rehash(g_hashcap * 2);
    return g_nsym - 1;
}
const char* sym_name(int id) { return id >= 0 && id < g_nsym ? g_symname[id] : "?"; }
int sym_count(void) { return g_nsym; }
/* builtin variables occupy symbol ids 0..BV_COUNT-1 (interned first) */
int gml_builtin_var(const char* name) { int id = sym_intern(name); return id < BV_COUNT ? id : -1; }

static GmlConstFn r_const; static GmlScriptFn r_script; static GmlBuiltinFn r_builtin;
void gml_set_resolvers(GmlConstFn c, GmlScriptFn s, GmlBuiltinFn b) { r_const = c; r_script = s; r_builtin = b; }

/* ------------------------------------------------------------------ lexer */
enum { T_EOF, T_NUM, T_STR, T_ID, T_OP };
/* operator codes: single chars as themselves, longer ones from 256 */
enum { O_SHL = 256, O_SHR, O_LE, O_GE, O_EQ, O_NE, O_ANDAND, O_OROR, O_XORXOR, O_ADDEQ, O_SUBEQ, O_MULEQ, O_DIVEQ, O_OREQ, O_ANDEQ, O_XOREQ, O_INC, O_DEC, O_ASSIGN2 };
typedef struct { int k; int op; double d; char* s; int len; int line; } Tok;
typedef struct {
    Tok* t; int n, cap, pos;
    char* err; int errline;
    const char* where;
    /* locals */
    char* lname[64]; int nlocal;
    int uses_args;
} P;

static void tok_add(P* p, Tok t) {
    if (p->n == p->cap) { p->cap = p->cap ? p->cap * 2 : 256; p->t = realloc(p->t, (size_t)p->cap * sizeof(Tok)); }
    p->t[p->n++] = t;
}
static void perr(P* p, int line, const char* fmt, const char* a) {
    if (p->err) return;
    p->err = malloc(256);
    snprintf(p->err, 256, "%s line %d: ", p->where ? p->where : "code", line);
    snprintf(p->err + strlen(p->err), 256 - strlen(p->err), fmt, a ? a : "");
    p->errline = line;
}
static int lex(P* p, const char* s) {
    int line = 1;
    while (*s) {
        Tok t; memset(&t, 0, sizeof t); t.line = line;
        if (*s == '\n') { line++; s++; continue; }
        if (isspace((unsigned char)*s)) { s++; continue; }
        if (s[0] == '/' && s[1] == '/') { while (*s && *s != '\n') s++; continue; }
        if (s[0] == '/' && s[1] == '*') { s += 2; while (*s && !(s[0] == '*' && s[1] == '/')) { if (*s == '\n') line++; s++; } if (*s) s += 2; continue; }
        if (isalpha((unsigned char)*s) || *s == '_') {
            const char* b = s;
            while (isalnum((unsigned char)*s) || *s == '_') s++;
            t.k = T_ID; t.len = (int)(s - b); t.s = strndup(b, (size_t)t.len);
        } else if (isdigit((unsigned char)*s) || (*s == '.' && isdigit((unsigned char)s[1]))) {
            char* e;
            t.k = T_NUM; t.d = strtod(s, &e); s = e;
        } else if (*s == '$' && isxdigit((unsigned char)s[1])) {
            t.k = T_NUM; s++; t.d = 0;
            while (isxdigit((unsigned char)*s)) { t.d = t.d * 16 + (isdigit((unsigned char)*s) ? *s - '0' : (tolower((unsigned char)*s) - 'a' + 10)); s++; }
        } else if (*s == '"' || *s == '\'') {
            char q = *s++; const char* b = s;
            while (*s && *s != q) { if (*s == '\n') line++; s++; }
            if (!*s) { perr(p, line, "unterminated string%s", ""); return 0; }
            t.k = T_STR; t.len = (int)(s - b); t.s = strndup(b, (size_t)t.len); s++;
        } else {
            t.k = T_OP;
            switch (*s) {
            case '<': if (s[1] == '<') { t.op = O_SHL; s += 2; } else if (s[1] == '=') { t.op = O_LE; s += 2; } else if (s[1] == '>') { t.op = O_NE; s += 2; } else { t.op = '<'; s++; } break;
            case '>': if (s[1] == '>') { t.op = O_SHR; s += 2; } else if (s[1] == '=') { t.op = O_GE; s += 2; } else { t.op = '>'; s++; } break;
            case '=': if (s[1] == '=') { t.op = O_EQ; s += 2; } else { t.op = '='; s++; } break;
            case '!': if (s[1] == '=') { t.op = O_NE; s += 2; } else { t.op = '!'; s++; } break;
            case '&': if (s[1] == '&') { t.op = O_ANDAND; s += 2; } else if (s[1] == '=') { t.op = O_ANDEQ; s += 2; } else { t.op = '&'; s++; } break;
            case '|': if (s[1] == '|') { t.op = O_OROR; s += 2; } else if (s[1] == '=') { t.op = O_OREQ; s += 2; } else { t.op = '|'; s++; } break;
            case '^': if (s[1] == '^') { t.op = O_XORXOR; s += 2; } else if (s[1] == '=') { t.op = O_XOREQ; s += 2; } else { t.op = '^'; s++; } break;
            case '+': if (s[1] == '+') { t.op = O_INC; s += 2; } else if (s[1] == '=') { t.op = O_ADDEQ; s += 2; } else { t.op = '+'; s++; } break;
            case '-': if (s[1] == '-') { t.op = O_DEC; s += 2; } else if (s[1] == '=') { t.op = O_SUBEQ; s += 2; } else { t.op = '-'; s++; } break;
            case '*': if (s[1] == '=') { t.op = O_MULEQ; s += 2; } else { t.op = '*'; s++; } break;
            case '/': if (s[1] == '=') { t.op = O_DIVEQ; s += 2; } else { t.op = '/'; s++; } break;
            case ':': if (s[1] == '=') { t.op = O_ASSIGN2; s += 2; } else { t.op = ':'; s++; } break;
            case '(': case ')': case '[': case ']': case '{': case '}': case ',': case ';': case '.': case '~': t.op = *s++; break;
            default: perr(p, line, "unexpected character '%c'", (char[]){*s, 0}); return 0;
            }
        }
        tok_add(p, t);
    }
    { Tok e; memset(&e, 0, sizeof e); e.k = T_EOF; e.line = line; tok_add(p, e); }
    return 1;
}

/* ------------------------------------------------------------------ parser */
static Tok* cur(P* p) { return &p->t[p->pos]; }
static Tok* peek(P* p, int k) { int i = p->pos + k; return &p->t[i < p->n ? i : p->n - 1]; }
static int is_op(P* p, int op) { return cur(p)->k == T_OP && cur(p)->op == op; }
static int is_id(P* p, const char* s) { return cur(p)->k == T_ID && !strcmp(cur(p)->s, s); }
static int accept_op(P* p, int op) { if (is_op(p, op)) { p->pos++; return 1; } return 0; }
static int accept_id(P* p, const char* s) { if (is_id(p, s)) { p->pos++; return 1; } return 0; }
static Node* nn(P* p, int k) { Node* n = xcalloc(1, sizeof *n); n->k = (uint8_t)k; n->line = cur(p)->line; return n; }
static void list_add(Node* n, Node* c) { n->list = realloc(n->list, (size_t)(n->n + 1) * sizeof(Node*)); n->list[n->n++] = c; }

static Node* parse_expr(P* p);
static Node* parse_stmt(P* p);

static int is_keyword(const char* s) {
    static const char* const kw[] = { "if", "else", "while", "do", "until", "for", "repeat", "switch", "case", "default", "with", "break", "continue", "exit",
        "return", "var", "globalvar", "then", "begin", "end", "and", "or", "xor", "not", "div", "mod", NULL };
    int i;
    for (i = 0; kw[i]; i++) if (!strcmp(s, kw[i])) return 1;
    return 0;
}
static int local_find(P* p, const char* name) {
    int i;
    for (i = 0; i < p->nlocal; i++) if (!strcmp(p->lname[i], name)) return i;
    return -1;
}
static char* g_globalvars[512]; static int g_nglobalvars;      /* 'globalvar' names are global from then on, in every code block */
static int is_globalvar(const char* n) { int i; for (i = 0; i < g_nglobalvars; i++) if (!strcmp(g_globalvars[i], n)) return 1; return 0; }

static Node* num_node(P* p, double d) { Node* n = nn(p, N_NUM); n->d = d; return n; }

static Node* parse_args(P* p, Node* call) {
    if (!accept_op(p, '(')) { perr(p, cur(p)->line, "( expected%s", ""); return call; }
    if (!accept_op(p, ')')) {
        do { if (is_op(p, ')')) break; list_add(call, parse_expr(p)); } while (!p->err && accept_op(p, ','));    /* a trailing comma is accepted (the original does) */
        if (!accept_op(p, ')')) perr(p, cur(p)->line, ") expected after arguments%s", "");
    }
    return call;
}
static void parse_subscripts(P* p, Node* v) {
    if (accept_op(p, '[')) {
        v->idx[0] = parse_expr(p);
        if (accept_op(p, ',')) v->idx[1] = parse_expr(p);
        if (!accept_op(p, ']')) perr(p, cur(p)->line, "] expected%s", "");
    }
}
/* identifier (already consumed) -> variable node in self scope, or a constant */
static Node* ident_node(P* p, const char* name, int allow_const) {
    Node* n;
    double cv;
    int li;
    if (!strcmp(name, "true")) return num_node(p, 1);
    if (!strcmp(name, "false")) return num_node(p, 0);
    if (!strcmp(name, "pi")) return num_node(p, 3.14159265358979323846);
    if (!strcmp(name, "self")) return num_node(p, -1);
    if (!strcmp(name, "other")) return num_node(p, -2);
    if (!strcmp(name, "all")) return num_node(p, -3);
    if (!strcmp(name, "noone")) return num_node(p, -4);
    if (!strcmp(name, "global")) return num_node(p, -5);
    if (!strcmp(name, "argument_count")) { n = nn(p, N_ARGC); return n; }
    n = nn(p, N_VAR);
    if (!strncmp(name, "argument", 8) && name[8] && isdigit((unsigned char)name[8]) && atoi(name + 8) < 16 && !name[9 + (name[9] != 0 ? 0 : 0)]) {
        /* argument0..9 */
    }
    if (!strncmp(name, "argument", 8)) {
        const char* q = name + 8; int ok = *q != 0;
        while (*q) { if (!isdigit((unsigned char)*q)) ok = 0; q++; }
        if (ok && atoi(name + 8) < 16) { n->scope = SC_LOCAL; n->sym = -1 - atoi(name + 8); p->uses_args = 1; return n; }
        if (!strcmp(name, "argument")) { n->scope = SC_LOCAL; n->sym = -100; p->uses_args = 1; parse_subscripts(p, n); return n; }
    }
    li = local_find(p, name);
    if (li >= 0) { n->scope = SC_LOCAL; n->sym = li; parse_subscripts(p, n); return n; }
    if (is_globalvar(name)) { n->scope = SC_GLOBAL; n->sym = sym_intern(name); parse_subscripts(p, n); return n; }
    if (allow_const && r_const && r_const(name, &cv)) { free(n); return num_node(p, cv); }
    n->scope = SC_SELF;
    { int b = gml_builtin_var(name); if (b >= 0) { n->flags |= NF_BUILTIN; n->sym = b; } else n->sym = sym_intern(name); }
    parse_subscripts(p, n);
    return n;
}
static Node* parse_primary(P* p) {
    Tok* t = cur(p);
    Node* n;
    if (t->k == T_NUM) { p->pos++; n = num_node(p, t->d); }
    else if (t->k == T_STR) { p->pos++; n = nn(p, N_STR); n->s = str_new(t->s, t->len); }
    else if (is_op(p, '(')) {
        p->pos++; n = parse_expr(p);
        if (!accept_op(p, ')')) perr(p, cur(p)->line, ") expected%s", "");
    } else if (t->k == T_ID && !is_keyword(t->s)) {
        char* name = t->s;
        p->pos++;
        if (is_op(p, '(')) {                       /* function or script call */
            int sc = r_script ? r_script(name) : -1;
            int mn = 0, mx = 16;
            const void* fn = NULL;
            if (sc >= 0) { n = nn(p, N_SCRIPT); n->sym = sc; }
            else {
                n = nn(p, N_CALL);
                fn = r_builtin ? r_builtin(name, &mn, &mx) : NULL;
                n->fn = fn; n->s = str_new(name, (int)strlen(name));
            }
            parse_args(p, n);
            if (sc < 0 && !fn) { /* unknown function: reported once per name by the caller via the node (fn == NULL) */ }
        } else {
            n = ident_node(p, name, 1);
        }
    } else {
        perr(p, t->line, "unexpected token in expression%s", "");
        n = num_node(p, 0);
    }
    /* postfix: .member and further subscripts on an expression */
    while (!p->err && is_op(p, '.') ) {
        Tok* m = peek(p, 1);
        Node* v;
        if (m->k != T_ID) break;
        p->pos += 2;
        v = nn(p, N_VAR);
        { int b = gml_builtin_var(m->s); if (b >= 0) { v->flags |= NF_BUILTIN; v->sym = b; } else v->sym = sym_intern(m->s); }
        /* scope from the left expression */
        if (n->k == N_NUM && n->d == -5) v->scope = SC_GLOBAL;
        else if (n->k == N_NUM && n->d == -1) v->scope = SC_SELF;
        else if (n->k == N_NUM && n->d == -2) v->scope = SC_OTHER;
        else if (n->k == N_NUM && n->d == -3) v->scope = SC_ALL;
        else if (n->k == N_NUM && n->d == -4) v->scope = SC_NOONE;
        else { v->scope = SC_EXPR; v->a = n; }
        parse_subscripts(p, v);
        n = v;
    }
    return n;
}
static Node* parse_unary(P* p) {
    Node* n;
    if (is_op(p, '-')) { p->pos++; n = nn(p, N_UNARY); n->op = OP_NEG; n->a = parse_unary(p); return n; }
    if (is_op(p, '+')) { p->pos++; n = nn(p, N_UNARY); n->op = OP_POS; n->a = parse_unary(p); return n; }
    if (is_op(p, '!') || is_id(p, "not")) { p->pos++; n = nn(p, N_UNARY); n->op = OP_NOT; n->a = parse_unary(p); return n; }
    if (is_op(p, '~')) { p->pos++; n = nn(p, N_UNARY); n->op = OP_BNOT; n->a = parse_unary(p); return n; }
    return parse_primary(p);
}
/* precedence climbing: 4 levels as in the Pascal-style original: logic < comparison < additive (+ - bitwise shifts) < multiplicative */
static int binop(P* p, int* prec) {
    Tok* t = cur(p);
    if (t->k == T_OP) {
        switch (t->op) {
        case O_ANDAND: *prec = 0; return OP_AND;
        case O_OROR: *prec = 0; return OP_OR;
        case O_XORXOR: *prec = 0; return OP_XOR;
        case '<': *prec = 1; return OP_LT;
        case O_LE: *prec = 1; return OP_LE;
        case O_EQ: case '=': *prec = 1; return OP_EQ;
        case O_NE: *prec = 1; return OP_NE;
        case '>': *prec = 1; return OP_GT;
        case O_GE: *prec = 1; return OP_GE;
        case '+': *prec = 2; return OP_ADD;
        case '-': *prec = 2; return OP_SUB;
        case O_SHL: *prec = 2; return OP_SHL;
        case O_SHR: *prec = 2; return OP_SHR;
        case '&': *prec = 2; return OP_BAND;
        case '|': *prec = 2; return OP_BOR;
        case '^': *prec = 2; return OP_BXOR;
        case '*': *prec = 3; return OP_MUL;
        case '/': *prec = 3; return OP_DIV;
        }
    } else if (t->k == T_ID) {
        if (!strcmp(t->s, "and")) { *prec = 0; return OP_AND; }
        if (!strcmp(t->s, "or")) { *prec = 0; return OP_OR; }
        if (!strcmp(t->s, "xor")) { *prec = 0; return OP_XOR; }
        if (!strcmp(t->s, "div")) { *prec = 3; return OP_IDIV; }
        if (!strcmp(t->s, "mod")) { *prec = 3; return OP_MOD; }
    }
    return -1;
}
static Node* parse_bin(P* p, int minprec) {
    Node* l = parse_unary(p);
    for (;;) {
        int prec, op = binop(p, &prec);
        Node* n;
        if (op < 0 || prec < minprec || p->err) return l;
        p->pos++;
        n = nn(p, N_BINARY); n->op = (uint8_t)op; n->a = l; n->b = parse_bin(p, prec + 1);
        l = n;
    }
}
static Node* parse_expr(P* p) { return parse_bin(p, 0); }

static int assign_op(P* p) {          /* returns OP_* for the assignment at the cursor, or -1 */
    Tok* t = cur(p);
    if (t->k != T_OP) return -1;
    switch (t->op) {
    case '=': case O_ASSIGN2: return OP_SET;
    case O_ADDEQ: return OP_ADD; case O_SUBEQ: return OP_SUB; case O_MULEQ: return OP_MUL; case O_DIVEQ: return OP_DIV;
    case O_OREQ: return OP_BOR; case O_ANDEQ: return OP_BAND; case O_XOREQ: return OP_BXOR;
    }
    return -1;
}
static Node* parse_block_body(P* p, int closer_brace) {
    Node* b = nn(p, N_BLOCK);
    while (!p->err && cur(p)->k != T_EOF) {
        if (closer_brace ? is_op(p, '}') : is_id(p, "end")) { p->pos++; return b; }
        list_add(b, parse_stmt(p));
    }
    perr(p, cur(p)->line, "missing closing brace or end%s", "");
    return b;
}
static Node* parse_stmt(P* p) {
    Tok* t = cur(p);
    Node* n;
    if (p->err) return nn(p, N_NOP);
    if (t->k == T_OP) {
        if (t->op == ';') { p->pos++; return nn(p, N_NOP); }
        if (t->op == '{') { p->pos++; return parse_block_body(p, 1); }
    }
    if (t->k == T_ID) {
        const char* w = t->s;
        if (!strcmp(w, "begin")) { p->pos++; return parse_block_body(p, 0); }
        if (!strcmp(w, "var")) {
            p->pos++;
            do {
                Tok* v = cur(p);
                if (v->k != T_ID) { perr(p, v->line, "variable name expected%s", ""); break; }
                if (local_find(p, v->s) < 0 && p->nlocal < 64) p->lname[p->nlocal++] = strdup(v->s);
                p->pos++;
            } while (accept_op(p, ','));
            accept_op(p, ';');
            return nn(p, N_NOP);
        }
        if (!strcmp(w, "globalvar")) {
            p->pos++;
            do {
                Tok* v = cur(p);
                if (v->k != T_ID) { perr(p, v->line, "variable name expected%s", ""); break; }
                if (!is_globalvar(v->s) && g_nglobalvars < 512) g_globalvars[g_nglobalvars++] = strdup(v->s);
                p->pos++;
            } while (accept_op(p, ','));
            accept_op(p, ';');
            return nn(p, N_NOP);
        }
        if (!strcmp(w, "if")) {
            p->pos++; n = nn(p, N_IF);
            n->a = parse_expr(p);
            accept_id(p, "then");
            n->b = parse_stmt(p);
            accept_op(p, ';');
            if (accept_id(p, "else")) n->c = parse_stmt(p);
            return n;
        }
        if (!strcmp(w, "while")) { p->pos++; n = nn(p, N_WHILE); n->a = parse_expr(p); accept_id(p, "do"); n->b = parse_stmt(p); return n; }
        if (!strcmp(w, "do")) {
            p->pos++; n = nn(p, N_DO); n->b = parse_stmt(p); accept_op(p, ';');
            if (!accept_id(p, "until")) perr(p, cur(p)->line, "until expected%s", "");
            n->a = parse_expr(p); accept_op(p, ';'); return n;
        }
        if (!strcmp(w, "for")) {
            p->pos++; n = nn(p, N_FOR);
            if (!accept_op(p, '(')) perr(p, cur(p)->line, "( expected after for%s", "");
            n->a = parse_stmt(p); accept_op(p, ';');
            n->b = parse_expr(p); accept_op(p, ';');
            n->c = parse_stmt(p);
            if (!accept_op(p, ')')) perr(p, cur(p)->line, ") expected%s", "");
            n->d2 = parse_stmt(p);
            return n;
        }
        if (!strcmp(w, "repeat")) { p->pos++; n = nn(p, N_REPEAT); n->a = parse_expr(p); n->b = parse_stmt(p); return n; }
        if (!strcmp(w, "with")) { p->pos++; n = nn(p, N_WITH); n->a = parse_expr(p); n->b = parse_stmt(p); return n; }
        if (!strcmp(w, "switch")) {
            p->pos++; n = nn(p, N_SWITCH); n->a = parse_expr(p);
            if (!accept_op(p, '{')) perr(p, cur(p)->line, "{ expected after switch%s", "");
            while (!p->err && !is_op(p, '}') && cur(p)->k != T_EOF) {
                if (accept_id(p, "case")) { Node* c = nn(p, N_CASE); c->a = parse_expr(p); if (!accept_op(p, ':')) perr(p, cur(p)->line, ": expected%s", ""); list_add(n, c); }
                else if (accept_id(p, "default")) { Node* c = nn(p, N_CASE); accept_op(p, ':'); list_add(n, c); }
                else list_add(n, parse_stmt(p));
            }
            if (!accept_op(p, '}')) perr(p, cur(p)->line, "} expected%s", "");
            return n;
        }
        if (!strcmp(w, "break")) { p->pos++; accept_op(p, ';'); return nn(p, N_BREAK); }
        if (!strcmp(w, "continue")) { p->pos++; accept_op(p, ';'); return nn(p, N_CONTINUE); }
        if (!strcmp(w, "exit")) { p->pos++; accept_op(p, ';'); return nn(p, N_EXIT); }
        if (!strcmp(w, "return")) { p->pos++; n = nn(p, N_RETURN); n->a = parse_expr(p); accept_op(p, ';'); return n; }
        if (is_keyword(w) && strcmp(w, "not")) { perr(p, t->line, "unexpected '%s'", w); p->pos++; return nn(p, N_NOP); }
    }
    /* assignment, increment, or call statement */
    if (is_op(p, O_INC) || is_op(p, O_DEC)) {                       /* ++x */
        int inc = cur(p)->op == O_INC;
        Node* v;
        p->pos++;
        v = parse_primary(p);
        n = nn(p, N_ASSIGN); n->op = inc ? OP_ADD : OP_SUB; n->a = v; n->b = num_node(p, 1);
        accept_op(p, ';'); return n;
    }
    {
        Node* lhs = parse_primary(p);
        int op;
        if (p->err) return nn(p, N_NOP);
        if (lhs->k == N_VAR && is_op(p, O_INC)) { p->pos++; n = nn(p, N_ASSIGN); n->op = OP_ADD; n->a = lhs; n->b = num_node(p, 1); accept_op(p, ';'); return n; }
        if (lhs->k == N_VAR && is_op(p, O_DEC)) { p->pos++; n = nn(p, N_ASSIGN); n->op = OP_SUB; n->a = lhs; n->b = num_node(p, 1); accept_op(p, ';'); return n; }
        op = assign_op(p);
        if (op >= 0) {
            if (lhs->k != N_VAR) { perr(p, cur(p)->line, "cannot assign to this expression%s", ""); return nn(p, N_NOP); }
            p->pos++;
            n = nn(p, N_ASSIGN); n->op = (uint8_t)op; n->a = lhs; n->b = parse_expr(p);
            accept_op(p, ';'); return n;
        }
        if (lhs->k == N_CALL || lhs->k == N_SCRIPT) { n = nn(p, N_EXPR); n->a = lhs; accept_op(p, ';'); return n; }
        perr(p, cur(p)->line, "statement expected%s", "");
        return nn(p, N_NOP);
    }
}

GmlCode* gml_compile(const char* src, const char* where) {
    P p;
    GmlCode* c = xcalloc(1, sizeof *c);
    Node* b;
    int i;
    memset(&p, 0, sizeof p);
    p.where = where;
    c->src = strdup(src);
    if (lex(&p, src)) {
        b = nn(&p, N_BLOCK);
        while (!p.err && cur(&p)->k != T_EOF) list_add(b, parse_stmt(&p));
        c->body = b;
    }
    c->nlocals = p.nlocal;
    c->nargs_used = p.uses_args;
    c->err = p.err;
    for (i = 0; i < p.nlocal; i++) free(p.lname[i]);
    for (i = 0; i < p.n; i++) free(p.t[i].s);
    free(p.t);
    return c;
}
void gml_free(GmlCode* c) { if (c) { free(c->err); free(c->src); free(c); } }
