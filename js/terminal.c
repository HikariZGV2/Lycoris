/*
 * Lycoris Terminal - C implementation compiled to WebAssembly via Emscripten
 * Compile: emcc terminal.c -o static/js/terminal.js -s WASM=1 -s EXPORTED_RUNTIME_METHODS='["ccall","cwrap"]' -s EXPORTED_FUNCTIONS='["_process_command","_init_terminal","_get_output"]'
 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <emscripten.h>

// Virtual filesystem node
typedef struct Node {
    char *name;
    int is_dir;
    char *content;
    struct Node *children[64];
    int child_count;
} Node;

static Node *root = NULL;
static char cwd[256] = "/";
static char output[8192] = "";
static int output_len = 0;

static Node *create_node(const char *name, int is_dir) {
    Node *n = (Node *)malloc(sizeof(Node));
    n->name = strdup(name);
    n->is_dir = is_dir;
    n->content = is_dir ? NULL : strdup("");
    n->child_count = 0;
    for (int i = 0; i < 64; i++) n->children[i] = NULL;
    return n;
}

static Node *get_node(const char *path) {
    char p[256];
    strcpy(p, path);
    if (p[0] != '/') {
        // relative path
        char tmp[256];
        sprintf(tmp, "%s/%s", cwd, p);
        strcpy(p, tmp);
    }
    
    char *parts[64];
    int nparts = 0;
    char *tok = strtok(p, "/");
    while (tok) {
        parts[nparts++] = tok;
        tok = strtok(NULL, "/");
    }
    
    Node *cur = root;
    for (int i = 0; i < nparts; i++) {
        if (!cur || !cur->is_dir) return NULL;
        int found = 0;
        for (int j = 0; j < cur->child_count; j++) {
            if (strcmp(cur->children[j]->name, parts[i]) == 0) {
                cur = cur->children[j];
                found = 1;
                break;
            }
        }
        if (!found) return NULL;
    }
    return cur;
}

static void normalize_path(char *out, const char *in) {
    // Simple normalize
    if (in[0] == '~') {
        sprintf(out, "/%s", in + 1);
    } else if (in[0] == '/') {
        strcpy(out, in);
    } else {
        sprintf(out, "%s/%s", cwd, in);
    }
}

EMSCRIPTEN_KEEPALIVE
void init_terminal() {
    root = create_node("/", 1);
    
    Node *blog = create_node("blog.md", 0);
    blog->content = strdup("Welcome to Myosotis blog.\n");
    root->children[root->child_count++] = blog;
    
    Node *musik = create_node("musik", 1);
    root->children[root->child_count++] = musik;
    
    Node *relaksasi = create_node("relaksasi.ogg", 0);
    relaksasi->content = strdup("[Audio: relaksasi.ogg]");
    musik->children[musik->child_count++] = relaksasi;
    
    Node *sistem = create_node("sistem", 1);
    root->children[root->child_count++] = sistem;
    
    Node *info = create_node("info.txt", 0);
    info->content = strdup("OS: Lycoris Radiata 3.14\nShell: honest\nUser: Mori\n");
    sistem->children[sistem->child_count++] = info;
    
    Node *status = create_node("status.log", 0);
    status->content = strdup("All systems operational.\n");
    sistem->children[sistem->child_count++] = status;
    
    output_len = 0;
    output[0] = '\0';
}

static void out(const char *text) {
    int len = strlen(text);
    if (output_len + len < 8192) {
        strcpy(output + output_len, text);
        output_len += len;
    }
}

static void outln(const char *text) {
    char buf[2048];
    sprintf(buf, "%s\n", text);
    out(buf);
}

EMSCRIPTEN_KEEPALIVE
const char *process_command(const char *cmd) {
    output_len = 0;
    output[0] = '\0';
    
    // Parse command
    char cmd_copy[512];
    strcpy(cmd_copy, cmd);
    
    char *args[32];
    int argc = 0;
    char *tok = strtok(cmd_copy, " \t");
    while (tok && argc < 31) {
        args[argc++] = tok;
        tok = strtok(NULL, " \t");
    }
    
    if (argc == 0) return output;
    
    if (strcmp(args[0], "whoami") == 0) {
        outln("Mori");
    } else if (strcmp(args[0], "pwd") == 0) {
        outln(cwd);
    } else if (strcmp(args[0], "ls") == 0) {
        char target[256];
        if (argc > 1) normalize_path(target, args[1]);
        else strcpy(target, cwd);
        
        Node *node = get_node(target);
        if (!node) {
            outln("ls: cannot access: No such file or directory");
        } else if (!node->is_dir) {
            out(node->name);
            out("\n");
        } else {
            if (node->child_count == 0) {
                out("\n");
            } else {
                for (int i = 0; i < node->child_count; i++) {
                    if (node->children[i]->is_dir) {
                        char buf[256];
                        sprintf(buf, "<span class=\"t-dir\">%s</span>   ", node->children[i]->name);
                        out(buf);
                    } else {
                        char buf[256];
                        sprintf(buf, "<span class=\"t-file\">%s</span>   ", node->children[i]->name);
                        out(buf);
                    }
                }
                out("\n");
            }
        }
    } else if (strcmp(args[0], "cd") == 0) {
        if (argc < 2) {
            strcpy(cwd, "/");
        } else {
            char t[256];
            normalize_path(t, args[1]);
            Node *node = get_node(t);
            if (node && node->is_dir) {
                strcpy(cwd, t);
            } else {
                outln("cd: No such directory");
            }
        }
    } else if (strcmp(args[0], "cat") == 0) {
        if (argc < 2) {
            outln("cat: missing operand");
        } else {
            char t[256];
            normalize_path(t, args[1]);
            Node *node = get_node(t);
            if (!node) {
                outln("cat: No such file");
            } else if (node->is_dir) {
                outln("cat: Is a directory");
            } else {
                out(node->content);
                if (node->content[strlen(node->content)-1] != '\n') out("\n");
            }
        }
    } else if (strcmp(args[0], "echo") == 0) {
        for (int i = 1; i < argc; i++) {
            out(args[i]);
            if (i < argc - 1) out(" ");
        }
        out("\n");
    } else if (strcmp(args[0], "date") == 0) {
        outln("Sat Nov 28 23:30:00 UTC 2026");
    } else if (strcmp(args[0], "motto") == 0) {
        const char *mottos[] = {
            "Dubito, ergo cogito, ergo sum.",
            "Memento mori, memento vivere.",
            "Labor omnia vincit improbus.",
            "Amor fati.",
            "Sic itur ad astra.",
            "Audentes fortuna iuvat."
        };
        outln(mottos[rand() % 6]);
    } else if (strcmp(args[0], "clear") == 0) {
        output_len = 0;
        output[0] = '\0';
    } else if (strcmp(args[0], "neofetch") == 0) {
        outln("Mori@LycorisRadiata");
        outln("OS: a heart that keeps going");
        outln("Shell: honest");
        outln("Uptime: 22 hours and still holding on");
    } else if (strcmp(args[0], "help") == 0) {
        outln("Available commands:");
        outln("  whoami        who you are");
        outln("  pwd           current directory");
        outln("  ls [dir]      list directory contents");
        outln("  cd <dir>      change directory");
        outln("  cat <file>    read a file");
        outln("  touch <file>  create a new file");
        outln("  rm <file>     remove a file");
        outln("  echo <text>   repeat the text");
        outln("  play          play music");
        outln("  pause         pause playback");
        outln("  stop          stop playback");
        outln("  vol up|down   change volume");
        outln("  date          current date");
        outln("  motto         a quote");
        outln("  clear         clear screen");
        outln("  exit          leave terminal");
        outln("  sudo          not available");
        outln("  neofetch      system info");
        outln("  help          show this help");
    } else {
        out("zsh: command not found: ");
        out(args[0]);
        out("\n");
    }
    
    return output;
}

EMSCRIPTEN_KEEPALIVE
const char *get_output() {
    return output;
}
