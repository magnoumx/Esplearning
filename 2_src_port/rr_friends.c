/* rr_friends.c - friend whitelist storage. See rr_friends.h. */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "rr_friends.h"
#include "rr_paths.h"

static unsigned g_hash[RR_FRIENDS_MAX];
static int      g_count;
static int      g_loaded;

static unsigned hash_name(const char* name) {
    unsigned h = 2166136261u;
    if (!name) return 0;
    for (const char* p = name; *p; ++p) {
        unsigned c = (unsigned char)tolower((unsigned char)*p);
        if (c == ' ') continue;               /* "John Doe" == "JohnDoe" */
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

static void path_of(char* out, size_t n) {
    rr_data_path("friends.txt", out, n);
}

void rr_friends_load(void) {
    char path[512];
    g_count = 0;
    g_loaded = 1;
    path_of(path, sizeof path);
    FILE* f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (g_count < RR_FRIENDS_MAX && fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n-1] == '\n' || line[n-1] == '\r' || line[n-1] == ' ')) line[--n] = 0;
        if (!line[0] || line[0] == '#') continue;
        unsigned h = hash_name(line);
        if (h) g_hash[g_count++] = h;
    }
    fclose(f);
}

static void save(void) {
    char path[512];
    path_of(path, sizeof path);
    FILE* f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "# friend whitelist - one name per line, hashed on load\n");
    /* The hashes are what matter; write them so the list survives without the
     * original names being stored in clear text.
     */
    for (int i = 0; i < g_count; ++i) fprintf(f, "%08x\n", g_hash[i]);
    fclose(f);
}

int rr_friend_matches(const char* name) {
    if (!g_loaded) rr_friends_load();
    unsigned h = hash_name(name);
    if (!h) return 0;
    for (int i = 0; i < g_count; ++i) if (g_hash[i] == h) return 1;
    return 0;
}

int rr_friend_add(const char* name) {
    if (!g_loaded) rr_friends_load();
    unsigned h = hash_name(name);
    if (!h || g_count >= RR_FRIENDS_MAX) return 0;
    for (int i = 0; i < g_count; ++i) if (g_hash[i] == h) return 0;
    g_hash[g_count++] = h;
    save();
    return 1;
}

int rr_friend_remove(const char* name) {
    if (!g_loaded) rr_friends_load();
    unsigned h = hash_name(name);
    for (int i = 0; i < g_count; ++i) {
        if (g_hash[i] != h) continue;
        g_hash[i] = g_hash[--g_count];
        save();
        return 1;
    }
    return 0;
}

int rr_friend_count(void) {
    if (!g_loaded) rr_friends_load();
    return g_count;
}

unsigned rr_friend_hash_at(int index) {
    if (!g_loaded) rr_friends_load();
    if (index < 1 || index > g_count) return 0;
    return g_hash[index - 1];
}
