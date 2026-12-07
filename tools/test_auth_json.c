/* APP-008 regression: strict JSON parsing of auth replies.
 *
 * Includes the real rr_auth.c and exercises the reply scanners directly,
 * including the two security-relevant misparses the substring scanners had:
 *   - "maintenance":truexyz was read as true (prefix match);
 *   - a "success" token inside a string value authorized the session.
 *
 * Build (VS developer prompt, repo root):
 *   cl /nologo /W3 /MT /DRR_AUTH_ALLOW_UNSIGNED=1 /I 2_src_port ^
 *      tools\test_auth_json.c 2_src_port\rr_paths.c /Fe:tools\test_auth_json.exe
 * Run: tools\test_auth_json.exe   (exit 0 = pass)
 */
#include <stdio.h>
#include <string.h>

#include "../2_src_port/rr_auth.c"

static int fails;

#define CHECK(cond, name) \
    do { if (!(cond)) { printf("FAIL: %s\n", name); ++fails; } } while (0)

int main(void) {
    char out[256];

    /* ---------- json_str ---------- */
    CHECK(json_str("{\"message\":\"hello\"}", "message", out, sizeof out) == 1 &&
          strcmp(out, "hello") == 0, "str: basic value");
    CHECK(json_str("{\"message\":\"hello", "message", out, sizeof out) == 0,
          "str: unterminated value rejected");
    CHECK(json_str("{\"note\":\"x \\\"message\\\" y\",\"message\":\"real\"}",
                   "message", out, sizeof out) == 1 && strcmp(out, "real") == 0,
          "str: key inside a string value ignored (real member wins)");
    CHECK(json_str("{\"note\":\"\\\"message\\\"\"}",
                   "message", out, sizeof out) == 0,
          "str: key only inside a value is absent");
    CHECK(json_str("{\"sig\":\"0123456789012345678901234567890\"}",
                   "sig", out, 16) == 0,
          "str: value longer than the buffer rejected, no truncation");
    CHECK(json_str("{\"sig\":\"0123456789ABCDEF\"}", "sig", out, 17) == 1 &&
          strcmp(out, "0123456789ABCDEF") == 0,
          "str: exact-fit value accepted");
    CHECK(json_str("{\"sig\":\"0123456789ABCDEF\"}", "sig", out, 16) == 0,
          "str: value needing the NUL slot rejected at n-1");
    CHECK(json_str("{\"sig\":1234}", "sig", out, sizeof out) == 0,
          "str: non-string value rejected");
    CHECK(json_str("{\"sig\":\"a\\qb\"}", "sig", out, sizeof out) == 0,
          "str: invalid escape rejected");
    CHECK(json_str("{\"outer\":{\"sig\":\"x\"},\"sig\":\"y\"}",
                   "sig", out, sizeof out) == 1 && strcmp(out, "y") == 0,
          "str: nested member ignored");
    CHECK(json_str("{\"s\":\"back\\\\slash\"}", "s", out, sizeof out) == 1 &&
          strcmp(out, "back\\slash") == 0,
          "str: escaped backslash copied as one char");
    CHECK(json_str("{\"s\":\"tab\\there\"}", "s", out, sizeof out) == 1 &&
          strcmp(out, "tabthere") == 0,
          "str: escape drops the backslash (historical copy semantics)");
    CHECK(json_str("{\"s\":\"u\\u0041end\"}", "s", out, sizeof out) == 1 &&
          strcmp(out, "uu0041end") == 0,
          "str: \\uXXXX validated and copied raw");
    CHECK(json_str("{\"s\":\"bad\\u00G4\"}", "s", out, sizeof out) == 0,
          "str: invalid \\u hex rejected");
    CHECK(json_str("{\"sig\":\"", "sig", out, sizeof out) == 0,
          "str: empty unterminated rejected");
    CHECK(json_str("[\"sig\"]", "sig", out, sizeof out) == 0,
          "str: non-object root rejected");
    CHECK(json_str("{\"message\":null}", "message", out, sizeof out) == 0,
          "str: null value rejected");

    /* ---------- json_bool ---------- */
    CHECK(json_bool("{\"success\":true}", "success") == 1, "bool: true");
    CHECK(json_bool("{\"success\":false}", "success") == 0, "bool: false");
    CHECK(json_bool("{\"success\":truex}", "success") == 0,
          "bool: prefix token truex rejected");
    CHECK(json_bool("{\"success\":tru}", "success") == 0,
          "bool: truncated token rejected");
    CHECK(json_bool("{\"maintenance\":true}", "maintenance") == 1,
          "bool: second member found");
    CHECK(json_bool("{\"x\":false,\"success\":true}", "success") == 1,
          "bool: member after another pair found");
    CHECK(json_bool("{\"message\":\"a \\\"maintenance\\\": truex b\"}",
                   "maintenance") == 0,
          "bool: token inside a string value ignored");
    CHECK(json_bool("{\"success\":\"true\"}", "success") == 0,
          "bool: string value rejected");
    CHECK(json_bool("{}", "success") == 0, "bool: absent");
    CHECK(json_bool("{\"success\": true }", "success") == 1,
          "bool: whitespace around value tolerated");

    /* ---------- json_int ---------- */
    CHECK(json_int("{\"expiry\":1700000000}", "expiry") == 1700000000LL,
          "int: basic value");
    CHECK(json_int("{\"expiry\":12abc}", "expiry") == 0,
          "int: trailing garbage rejected");
    CHECK(json_int("{\"expiry\":true}", "expiry") == 0,
          "int: bool value rejected");
    CHECK(json_int("{\"expiry\":-5}", "expiry") == -5,
          "int: negative value");
    CHECK(json_int("{\"duration_hours\":2,\"duration_days\":3}", "duration_hours") == 2,
          "int: first of a pair");
    CHECK(json_int("{\"duration_hours\":2,\"duration_days\":3}", "duration_days") == 3,
          "int: second of a pair");
    CHECK(json_int("{\"expiry\":1.5}", "expiry") == 0,
          "int: fraction rejected");
    CHECK(json_int("{\"expiry\":1e3}", "expiry") == 0,
          "int: exponent rejected");
    CHECK(json_int("{}", "expiry") == 0, "int: absent");
    CHECK(json_int("{\"expiry\": 700 }", "expiry") == 700,
          "int: whitespace tolerated");

    /* ---------- apply_reply integration ----------
     * RR_AUTH_ALLOW_UNSIGNED=1 mirrors the transition build, so unsigned
     * replies reach the field checks like they do live right now. */

    /* Smuggled "success" inside the message value must NOT authorize.
     * (The old scanner authorized this: RR_AUTH_OK.) */
    apply_reply("{\"srv\":1,\"matched\":false,\"message\":\"your \\\"success\\\": true here\"}");
    CHECK(g_state == RR_AUTH_INVALID, "reply: smuggled success stays invalid");

    /* maintenance:true must still trip maintenance. */
    apply_reply("{\"srv\":1,\"maintenance\":true,\"success\":true}");
    CHECK(g_state == RR_AUTH_MAINTENANCE, "reply: maintenance honored");

    /* Fail-closed by design: the malformed maintenance token cannot be
     * skipped, so every member AFTER it reads absent - including
     * matched/success. A smuggler cannot hide garbage in front of the
     * authorizing fields; the whole tail denies. (Old parser: OK.) */
    apply_reply("{\"srv\":1,\"maintenance\":truexyz,\"matched\":true,"
                "\"success\":true,\"expiry_text\":\"Lifetime\"}");
    CHECK(g_state == RR_AUTH_INVALID,
          "reply: malformed token denies everything after it");

    /* hwid_required flip attempt through a truncated token. */
    apply_reply("{\"srv\":1,\"matched\":true,\"success\":true,"
                "\"hwid_required\":tru,\"expiry_text\":\"Lifetime\"}");
    CHECK(g_state == RR_AUTH_OK, "reply: truncated hwid_required ignored");

    /* Full valid reply end to end. */
    apply_reply("{\"srv\":100,\"matched\":true,\"success\":true,"
                "\"session_token\":\"TOK123\",\"product_name\":\"RobRun\","
                "\"expiry_text\":\"Lifetime\"}");
    CHECK(g_state == RR_AUTH_OK, "reply: valid reply accepted");
    CHECK(strcmp(g_token, "TOK123") == 0, "reply: token captured");
    CHECK(strcmp(g_plan, "RobRun") == 0, "reply: plan captured");
    CHECK(g_expiry == 0, "reply: lifetime expiry");

    /* Truncated body: success was genuinely true in the well-formed prefix
     * (state OK matches the old parser), but the unterminated string must
     * yield NO session material - the token stays empty, so rr_auth_live()
     * stays false and nothing is granted. */
    apply_reply("{\"srv\":100,\"matched\":true,\"success\":true,\"session_tok");
    CHECK(g_state == RR_AUTH_OK,
          "reply: well-formed prefix keeps its own verdict");
    CHECK(g_token[0] == 0, "reply: truncated string leaks no session token");

    if (fails) {
        printf("FAIL: %d auth JSON regressions\n", fails);
        return 1;
    }
    printf("PASS: auth JSON scanner + apply_reply regressions\n");
    return 0;
}
