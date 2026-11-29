/*
 * Lycoris Terminal core  —  C -> WebAssembly (freestanding, tanpa libc)
 *
 * Satu modul wasm berisi: virtual filesystem, parser baris perintah
 * (quote, $VAR, ~, glob, pipe |, redirect > >>, ; && ||) dan semua builtin.
 * JavaScript (terminal.js) hanya mengurus DOM + memindahkan string lewat
 * linear memory.  Tidak ada import sama sekali, jadi .wasm ini bisa
 * di-instantiate dengan `WebAssembly.instantiate(bytes, {})`.
 *
 * Build (lihat Makefile):
 *   clang --target=wasm32 -O2 -nostdlib -ffreestanding ... terminal.c -o terminal.wasm
 *   atau emcc -O2 -sSTANDALONE_WASM --no-entry ... (lihat Makefile)
 *
 * ABI (semua string = UTF-8 di linear memory):
 *   term_begin()                       reset arena sementara + buffer output
 *   term_alloc(n) -> ptr               alokasi sementara (valid sampai term_begin berikutnya)
 *   term_init()                        buat filesystem awal
 *   term_set_host(ptr,len)             hostname
 *   term_set_env(cols, ms, tzmin)      lebar kolom, epoch ms, offset zona waktu (menit)
 *   term_put(pp,pl,dp,dl,flags) -> 0   buat/timpa file (flags&1 = dilindungi)
 *   term_exec(ptr,len) -> status       jalankan satu baris perintah
 *   term_complete(ptr,len) -> n        autocomplete (lihat bawah)
 *   term_out_ptr()/term_out_len()      hasil stdout+stderr
 *   term_action() -> 0 none | 1 clear
 *   term_cwd() -> ptr                  direktori aktif untuk prompt ("~", "~/Blog", "/etc")
 *
 * Output memakai escape SGR (ESC[<n>m) untuk warna; JS yang mengubahnya jadi
 * <span> dengan escaping aman (C tidak pernah menghasilkan HTML mentah).
 */

typedef unsigned char u8;
typedef unsigned int u32;
typedef int i32;
typedef __SIZE_TYPE__ usize;
#define NULL ((void *)0)
#define EXPORT(n) __attribute__((export_name(n)))

/* ------------------------------------------------------------------ libc mini */
#define NOOPT __attribute__((optnone, used))
NOOPT void *memcpy(void *d, const void *s, usize n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
NOOPT void *memmove(void *d, const void *s, usize n) {
    u8 *a = d; const u8 *b = s;
    if (a < b) { while (n--) *a++ = *b++; }
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
NOOPT void *memset(void *d, int c, usize n) { u8 *a = d; while (n--) *a++ = (u8)c; return d; }
NOOPT int memcmp(const void *x, const void *y, usize n) {
    const u8 *a = x, *b = y;
    while (n--) { if (*a != *b) return *a - *b; a++; b++; }
    return 0;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int sstarts(const char *s, const char *p) { while (*p) { if (*s++ != *p++) return 0; } return 1; }
static int lc(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int scmp_ci(const char *a, const char *b) {
    while (*a && *b) { int x = lc((u8)*a), y = lc((u8)*b); if (x != y) return x - y; a++; b++; }
    int r = lc((u8)*a) - lc((u8)*b);
    return r ? r : seq(a, b) ? 0 : 1;
}
static int sstarts_ci(const char *s, const char *p) { while (*p) { if (lc((u8)*s) != lc((u8)*p)) return 0; s++; p++; } return 1; }
static int is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static int is_digit(int c) { return c >= '0' && c <= '9'; }
static int is_name(int c) { return c == '_' || is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static u32 utf8_width(const char *s) { u32 n = 0; for (; *s; s++) if (((u8)*s & 0xC0) != 0x80) n++; return n; }

/* ------------------------------------------------------------------ arena */
extern u8 __heap_base;
#define PERSIST_CAP (4u << 20)
#define TRANS_CAP   (4u << 20)
static u8 *p_base, *p_ptr, *t_base, *t_ptr;

static void arena_setup(void) {
    if (p_base) return;
    p_base = p_ptr = (u8 *)(((usize)&__heap_base + 15) & ~(usize)15);
    t_base = t_ptr = p_base + PERSIST_CAP;
}
static void *palloc(u32 n) {
    n = (n + 7) & ~7u;
    if (p_ptr + n > p_base + PERSIST_CAP) return NULL;
    void *r = p_ptr; p_ptr += n; return r;
}
static void *talloc(u32 n) {
    n = (n + 7) & ~7u;
    if (t_ptr + n > t_base + TRANS_CAP) return NULL;
    void *r = t_ptr; t_ptr += n; return r;
}
static char *pdup(const char *s, u32 n) {
    char *r = palloc(n + 1);
    if (!r) return NULL;
    memcpy(r, s, n); r[n] = 0; return r;
}
static char *tdup(const char *s, u32 n) {
    char *r = talloc(n + 1);
    if (!r) return NULL;
    memcpy(r, s, n); r[n] = 0; return r;
}

/* ------------------------------------------------------------------ buffer */
typedef struct { char *p; u32 len, cap; } Buf;
static Buf G; /* output akhir (yang tampil di layar) */

static void bput(Buf *b, const char *s, u32 n) {
    if (!n) return;
    if (b->len + n + 1 > b->cap) {
        u32 nc = b->cap ? b->cap * 2 : 512;
        while (nc < b->len + n + 1) nc *= 2;
        char *np = talloc(nc);
        if (!np) return; /* kehabisan memori: potong saja */
        if (b->len) memcpy(np, b->p, b->len);
        b->p = np; b->cap = nc;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}
static void bputs(Buf *b, const char *s) { bput(b, s, slen(s)); }
static void bputc(Buf *b, char c) { bput(b, &c, 1); }
static void bnum(Buf *b, u32 v, int width, char pad) {
    char t[12]; int n = 0;
    do { t[n++] = '0' + v % 10; v /= 10; } while (v);
    for (int i = n; i < width; i++) bputc(b, pad);
    while (n) bputc(b, t[--n]);
}
static void bpad(Buf *b, int n) { while (n-- > 0) bputc(b, ' '); }

/* warna: 34 dir, 36 file, 35 audio, 2 dim, 31 error (JS memetakan ke kelas CSS) */
static void sgr(Buf *b, int tty, int code) {
    if (!tty) return;
    char t[8]; int n = 0;
    t[n++] = 27; t[n++] = '[';
    if (code >= 10) t[n++] = (char)('0' + code / 10);
    t[n++] = (char)('0' + code % 10);
    t[n++] = 'm'; t[n] = 0;
    bput(b, t, (u32)n);
}

/* ------------------------------------------------------------------ filesystem */
typedef struct Node {
    char *name;
    struct Node *parent, *kid, *next;
    u8 dir, prot;
    char *data;
    u32 len, cap;
    u32 mtime; /* detik sejak sesi mulai */
} Node;

static Node *root, *home, *cwd, *oldpwd;
static char host[64] = "LycorisRadiata";
static u32 cols = 60;
static double t0_ms = 0, now_ms = 0;
static int tz_min = 0;
static int last_status = 0;
static int action = 0;
static u32 rng = 2463534242u;

static Node *node_new(const char *name, u32 nl, int dir) {
    Node *n = palloc(sizeof(Node));
    if (!n) return NULL;
    memset(n, 0, sizeof(Node));
    n->name = pdup(name, nl);
    n->dir = (u8)dir;
    n->mtime = (u32)((now_ms - t0_ms) / 1000.0);
    return n;
}
static Node *find_kid(Node *d, const char *name) {
    for (Node *k = d->kid; k; k = k->next) if (seq(k->name, name)) return k;
    return NULL;
}
static void link_kid(Node *d, Node *n) { /* urut alfabet (case-insensitive) */
    Node **pp = &d->kid;
    while (*pp && scmp_ci((*pp)->name, n->name) < 0) pp = &(*pp)->next;
    n->next = *pp; *pp = n; n->parent = d;
}
static void unlink_kid(Node *n) {
    Node **pp = &n->parent->kid;
    while (*pp && *pp != n) pp = &(*pp)->next;
    if (*pp) *pp = n->next;
}
static Node *add_node(Node *d, const char *name, int dir) {
    Node *n = node_new(name, slen(name), dir);
    if (n) link_kid(d, n);
    return n;
}
static int file_write(Node *n, const char *s, u32 len, int append) {
    u32 base = append ? n->len : 0;
    if (!n->data || n->cap < base + len + 1) {
        u32 nc = (base + len + 1) * 2; if (nc < 64) nc = 64;
        char *nd = palloc(nc);
        if (!nd) return -1;
        if (base) memcpy(nd, n->data, base);
        n->data = nd; n->cap = nc;
    }
    memcpy(n->data + base, s, len);
    n->len = base + len; n->data[n->len] = 0;
    n->mtime = (u32)((now_ms - t0_ms) / 1000.0);
    return 0;
}

/* Cari node dari path. NULL bila tidak ada. */
static Node *walk(const char *path, Node *start) {
    Node *cur = (path[0] == '/') ? root : start;
    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *e = p; while (*e && *e != '/') e++;
        u32 l = (u32)(e - p);
        if (l == 1 && p[0] == '.') { /* tetap */ }
        else if (l == 2 && p[0] == '.' && p[1] == '.') { if (cur->parent) cur = cur->parent; }
        else {
            if (!cur->dir) return NULL;
            char tmp[256]; if (l >= sizeof tmp) return NULL;
            memcpy(tmp, p, l); tmp[l] = 0;
            cur = find_kid(cur, tmp);
            if (!cur) return NULL;
        }
        p = e;
    }
    return cur;
}
/* Pisahkan "a/b/c" -> parent node (a/b) + leaf "c". Return NULL bila parent tidak ada. */
static Node *walk_parent(const char *path, const char **leaf) {
    u32 n = slen(path);
    while (n > 1 && path[n - 1] == '/') n--;
    u32 i = n; while (i > 0 && path[i - 1] != '/') i--;
    *leaf = tdup(path + i, n - i);
    if (i == 0) return cwd;
    char *dir = tdup(path, i);
    Node *d = walk(dir, cwd);
    return (d && d->dir) ? d : NULL;
}
static void node_path(Node *n, Buf *b) {
    if (!n->parent) { bputc(b, '/'); return; }
    if (n->parent->parent) node_path(n->parent, b);
    bputc(b, '/'); bputs(b, n->name);
}
static int under(Node *n, Node *anc) { for (; n; n = n->parent) if (n == anc) return 1; return 0; }
static void disp_path(Node *n, Buf *b) {
    if (under(n, home)) {
        bputc(b, '~');
        Buf t = {0}; node_path(n, &t);
        Buf h = {0}; node_path(home, &h);
        if (t.len > h.len) bput(b, t.p + h.len, t.len - h.len);
    } else node_path(n, b);
}
static char *mkpath(Node *n) { Buf b = {0}; node_path(n, &b); return b.p; }

static Node *mkdir_p(const char *path) {
    Node *cur = root; const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *e = p; while (*e && *e != '/') e++;
        char tmp[256]; u32 l = (u32)(e - p); if (l >= sizeof tmp) return NULL;
        memcpy(tmp, p, l); tmp[l] = 0;
        Node *k = find_kid(cur, tmp);
        if (!k) k = add_node(cur, tmp, 1);
        if (!k || !k->dir) return NULL;
        cur = k; p = e;
    }
    return cur;
}

static void fs_init(void) {
    p_ptr = p_base; /* buang filesystem lama bila init ulang */
    root = node_new("", 0, 1);
    Node *h = mkdir_p("/home/mori"); home = h; cwd = h; oldpwd = h;
    Node *etc = mkdir_p("/etc");
    Node *f;
    f = add_node(etc, "hostname", 0); file_write(f, host, slen(host), 0); f->prot = 1;
    f = add_node(etc, "os-release", 0);
    { const char *os = "NAME=\"Lycoris Radiata\"\nVERSION=\"3.14\"\nID=lycoris\nPRETTY_NAME=\"Lycoris Radiata 3.14\"\n"; file_write(f, os, slen(os), 0); }
    f->prot = 1;
    mkdir_p("/tmp");
    (void)f;
}

/* ------------------------------------------------------------------ tokenizer */
enum { T_WORD, T_PIPE, T_OUT, T_APP, T_SEMI, T_AND, T_OR };
typedef struct { char *s; u8 op; u8 glob; } Tok;
#define MAXTOK 160
static Tok toks[MAXTOK];
static int ntok;

static const char *var_value(const char *name, u32 nl, Buf *tmp) {
    if (nl == 1 && name[0] == '?') { bnum(tmp, (u32)last_status, 0, '0'); return tmp->p; }
    if (nl == 4 && !memcmp(name, "HOME", 4)) return "/home/mori";
    if (nl == 4 && !memcmp(name, "USER", 4)) return "mori";
    if (nl == 5 && !memcmp(name, "SHELL", 5)) return "/bin/zsh";
    if (nl == 8 && !memcmp(name, "HOSTNAME", 8)) return host;
    if (nl == 3 && !memcmp(name, "PWD", 3)) return mkpath(cwd);
    if (nl == 6 && !memcmp(name, "OLDPWD", 6)) return mkpath(oldpwd);
    return "";
}

static int glob_match(const char *p, const char *s) {
    while (*p) {
        if (*p == '*') {
            while (*p == '*') p++;
            if (!*p) return 1;
            for (; *s; s++) if (glob_match(p, s)) return 1;
            return glob_match(p, s);
        }
        if (!*s) return 0;
        if (*p != '?' && *p != *s) return 0;
        p++; s++;
    }
    return !*s;
}

static void add_tok(char *s, int op, int glob) {
    if (ntok < MAXTOK) { toks[ntok].s = s; toks[ntok].op = (u8)op; toks[ntok].glob = (u8)glob; ntok++; }
}

static void glob_expand(char *w) {
    u32 n = slen(w), i = n;
    while (i > 0 && w[i - 1] != '/') i--;
    char *dirp = tdup(w, i), *pat = w + i;
    Node *d = i ? walk(dirp, cwd) : cwd;
    int found = 0;
    if (d && d->dir) {
        for (Node *k = d->kid; k; k = k->next) {
            if (k->name[0] == '.' && pat[0] != '.') continue;
            if (glob_match(pat, k->name)) {
                Buf b = {0}; bput(&b, dirp, i); bputs(&b, k->name);
                add_tok(b.p, T_WORD, 0); found++;
            }
        }
    }
    if (!found) add_tok(w, T_WORD, 0);
}

static void tokenize(const char *line, u32 len) {
    ntok = 0;
    u32 i = 0;
    while (i < len) {
        while (i < len && is_space(line[i])) i++;
        if (i >= len) break;
        char c = line[i];
        if (c == '#') break;
        if (c == '|') { if (i + 1 < len && line[i + 1] == '|') { add_tok("||", T_OR, 0); i += 2; } else { add_tok("|", T_PIPE, 0); i++; } continue; }
        if (c == '&' && i + 1 < len && line[i + 1] == '&') { add_tok("&&", T_AND, 0); i += 2; continue; }
        if (c == ';') { add_tok(";", T_SEMI, 0); i++; continue; }
        if (c == '>') { if (i + 1 < len && line[i + 1] == '>') { add_tok(">>", T_APP, 0); i += 2; } else { add_tok(">", T_OUT, 0); i++; } continue; }
        /* kata */
        Buf w = {0}; int hasglob = 0, started = 0;
        while (i < len) {
            c = line[i];
            if (is_space(c) || c == '|' || c == ';' || c == '>' || (c == '&' && i + 1 < len && line[i + 1] == '&')) break;
            if (c == '\\' && i + 1 < len) { bputc(&w, line[i + 1]); i += 2; started = 1; continue; }
            if (c == '\'') {
                i++; started = 1;
                while (i < len && line[i] != '\'') bputc(&w, line[i++]);
                if (i < len) i++;
                continue;
            }
            if (c == '"') {
                i++; started = 1;
                while (i < len && line[i] != '"') {
                    if (line[i] == '\\' && i + 1 < len && (line[i + 1] == '"' || line[i + 1] == '\\' || line[i + 1] == '$')) { bputc(&w, line[i + 1]); i += 2; continue; }
                    if (line[i] == '$' && i + 1 < len && (is_name(line[i + 1]) || line[i + 1] == '?')) {
                        u32 s = ++i; if (line[i] == '?') i++; else while (i < len && is_name(line[i])) i++;
                        Buf t = {0}; bputs(&w, var_value(line + s, i - s, &t)); continue;
                    }
                    bputc(&w, line[i++]);
                }
                if (i < len) i++;
                continue;
            }
            if (c == '$' && i + 1 < len && (is_name(line[i + 1]) || line[i + 1] == '?' || line[i + 1] == '{')) {
                u32 s; int br = 0;
                if (line[i + 1] == '{') { br = 1; i += 2; s = i; while (i < len && line[i] != '}') i++; }
                else { s = ++i; if (line[i] == '?') i++; else while (i < len && is_name(line[i])) i++; }
                u32 e = i; if (br && i < len) i++;
                Buf t = {0}; bputs(&w, var_value(line + s, e - s, &t)); started = 1; continue;
            }
            if (c == '~' && w.len == 0 && !started && (i + 1 >= len || line[i + 1] == '/' || is_space(line[i + 1]))) {
                bputs(&w, "/home/mori"); i++; started = 1; continue;
            }
            if (c == '*' || c == '?') hasglob = 1;
            bputc(&w, c); i++; started = 1;
        }
        if (!w.p) w.p = tdup("", 0);
        if (hasglob) glob_expand(w.p); else add_tok(w.p, T_WORD, 0);
    }
}

/* ------------------------------------------------------------------ perintah */
typedef struct { Buf *in, *out; int tty; } Ctx;
typedef int (*CmdFn)(int, char **, Ctx *);

static void err2(const char *a, const char *b, const char *c, const char *d) {
    bputs(&G, a); if (b) bputs(&G, b); if (c) bputs(&G, c); if (d) bputs(&G, d); bputc(&G, '\n');
}

static int cmd_help(int argc, char **argv, Ctx *c) {
    (void)argc; (void)argv;
    bputs(c->out,
        "Available commands:\n"
        "  whoami        who you are\n"
        "  pwd           current directory\n"
        "  ls [-alh] [d] list directory contents\n"
        "  cd [dir]      change directory (cd -, cd ~, cd ..)\n"
        "  cat <file>    read a file (.md too)\n"
        "  head/tail     first/last lines of a file (-n N)\n"
        "  wc [-lwc]     count lines, words, bytes\n"
        "  grep <pat>    search text (-i -n -c -v)\n"
        "  tree [dir]    directory tree\n"
        "  touch <file>  create a new file\n"
        "  mkdir [-p]    create a directory\n"
        "  rm [-rf]      remove a file\n"
        "  cp / mv       copy or move a file\n"
        "  echo <text>   repeat the text (> and >> work)\n"
        "  history       command history\n"
        "  play          play the track on this page\n"
        "  pause         pause playback\n"
        "  stop          stop playback\n"
        "  vol up|down   change the volume\n"
        "  date, uname, hostname, id, uptime\n"
        "  motto         a quote for today\n"
        "  neofetch      system info\n"
        "  clear         clear the screen (Ctrl+L)\n"
        "  exit          leave the terminal\n"
        "  help          show this help\n"
        "Tab completes, Up/Down browses history, | pipes, * globs.");
    bputc(c->out, '\n');
    return 0;
}
static int cmd_whoami(int a, char **v, Ctx *c) { (void)a; (void)v; bputs(c->out, "Mori\n"); return 0; }
static int cmd_pwd(int a, char **v, Ctx *c) { (void)a; (void)v; node_path(cwd, c->out); bputc(c->out, '\n'); return 0; }
static int cmd_hostname(int a, char **v, Ctx *c) { (void)a; (void)v; bputs(c->out, host); bputc(c->out, '\n'); return 0; }
static int cmd_id(int a, char **v, Ctx *c) { (void)a; (void)v; bputs(c->out, "uid=1000(mori) gid=1000(mori) groups=1000(mori)\n"); return 0; }
static int cmd_uname(int argc, char **argv, Ctx *c) {
    int all = 0, r = 0;
    for (int i = 1; i < argc; i++) { if (seq(argv[i], "-a")) all = 1; else if (seq(argv[i], "-r")) r = 1; }
    if (r) bputs(c->out, "6.19.0-lycoris\n");
    else if (all) { bputs(c->out, "Linux "); bputs(c->out, host); bputs(c->out, " 6.19.0-lycoris #1 SMP PREEMPT_DYNAMIC x86_64 GNU/Linux\n"); }
    else bputs(c->out, "Linux\n");
    return 0;
}
static int cmd_exit(int a, char **v, Ctx *c) { (void)a; (void)v; bputs(c->out, "Leaving already? There is still a story to tell.\n"); return 0; }
static int cmd_sudo(int a, char **v, Ctx *c) { (void)a; (void)v; bputs(c->out, "Mori: sudo is not available here. Just be yourself.\n"); return 1; }
static int cmd_clear(int a, char **v, Ctx *c) { (void)a; (void)v; (void)c; action = 1; return 0; }
static int cmd_editor(int argc, char **argv, Ctx *c) {
    (void)c; err2(argv[0], ": ", argc > 1 ? "cannot run an interactive editor in this terminal; try " : "not available here; try ", "echo text > file"); return 1;
}
static int cmd_neofetch(int a, char **v, Ctx *c) {
    (void)a; (void)v;
    bputs(c->out, "Mori@"); bputs(c->out, host);
    bputs(c->out, "\nOS: a heart that keeps going\nShell: honest\nUptime: 22 hours and still holding on\n");
    return 0;
}
static int cmd_motto(int a, char **v, Ctx *c) {
    static const char *m[] = { "Dubito, ergo cogito, ergo sum.", "Memento mori, memento vivere.", "Labor omnia vincit improbus.",
        "Amor fati.", "Sic itur ad astra.", "Audentes fortuna iuvat." };
    (void)a; (void)v;
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    bputs(c->out, m[rng % 6]); bputc(c->out, '\n');
    return 0;
}
static int cmd_uptime(int a, char **v, Ctx *c) {
    (void)a; (void)v;
    u32 s = (u32)((now_ms - t0_ms) / 1000.0);
    bputs(c->out, "up "); bnum(c->out, s / 60, 0, '0'); bputs(c->out, " min, "); bnum(c->out, s % 60, 0, '0'); bputs(c->out, " s, 1 user\n");
    return 0;
}

static const char *DAYS[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static const char *MONS[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
typedef struct { int y, mo, d, h, mi, s, wd; } Tm;
static Tm to_tm(double ms) {
    long long secs = (long long)(ms / 1000.0) + (long long)tz_min * 60;
    long long days = secs / 86400, rem = secs % 86400;
    if (rem < 0) { rem += 86400; days--; }
    Tm t; t.h = (int)(rem / 3600); t.mi = (int)(rem % 3600 / 60); t.s = (int)(rem % 60);
    t.wd = (int)((days % 7 + 11) % 7); /* 1970-01-01 = Kamis */
    long long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    long long doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    t.d = (int)(doy - (153 * mp + 2) / 5 + 1); t.mo = (int)(mp < 10 ? mp + 3 : mp - 9); t.y = (int)(y + (t.mo <= 2));
    return t;
}
static void put_zone(Buf *b) {
    int m = tz_min < 0 ? -tz_min : tz_min;
    bputc(b, tz_min < 0 ? '-' : '+'); bnum(b, (u32)(m / 60), 2, '0'); bnum(b, (u32)(m % 60), 2, '0');
}
static int cmd_date(int a, char **v, Ctx *c) {
    (void)a; (void)v;
    Tm t = to_tm(now_ms);
    bputs(c->out, DAYS[t.wd]); bputc(c->out, ' '); bputs(c->out, MONS[t.mo - 1]); bputc(c->out, ' ');
    bnum(c->out, (u32)t.d, 2, ' '); bputc(c->out, ' ');
    bnum(c->out, (u32)t.h, 2, '0'); bputc(c->out, ':'); bnum(c->out, (u32)t.mi, 2, '0'); bputc(c->out, ':'); bnum(c->out, (u32)t.s, 2, '0');
    bputc(c->out, ' '); put_zone(c->out); bputc(c->out, ' '); bnum(c->out, (u32)t.y, 4, '0'); bputc(c->out, '\n');
    return 0;
}

static int cmd_echo(int argc, char **argv, Ctx *c) {
    int i = 1, nl = 1;
    if (i < argc && seq(argv[i], "-n")) { nl = 0; i++; }
    for (; i < argc; i++) { bputs(c->out, argv[i]); if (i < argc - 1) bputc(c->out, ' '); }
    if (nl) bputc(c->out, '\n');
    return 0;
}

/* cat / less / more */
static int cmd_cat(int argc, char **argv, Ctx *c) {
    int number = 0, st = 0, n = 0, first = 1;
    for (; first < argc && argv[first][0] == '-' && argv[first][1]; first++) { if (seq(argv[first], "-n")) number = 1; }
    if (first >= argc) {
        if (c->in) { bput(c->out, c->in->p, c->in->len); return 0; }
        err2("cat: missing operand. Usage: cat <file>", 0, 0, 0); return 1;
    }
    for (int i = first; i < argc; i++) {
        Node *f = walk(argv[i], cwd);
        if (!f) { err2("cat: ", argv[i], ": No such file or directory", 0); st = 1; continue; }
        if (f->dir) { err2("cat: ", argv[i], ": Is a directory", 0); st = 1; continue; }
        if (!number) { bput(c->out, f->data, f->len); }
        else {
            u32 s = 0;
            for (u32 j = 0; j <= f->len; j++) {
                if (j == f->len || f->data[j] == '\n') {
                    if (j == f->len && j == s) break;
                    bnum(c->out, (u32)++n, 6, ' '); bputs(c->out, "  "); bput(c->out, f->data + s, j - s); bputc(c->out, '\n'); s = j + 1;
                }
            }
        }
        /* kebiasaan terminal: pastikan prompt berikutnya di baris baru */
        if (f->len && f->data[f->len - 1] != '\n' && i == argc - 1 && c->tty) bputc(c->out, '\n');
    }
    return st;
}

/* ls */
static void ls_color(Buf *b, int tty, Node *n) { sgr(b, tty, n->dir ? 34 : (slen(n->name) > 4 && seq(n->name + slen(n->name) - 4, ".ogg")) ? 35 : 36); }
static void ls_name(Buf *b, int tty, Node *n, int suffix) {
    ls_color(b, tty, n); bputs(b, n->name); if (suffix && n->dir) bputc(b, '/'); sgr(b, tty, 0);
}
static void human(Buf *b, u32 n, int h) {
    if (!h || n < 1024) { bnum(b, n, 0, '0'); return; }
    u32 k = n / 1024; bnum(b, k, 0, '0'); bputc(b, 'K');
}
static void ls_dir(Node *d, int all, int lng, int hum, int one, Ctx *c) {
    Node *list[512]; u32 n = 0;
    for (Node *k = d->kid; k && n < 512; k = k->next) { if (k->name[0] == '.' && !all) continue; list[n++] = k; }
    if (lng) {
        u32 total = 0; for (u32 i = 0; i < n; i++) total += (list[i]->len + 4095) / 4096 * 4;
        bputs(c->out, "total "); bnum(c->out, total, 0, '0'); bputc(c->out, '\n');
        for (u32 i = 0; i < n; i++) {
            Node *k = list[i];
            bputs(c->out, k->dir ? "drwxr-xr-x 2 mori mori " : (k->prot ? "-r--r--r-- 1 mori mori " : "-rw-r--r-- 1 mori mori "));
            Buf sz = {0}; human(&sz, k->dir ? 4096 : k->len, hum); bpad(c->out, 5 - (int)sz.len); bput(c->out, sz.p, sz.len);
            Tm t = to_tm(t0_ms + (double)k->mtime * 1000.0);
            bputc(c->out, ' '); bputs(c->out, MONS[t.mo - 1]); bputc(c->out, ' '); bnum(c->out, (u32)t.d, 2, ' ');
            bputc(c->out, ' '); bnum(c->out, (u32)t.h, 2, '0'); bputc(c->out, ':'); bnum(c->out, (u32)t.mi, 2, '0'); bputc(c->out, ' ');
            ls_name(c->out, c->tty, k, 0); bputc(c->out, '\n');
        }
        return;
    }
    if (!n) return;
    u32 maxw = 0, total = 0;
    for (u32 i = 0; i < n; i++) { u32 w = utf8_width(list[i]->name); if (w > maxw) maxw = w; total += w + 2; }
    if (one || !c->tty) { for (u32 i = 0; i < n; i++) { ls_name(c->out, c->tty, list[i], 0); bputc(c->out, '\n'); } return; }
    if (total <= cols + 2) { /* muat satu baris */
        for (u32 i = 0; i < n; i++) { if (i) bputs(c->out, "  "); ls_name(c->out, 1, list[i], 0); }
        bputc(c->out, '\n'); return;
    }
    u32 colw = maxw + 2, ncol = cols / colw; if (!ncol) ncol = 1;
    u32 nrow = (n + ncol - 1) / ncol;
    for (u32 r = 0; r < nrow; r++) {
        for (u32 q = 0; q < ncol; q++) {
            u32 idx = q * nrow + r; if (idx >= n) break;
            ls_name(c->out, 1, list[idx], 0);
            if ((q + 1) * nrow + r < n) bpad(c->out, (int)(colw - utf8_width(list[idx]->name)));
        }
        bputc(c->out, '\n');
    }
}
static int cmd_ls(int argc, char **argv, Ctx *c) {
    int all = 0, lng = 0, hum = 0, one = 0, st = 0, files = 0, dirs = 0;
    char *targets[64]; int nt = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1]) {
            for (char *p = argv[i] + 1; *p; p++) {
                if (*p == 'a' || *p == 'A') all = 1; else if (*p == 'l') lng = 1; else if (*p == 'h') hum = 1; else if (*p == '1') one = 1;
                else { err2("ls: invalid option -- '", p, "'", 0); return 2; }
            }
        } else if (nt < 64) targets[nt++] = argv[i];
    }
    if (!nt) { targets[nt++] = "."; }
    /* file dulu, lalu direktori (seperti ls asli) */
    for (int i = 0; i < nt; i++) {
        Node *n = walk(targets[i], cwd);
        if (!n) { err2("ls: cannot access '", targets[i], "': No such file or directory", 0); st = 2; continue; }
        if (!n->dir) { ls_name(c->out, c->tty, n, 0); bputc(c->out, '\n'); files++; }
    }
    for (int i = 0; i < nt; i++) {
        Node *n = walk(targets[i], cwd);
        if (!n || !n->dir) continue;
        if (nt > 1) { if (files || dirs) bputc(c->out, '\n'); bputs(c->out, targets[i]); bputs(c->out, ":\n"); }
        ls_dir(n, all, lng, hum, one, c); dirs++;
    }
    return st;
}

static int cmd_cd(int argc, char **argv, Ctx *c) {
    (void)c;
    Node *dest;
    if (argc < 2) dest = home;
    else if (seq(argv[1], "-")) { dest = oldpwd; Buf b = {0}; disp_path(dest, &b); bputs(&G, b.p); bputc(&G, '\n'); }
    else {
        dest = walk(argv[1], cwd);
        if (!dest) { err2("cd: no such file or directory: ", argv[1], 0, 0); return 1; }
        if (!dest->dir) { err2("cd: not a directory: ", argv[1], 0, 0); return 1; }
    }
    oldpwd = cwd; cwd = dest;
    return 0;
}

static int cmd_touch(int argc, char **argv, Ctx *c) {
    (void)c;
    if (argc < 2) { err2("touch: missing file operand", 0, 0, 0); return 1; }
    int st = 0;
    for (int i = 1; i < argc; i++) {
        const char *leaf; Node *d = walk_parent(argv[i], &leaf);
        if (!d) { err2("touch: cannot touch '", argv[i], "': No such file or directory", 0); st = 1; continue; }
        if (!leaf[0]) continue;
        Node *f = find_kid(d, leaf);
        if (f) f->mtime = (u32)((now_ms - t0_ms) / 1000.0);
        else if (!add_node(d, leaf, 0)) { err2("touch: out of memory", 0, 0, 0); st = 1; }
    }
    return st;
}
static int cmd_mkdir(int argc, char **argv, Ctx *c) {
    (void)c;
    int p = 0, st = 0, any = 0;
    for (int i = 1; i < argc; i++) {
        if (seq(argv[i], "-p")) { p = 1; continue; }
        any = 1;
        if (p) { char *abs = argv[i][0] == '/' ? argv[i] : NULL; Buf b = {0}; if (!abs) { node_path(cwd, &b); if (b.len > 1) bputc(&b, '/'); bputs(&b, argv[i]); abs = b.p; } mkdir_p(abs); continue; }
        const char *leaf; Node *d = walk_parent(argv[i], &leaf);
        if (!d) { err2("mkdir: cannot create directory '", argv[i], "': No such file or directory", 0); st = 1; continue; }
        if (find_kid(d, leaf)) { err2("mkdir: cannot create directory '", argv[i], "': File exists", 0); st = 1; continue; }
        add_node(d, leaf, 1);
    }
    if (!any) { err2("mkdir: missing operand", 0, 0, 0); return 1; }
    return st;
}
static int cmd_rm(int argc, char **argv, Ctx *c) {
    (void)c;
    int rec = 0, force = 0, st = 0, any = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1]) { for (char *p = argv[i] + 1; *p; p++) { if (*p == 'r' || *p == 'R') rec = 1; if (*p == 'f') force = 1; } continue; }
        any = 1;
        Node *n = walk(argv[i], cwd);
        if (!n || !n->parent) { if (!force) { err2("rm: cannot remove '", argv[i], "': No such file or directory", 0); st = 1; } continue; }
        if (n->prot || (n->dir && under(cwd, n)) || n == home) {
            err2("rm: cannot remove '", argv[i], "': Permission denied", 0);
            bputs(&G, "   "); bputs(&G, argv[i]); bputs(&G, " is a protected file. Sorry.\n"); st = 1; continue;
        }
        if (n->dir && !rec) { err2("rm: cannot remove '", argv[i], "': Is a directory", 0); st = 1; continue; }
        unlink_kid(n);
    }
    if (!any && !force) { err2("rm: missing operand", 0, 0, 0); return 1; }
    return st;
}
static int copy_move(int argc, char **argv, int move) {
    if (argc != 3) { err2(move ? "mv" : "cp", ": usage: ", move ? "mv <src> <dst>" : "cp <src> <dst>", 0); return 1; }
    Node *s = walk(argv[1], cwd);
    if (!s) { err2(argv[0], ": cannot stat '", argv[1], "': No such file or directory"); return 1; }
    if (s->dir) { err2(argv[0], ": '", argv[1], "' is a directory (not supported)"); return 1; }
    if (move && s->prot) { err2("mv: cannot move '", argv[1], "': Permission denied", 0); return 1; }
    Node *d = walk(argv[2], cwd); const char *leaf = NULL; Node *dir;
    if (d && d->dir) { dir = d; leaf = s->name; }
    else { dir = walk_parent(argv[2], &leaf); if (!dir) { err2(argv[0], ": cannot create '", argv[2], "': No such file or directory"); return 1; } }
    Node *t = find_kid(dir, leaf);
    if (t && t->dir) { err2(argv[0], ": cannot overwrite directory '", argv[2], "'"); return 1; }
    if (t && t->prot) { err2(argv[0], ": cannot create '", argv[2], "': Permission denied"); return 1; }
    if (!t) t = add_node(dir, leaf, 0);
    if (!t || file_write(t, s->data ? s->data : "", s->len, 0)) { err2(argv[0], ": out of memory", 0, 0); return 1; }
    if (move && t != s) unlink_kid(s);
    return 0;
}
static int cmd_cp(int a, char **v, Ctx *c) { (void)c; return copy_move(a, v, 0); }
static int cmd_mv(int a, char **v, Ctx *c) { (void)c; return copy_move(a, v, 1); }

/* head / tail / wc / grep: baca dari file atau stdin */
typedef struct { const char *p; u32 len; } Src;
static int get_src(const char *cmd, const char *arg, Ctx *c, Src *s) {
    if (!arg) { if (c->in) { s->p = c->in->p ? c->in->p : ""; s->len = c->in->len; return 0; } s->p = ""; s->len = 0; return 0; }
    Node *f = walk(arg, cwd);
    if (!f) { err2(cmd, ": ", arg, ": No such file or directory"); return 1; }
    if (f->dir) { err2(cmd, ": ", arg, ": Is a directory"); return 1; }
    s->p = f->data ? f->data : ""; s->len = f->len; return 0;
}
static int parse_num(const char *s) { int n = 0; while (is_digit(*s)) n = n * 10 + (*s++ - '0'); return n; }
static int cmd_head_tail(int argc, char **argv, Ctx *c, int tail) {
    int n = 10, st = 0, i = 1; const char *files[32]; int nf = 0;
    for (; i < argc; i++) {
        if (seq(argv[i], "-n") && i + 1 < argc) n = parse_num(argv[++i]);
        else if (argv[i][0] == '-' && is_digit(argv[i][1])) n = parse_num(argv[i] + 1);
        else if (nf < 32) files[nf++] = argv[i];
    }
    if (!nf) files[nf++] = NULL;
    for (int k = 0; k < nf; k++) {
        Src s; if (get_src(argv[0], files[k], c, &s)) { st = 1; continue; }
        if (nf > 1) { if (k) bputc(c->out, '\n'); bputs(c->out, "==> "); bputs(c->out, files[k]); bputs(c->out, " <==\n"); }
        u32 lines = 0; for (u32 j = 0; j < s.len; j++) if (s.p[j] == '\n') lines++;
        if (s.len && s.p[s.len - 1] != '\n') lines++;
        u32 skip = tail ? (lines > (u32)n ? lines - (u32)n : 0) : 0, take = tail ? lines - skip : ((u32)n < lines ? (u32)n : lines);
        u32 ln = 0, start = 0;
        for (u32 j = 0; j <= s.len && take; j++) {
            if (j == s.len || s.p[j] == '\n') {
                if (j == s.len && j == start) break;
                if (ln >= skip && take) { bput(c->out, s.p + start, j - start); bputc(c->out, '\n'); take--; }
                ln++; start = j + 1;
            }
        }
    }
    return st;
}
static int cmd_head(int a, char **v, Ctx *c) { return cmd_head_tail(a, v, c, 0); }
static int cmd_tail(int a, char **v, Ctx *c) { return cmd_head_tail(a, v, c, 1); }
static int cmd_wc(int argc, char **argv, Ctx *c) {
    int fl = 0, fw = 0, fc = 0, st = 0; const char *files[32]; int nf = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1]) { for (char *p = argv[i] + 1; *p; p++) { if (*p == 'l') fl = 1; else if (*p == 'w') fw = 1; else if (*p == 'c' || *p == 'm') fc = 1; } }
        else if (nf < 32) files[nf++] = argv[i];
    }
    if (!fl && !fw && !fc) fl = fw = fc = 1;
    if (!nf) files[nf++] = NULL;
    for (int k = 0; k < nf; k++) {
        Src s; if (get_src("wc", files[k], c, &s)) { st = 1; continue; }
        u32 l = 0, w = 0; int in = 0;
        for (u32 j = 0; j < s.len; j++) { if (s.p[j] == '\n') l++; if (is_space(s.p[j])) in = 0; else if (!in) { in = 1; w++; } }
        if (fl) { bnum(c->out, l, 0, '0'); bputc(c->out, ' '); }
        if (fw) { bnum(c->out, w, 0, '0'); bputc(c->out, ' '); }
        if (fc) { bnum(c->out, s.len, 0, '0'); bputc(c->out, ' '); }
        if (files[k]) bputs(c->out, files[k]); else if (c->out->len) c->out->len--, c->out->p[c->out->len] = 0;
        bputc(c->out, '\n');
    }
    return st;
}
static int has_sub(const char *h, u32 hl, const char *n, u32 nl, int ci) {
    if (!nl) return 1;
    for (u32 i = 0; i + nl <= hl; i++) {
        u32 j = 0; while (j < nl && (ci ? lc((u8)h[i + j]) == lc((u8)n[j]) : h[i + j] == n[j])) j++;
        if (j == nl) return 1;
    }
    return 0;
}
static int cmd_grep(int argc, char **argv, Ctx *c) {
    int ci = 0, num = 0, cnt = 0, inv = 0, i = 1; const char *pat = NULL; const char *files[32]; int nf = 0;
    for (; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1]) { for (char *p = argv[i] + 1; *p; p++) { if (*p == 'i') ci = 1; else if (*p == 'n') num = 1; else if (*p == 'c') cnt = 1; else if (*p == 'v') inv = 1; } }
        else if (!pat) pat = argv[i]; else if (nf < 32) files[nf++] = argv[i];
    }
    if (!pat) { err2("grep: missing pattern. Usage: grep [-inc] <text> [file...]", 0, 0, 0); return 2; }
    if (!nf) files[nf++] = NULL;
    u32 pl = slen(pat); int found = 0, st = 0;
    for (int k = 0; k < nf; k++) {
        Src s; if (get_src("grep", files[k], c, &s)) { st = 2; continue; }
        u32 start = 0, ln = 0, hits = 0;
        for (u32 j = 0; j <= s.len; j++) {
            if (j == s.len || s.p[j] == '\n') {
                if (j == s.len && j == start) break;
                ln++;
                int m = has_sub(s.p + start, j - start, pat, pl, ci); if (inv) m = !m;
                if (m) {
                    hits++; found = 1;
                    if (!cnt) {
                        if (nf > 1) { bputs(c->out, files[k]); bputc(c->out, ':'); }
                        if (num) { bnum(c->out, ln, 0, '0'); bputc(c->out, ':'); }
                        bput(c->out, s.p + start, j - start); bputc(c->out, '\n');
                    }
                }
                start = j + 1;
            }
        }
        if (cnt) { if (nf > 1) { bputs(c->out, files[k]); bputc(c->out, ':'); } bnum(c->out, hits, 0, '0'); bputc(c->out, '\n'); }
    }
    return st ? st : (found ? 0 : 1);
}
static void tree_rec(Node *d, Buf *prefix, Ctx *c, u32 *nd, u32 *nf, int depth) {
    for (Node *k = d->kid; k; k = k->next) {
        int last = !k->next;
        bputs(c->out, prefix->p ? prefix->p : ""); bputs(c->out, last ? "`-- " : "|-- ");
        ls_name(c->out, c->tty, k, 0); bputc(c->out, '\n');
        if (k->dir) {
            (*nd)++;
            if (depth < 8) {
                Buf np = {0}; if (prefix->p) bputs(&np, prefix->p); bputs(&np, last ? "    " : "|   ");
                tree_rec(k, &np, c, nd, nf, depth + 1);
            }
        } else (*nf)++;
    }
}
static int cmd_tree(int argc, char **argv, Ctx *c) {
    Node *d = argc > 1 ? walk(argv[1], cwd) : cwd;
    if (!d) { err2(argv[1], " [error opening dir]", 0, 0); return 2; }
    if (!d->dir) { bputs(c->out, argv[1]); bputc(c->out, '\n'); return 0; }
    u32 nd = 0, nf = 0; Buf pre = {0};
    bputs(c->out, argc > 1 ? argv[1] : "."); bputc(c->out, '\n');
    tree_rec(d, &pre, c, &nd, &nf, 0);
    bputc(c->out, '\n'); bnum(c->out, nd, 0, '0'); bputs(c->out, nd == 1 ? " directory, " : " directories, "); bnum(c->out, nf, 0, '0'); bputs(c->out, nf == 1 ? " file\n" : " files\n");
    return 0;
}

/* Perintah yang dijalankan sisi JS (butuh DOM / audio / riwayat); dikenali di sini
 * hanya untuk daftar autocomplete. */
static const char *JS_CMDS[] = { "play", "pause", "stop", "vol", "history", NULL };

typedef struct { const char *name; CmdFn fn; } Cmd;
static const Cmd CMDS[] = {
    { "help", cmd_help }, { "whoami", cmd_whoami }, { "pwd", cmd_pwd }, { "ls", cmd_ls }, { "ll", cmd_ls }, { "cd", cmd_cd },
    { "cat", cmd_cat }, { "less", cmd_cat }, { "more", cmd_cat }, { "head", cmd_head }, { "tail", cmd_tail }, { "wc", cmd_wc },
    { "grep", cmd_grep }, { "tree", cmd_tree }, { "touch", cmd_touch }, { "mkdir", cmd_mkdir }, { "rm", cmd_rm }, { "cp", cmd_cp },
    { "mv", cmd_mv }, { "echo", cmd_echo }, { "date", cmd_date }, { "uname", cmd_uname }, { "hostname", cmd_hostname }, { "id", cmd_id },
    { "uptime", cmd_uptime }, { "motto", cmd_motto }, { "neofetch", cmd_neofetch }, { "clear", cmd_clear }, { "exit", cmd_exit },
    { "logout", cmd_exit }, { "sudo", cmd_sudo }, { "nano", cmd_editor }, { "vim", cmd_editor }, { "vi", cmd_editor },
    { NULL, NULL }
};

/* ------------------------------------------------------------------ eksekusi */
typedef struct { char *argv[40]; int argc; int redir; char *rfile; } Stage;

static int run_stage(Stage *st, Buf *in, Buf *out, int tty) {
    if (!st->argc) return 0;
    char *name = st->argv[0];
    if (seq(name, "ll")) { /* alias: ll = ls -l */
        if (st->argc < 39) { for (int i = st->argc; i > 1; i--) st->argv[i] = st->argv[i - 1]; st->argv[1] = "-l"; st->argc++; st->argv[st->argc] = NULL; }
    }
    for (const Cmd *c = CMDS; c->name; c++) {
        if (seq(c->name, name)) { Ctx ctx = { in, out, tty }; return c->fn(st->argc, st->argv, &ctx); }
    }
    for (const char **j = JS_CMDS; *j; j++) if (seq(*j, name)) { err2(name, ": only available as a standalone command here", 0, 0); return 1; }
    bputs(&G, "zsh: command not found: "); bputs(&G, name); bputc(&G, '\n');
    return 127;
}

static int run_pipeline(int s, int e) { /* tokens [s,e) tanpa ; && || */
    Stage stages[8]; int ns = 0;
    memset(stages, 0, sizeof stages);
    for (int i = s; i < e; i++) {
        Tok *t = &toks[i];
        if (t->op == T_WORD) { Stage *st = &stages[ns]; if (st->argc < 39) { st->argv[st->argc++] = t->s; st->argv[st->argc] = NULL; } }
        else if (t->op == T_PIPE) { if (ns < 7) ns++; else { err2("zsh: too many pipes", 0, 0, 0); return 1; } }
        else if (t->op == T_OUT || t->op == T_APP) {
            if (i + 1 >= e || toks[i + 1].op != T_WORD) { err2("zsh: parse error near `>'", 0, 0, 0); return 1; }
            stages[ns].redir = t->op == T_APP ? 2 : 1; stages[ns].rfile = toks[++i].s;
        }
    }
    ns++;
    Buf *prev = NULL; int status = 0;
    for (int k = 0; k < ns; k++) {
        if (!stages[k].argc) { if (ns > 1) { err2("zsh: parse error near `|'", 0, 0, 0); return 1; } return 0; }
        int lastst = (k == ns - 1);
        Buf *pipe_out = NULL; Buf tmp = {0};
        if (!lastst) { pipe_out = talloc(sizeof(Buf)); memset(pipe_out, 0, sizeof(Buf)); }
        Buf *out = !lastst ? pipe_out : (stages[k].redir ? &tmp : &G);
        status = run_stage(&stages[k], prev, out, lastst && !stages[k].redir);
        if (lastst && stages[k].redir) {
            const char *leaf; Node *d = walk_parent(stages[k].rfile, &leaf);
            Node *f = d ? find_kid(d, leaf) : NULL;
            if (!d || !leaf[0]) { err2("zsh: no such file or directory: ", stages[k].rfile, 0, 0); status = 1; }
            else if (f && f->dir) { err2("zsh: is a directory: ", stages[k].rfile, 0, 0); status = 1; }
            else if (f && f->prot) { err2("zsh: permission denied: ", stages[k].rfile, 0, 0); status = 1; }
            else {
                if (!f) f = add_node(d, leaf, 0);
                if (!f || file_write(f, tmp.p ? tmp.p : "", tmp.len, stages[k].redir == 2)) { err2("zsh: out of memory", 0, 0, 0); status = 1; }
            }
        }
        prev = pipe_out;
    }
    return status;
}

EXPORT("term_begin") void term_begin(void) {
    arena_setup();
    t_ptr = t_base; G.p = NULL; G.len = G.cap = 0; action = 0;
}
EXPORT("term_alloc") void *term_alloc(u32 n) { arena_setup(); return talloc(n); }
EXPORT("term_init") void term_init(void) { arena_setup(); term_begin(); fs_init(); last_status = 0; }
EXPORT("term_set_host") void term_set_host(const char *p, u32 n) {
    if (n > 63) n = 63; memcpy(host, p, n); host[n] = 0;
    Node *etc = root ? find_kid(root, "etc") : NULL; Node *f = etc ? find_kid(etc, "hostname") : NULL;
    if (f) { f->prot = 0; file_write(f, host, n, 0); f->prot = 1; }
}
EXPORT("term_set_env") void term_set_env(u32 c, double ms, i32 tzmin) {
    if (c >= 20 && c <= 300) cols = c;
    if (t0_ms == 0) { t0_ms = ms; rng ^= (u32)ms; if (!rng) rng = 1; }
    now_ms = ms; tz_min = tzmin;
}
EXPORT("term_put") i32 term_put(const char *pp, u32 pl, const char *dp, u32 dl, u32 flags) {
    arena_setup();
    char *path = tdup(pp, pl);
    const char *leaf; Node *d = NULL;
    /* path absolut; buat direktori induk bila perlu */
    u32 i = pl; while (i > 0 && path[i - 1] != '/') i--;
    leaf = path + i;
    if (i > 0) { char *dir = tdup(path, i); d = mkdir_p(dir); } else d = cwd;
    if (!d || !leaf[0]) return -1;
    Node *f = find_kid(d, leaf);
    if (f && f->dir) return -2;
    if (!f) f = add_node(d, leaf, 0);
    if (!f) return -3;
    f->prot = 0;
    if (file_write(f, dp, dl, 0)) return -4;
    f->prot = (flags & 1) ? 1 : 0;
    return 0;
}
EXPORT("term_exec") i32 term_exec(const char *line, u32 len) {
    tokenize(line, len);
    int s = 0, status = 0, skip = 0;
    for (int i = 0; i <= ntok; i++) {
        if (i == ntok || toks[i].op == T_SEMI || toks[i].op == T_AND || toks[i].op == T_OR) {
            if (!skip && i > s) { status = run_pipeline(s, i); last_status = status; }
            if (i < ntok) {
                if (toks[i].op == T_AND) skip = (status != 0);
                else if (toks[i].op == T_OR) skip = (status == 0);
                else skip = 0;
            }
            s = i + 1;
        }
    }
    return last_status;
}
EXPORT("term_out_ptr") const char *term_out_ptr(void) { return G.p ? G.p : ""; }
EXPORT("term_out_len") u32 term_out_len(void) { return G.len; }
EXPORT("term_action") i32 term_action(void) { return action; }
EXPORT("term_cwd") const char *term_cwd(void) { Buf b = {0}; disp_path(cwd, &b); return b.p; }

/*
 * Autocomplete. Input = teks baris sampai posisi kursor.
 * Output (term_out): baris 1 = kata yang sudah dilengkapi (menggantikan kata terakhir),
 * baris berikutnya = daftar kandidat (hanya bila lebih dari satu). Return = jumlah kandidat.
 */
static int is_cmd_pos(const char *line, u32 ws) {
    u32 i = ws;
    while (i > 0 && is_space(line[i - 1])) i--;
    return i == 0 || line[i - 1] == '|' || line[i - 1] == ';' || line[i - 1] == '&';
}
EXPORT("term_complete") i32 term_complete(const char *line, u32 len) {
    u32 ws = len;
    while (ws > 0 && !(is_space(line[ws - 1]) && (ws < 2 || line[ws - 2] != '\\')) && line[ws - 1] != '|' && line[ws - 1] != ';') ws--;
    /* kata mentah -> unescape "\ " */
    Buf word = {0};
    for (u32 i = ws; i < len; i++) { if (line[i] == '\\' && i + 1 < len) i++; bputc(&word, line[i]); }
    const char *w = word.p ? word.p : "";
    u32 wl = word.len;
    const char *cands[256]; u32 nc = 0; int isdir[256];
    char *dirpart = ""; const char *base = w;
    if (is_cmd_pos(line, ws) && !has_sub(w, wl, "/", 1, 0)) {
        for (const Cmd *c = CMDS; c->name && nc < 256; c++) if (sstarts(c->name, w)) { cands[nc] = c->name; isdir[nc++] = 0; }
        for (const char **j = JS_CMDS; *j && nc < 256; j++) if (sstarts(*j, w)) { cands[nc] = *j; isdir[nc++] = 0; }
    } else {
        u32 i = wl; while (i > 0 && w[i - 1] != '/') i--;
        dirpart = tdup(w, i); base = w + i;
        Node *d = i ? walk(dirpart, cwd) : cwd;
        for (int pass = 0; pass < 2 && d && d->dir && !nc; pass++) { /* pass 1 = abaikan huruf besar/kecil */
            for (Node *k = d->kid; k && nc < 256; k = k->next) {
                if (k->name[0] == '.' && base[0] != '.') continue;
                if (pass ? sstarts_ci(k->name, base) : sstarts(k->name, base)) { cands[nc] = k->name; isdir[nc++] = k->dir; }
            }
        }
    }
    if (!nc) { bputs(&G, w); bputc(&G, '\n'); return 0; }
    /* awalan bersama */
    u32 common = slen(cands[0]);
    for (u32 i = 1; i < nc; i++) { u32 j = 0; while (j < common && cands[i][j] == cands[0][j]) j++; common = j; }
    Buf res = {0}; bputs(&res, dirpart);
    bput(&res, cands[0], common);
    if (nc == 1) bputc(&res, isdir[0] ? '/' : ' ');
    /* escape spasi */
    for (u32 i = 0; i < res.len; i++) { if (res.p[i] == ' ' && i + 1 < res.len) bputc(&G, '\\'); bputc(&G, res.p[i]); }
    bputc(&G, '\n');
    if (nc > 1) for (u32 i = 0; i < nc; i++) { bputs(&G, cands[i]); if (isdir[i]) bputc(&G, '/'); bputc(&G, '\n'); }
    return (i32)nc;
}
