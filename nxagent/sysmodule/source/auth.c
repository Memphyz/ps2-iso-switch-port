// Login: the agent greets with a random nonce, the client answers with
// HMAC-SHA256(key, nonce). The key is 32 bytes, hex, in sdmc:/config/nxagent/key;
// the PC keeps the same key in nxagent/key.txt. An optional allow file limits
// which addresses may connect at all, and repeated failures lock an address out.
#include "nxagent.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <arpa/inet.h>

#define KEY_SIZE 32
#define NONCE_SIZE 32
#define MAX_FAILS 5
#define LOCKOUT_NS (5ULL * 60 * 1000000000ULL)
#define FAIL_DELAY_NS 1500000000ULL

static u8 g_key[KEY_SIZE];
static bool g_key_ok;

typedef struct {
    u32 ip;
    u32 fails;
    u64 until;  // ticks
} Strike;

static Strike g_strikes[16];
static Mutex g_strike_lock;

static int hexval(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static bool parse_hex(const char* s, u8* out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int hi = hexval(s[2 * i]), lo = hexval(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (u8)(hi << 4 | lo);
    }
    return true;
}

static void to_hex(const u8* in, size_t n, char* out) {
    static const char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = kHex[in[i] >> 4];
        out[2 * i + 1] = kHex[in[i] & 15];
    }
    out[2 * n] = '\0';
}

// Loads the key, or makes one when there is none: then the PC has to fetch
// it from the SD card (DBI's FTP) before it can log in.
bool auth_load_key(void) {
    char text[2 * KEY_SIZE + 8] = {0};
    FILE* f = fopen(NXAGENT_KEY_PATH, "r");
    if (f) {
        size_t n = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        text[n] = '\0';
        if (n >= 2 * KEY_SIZE && parse_hex(text, g_key, KEY_SIZE)) {
            g_key_ok = true;
            return true;
        }
        agent_log("key file is not 64 hex digits: refusing every login");
        return false;
    }
    randomGet(g_key, KEY_SIZE);
    to_hex(g_key, KEY_SIZE, text);
    f = fopen(NXAGENT_KEY_PATH, "w");
    if (!f) {
        agent_log("could not write a new key: refusing every login");
        return false;
    }
    fprintf(f, "%s\n", text);
    fclose(f);
    agent_log("new key written to %s", NXAGENT_KEY_PATH);
    g_key_ok = true;
    return true;
}

// allow: one IPv4 address or a.b.c.d/bits per line, # for comments.
// No file: any address may try to log in.
bool auth_peer_allowed(u32 ip_be) {
    FILE* f = fopen(NXAGENT_ALLOW_PATH, "r");
    if (!f) return true;
    u32 ip = ntohl(ip_be);
    char line[64];
    bool allowed = false;
    while (!allowed && fgets(line, sizeof(line), f)) {
        char* hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char* slash = strchr(line, '/');
        int bits = 32;
        if (slash) {
            *slash = '\0';
            bits = atoi(slash + 1);
        }
        char* end = line + strlen(line);
        while (end > line && (end[-1] == ' ' || end[-1] == '\r' || end[-1] == '\n' || end[-1] == '\t'))
            *--end = '\0';
        char* start = line;
        while (*start == ' ' || *start == '\t') start++;
        if (!*start) continue;
        struct in_addr a;
        if (!inet_aton(start, &a) || bits < 0 || bits > 32) continue;
        u32 mask = bits == 0 ? 0 : 0xFFFFFFFFu << (32 - bits);
        if ((ntohl(a.s_addr) & mask) == (ip & mask)) allowed = true;
    }
    fclose(f);
    return allowed;
}

static Strike* strike_for(u32 ip) {
    Strike* free_slot = NULL;
    Strike* oldest = &g_strikes[0];
    for (size_t i = 0; i < sizeof(g_strikes) / sizeof(g_strikes[0]); i++) {
        if (g_strikes[i].ip == ip) return &g_strikes[i];
        if (!g_strikes[i].ip && !free_slot) free_slot = &g_strikes[i];
        if (g_strikes[i].until < oldest->until) oldest = &g_strikes[i];
    }
    Strike* s = free_slot ? free_slot : oldest;
    memset(s, 0, sizeof(*s));
    s->ip = ip;
    return s;
}

static bool locked_out(u32 ip) {
    if (!ip) return false;
    mutexLock(&g_strike_lock);
    Strike* s = strike_for(ip);
    bool locked = s->fails >= MAX_FAILS && armGetSystemTick() < s->until;
    if (s->fails >= MAX_FAILS && !locked) s->fails = 0;  // lockout over
    mutexUnlock(&g_strike_lock);
    return locked;
}

static void record(u32 ip, bool ok) {
    if (!ip) return;
    mutexLock(&g_strike_lock);
    Strike* s = strike_for(ip);
    if (ok) {
        s->fails = 0;
    } else if (++s->fails >= MAX_FAILS) {
        s->until = armGetSystemTick() + armNsToTicks(LOCKOUT_NS);
        agent_log("%u failed logins: locked out for 5 min", s->fails);
    }
    mutexUnlock(&g_strike_lock);
}

static bool same(const u8* a, const u8* b, size_t n) {
    u8 diff = 0;
    for (size_t i = 0; i < n; i++) diff |= a[i] ^ b[i];
    return diff == 0;
}

bool auth_login(Conn* c) {
    if (locked_out(c->peer_ip)) {
        agent_log("%s: locked out", c->peer);
        return false;
    }
    u8 nonce[NONCE_SIZE];
    randomGet(nonce, sizeof(nonce));
    char nonce_hex[2 * NONCE_SIZE + 1];
    to_hex(nonce, sizeof(nonce), nonce_hex);
    char greet[128];
    int len = snprintf(greet, sizeof(greet), "NXAGENT\t%s\t%s\n", NXAGENT_VERSION, nonce_hex);
    if (!conn_send_all(c, greet, (size_t)len)) return false;

    char line[160];
    size_t n = 0;
    for (;;) {
        char ch;
        if (!conn_recv_all(c, &ch, 1)) return false;
        if (ch == '\n') break;
        if (ch != '\r' && n + 1 < sizeof(line)) line[n++] = ch;
    }
    line[n] = '\0';

    u8 mac[SHA256_HASH_SIZE], expect[SHA256_HASH_SIZE];
    bool ok = g_key_ok && strncasecmp(line, "AUTH\t", 5) == 0 &&
              strlen(line + 5) == 2 * SHA256_HASH_SIZE && parse_hex(line + 5, mac, sizeof(mac));
    if (ok) {
        hmacSha256CalculateMac(expect, g_key, KEY_SIZE, nonce, sizeof(nonce));
        ok = same(mac, expect, sizeof(mac));
    }
    record(c->peer_ip, ok);
    if (!ok) {
        agent_log("%s: login refused", c->peer);
        svcSleepThread(FAIL_DELAY_NS);
        reply_err(c, 0, "login refused");
        return false;
    }
    reply_ok(c, NULL, 0);
    return true;
}
