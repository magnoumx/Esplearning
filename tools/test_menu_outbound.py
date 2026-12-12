"""Compile the actual WebView sender with a recording COM boundary.

Checks signed/unsigned UTF-8, malformed input, JavaScript escaping, and
ownership when the signer's reusable buffer is overwritten during a send.
"""
import pathlib
import subprocess
import sys
import tempfile

repository = pathlib.Path(__file__).resolve().parent.parent
source_path = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else repository / '2_src_port/menu_webview.cpp'
source = source_path.read_text(encoding='utf-8-sig')
marker = '/* WebView message encoding. */'
start = source.index(marker) if marker in source else source.index('static void wv_send(')
transport = source[start:source.index('/* Forces the browser', start)]
quote = ''
if 'static void jcat_value' in source:
    quote_start = source.index('static void jcat_value')
    quote = source[quote_start:source.index('static void jcat_str', quote_start)]
harness = r'''
#include <windows.h>
#include <cstdio>
#include <string>
#include <climits>
#include "menu_message_signing.h"
static bool unsigned_mode, reject_post, overwrite_signer;
static int post_calls, script_calls, errors;
// Encoding tests isolate transport from the independently tested URI policy.
static bool trusted_webview_source() { return true; }
static std::string signed_bytes;
static std::wstring posted, script;
static void menu_log(const char*, HRESULT) { ++errors; }
static char* test_sign_message(const char* value, size_t* size) {
    if (unsigned_mode) { *size = 0; return nullptr; }
    char* result = sign_message(value, size);
    signed_bytes.assign(result ? result : "", result ? *size : 0);
    return result;
}
struct RecordingWebView {
    HRESULT PostWebMessageAsString(const wchar_t* value) {
        ++post_calls;
        posted = value;
        if (overwrite_signer) {
            size_t size = 0;
            sign_message("replacement-buffer-content", &size);
        }
        return reject_post ? E_FAIL : S_OK;
    }
    HRESULT ExecuteScript(const wchar_t* value, void*) {
        ++script_calls;
        script = value;
        return S_OK;
    }
};
static RecordingWebView recording;
static RecordingWebView* g_wv = &recording;
#define sign_message test_sign_message
@@QUOTE@@
@@TRANSPORT@@
#undef sign_message
static bool contains_unicode(const std::wstring& value) {
    return value.find(L"\u0645\u0631\u062D\u0628\u0627 \U0001F680") != std::wstring::npos;
}
static std::string encode(const std::wstring& value) {
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (!size) return {};
    std::string result((size_t)size, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.c_str(), -1, &result[0], size, nullptr, nullptr);
    result.resize((size_t)size - 1);
    return result;
}
int main() {
    msg_signing_init();
    const std::string text = "toast:info|\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xF0\x9F\x9A\x80";
    wv_send(text);
    bool signed_ok = contains_unicode(posted) && encode(posted) == signed_bytes;
    printf("%s signed_UTF8_bytes_preserved\n", signed_ok ? "PASS" : "FAIL");
    unsigned_mode = true;
    wv_send("state:{}");
    bool ascii_ok = posted == L"state:{}";
    wv_send(text);
    bool unicode_ok = contains_unicode(posted);
    printf("%s unsigned_ASCII\n", ascii_ok ? "PASS" : "FAIL");
    printf("%s unsigned_UTF8\n", unicode_ok ? "PASS" : "FAIL");
    int before = post_calls;
    wv_send("\xC0\xAF");
    bool rejected = post_calls == before && errors > 0;
    printf("%s malformed_UTF8_rejected\n", rejected ? "PASS" : "FAIL");
    reject_post = true;
    wv_send(text + "\nline\rnext\t\x01\"\\");
    bool escaped = contains_unicode(script) && script.find(L'\n') == std::wstring::npos &&
        script.find(L"\\n") != std::wstring::npos && script.find(L"\\r") != std::wstring::npos &&
        script.find(L"\\t") != std::wstring::npos && script.find(L"\\u0001") != std::wstring::npos;
    printf("%s script_fallback_encoding_and_controls\n", escaped ? "PASS" : "FAIL");
    unsigned_mode = false;
    overwrite_signer = true;
    script.clear();
    wv_send(text);
    bool owned = contains_unicode(script) && script.find(L"replacement-buffer-content") == std::wstring::npos;
    printf("%s signer_buffer_owned_before_COM_call\n", owned ? "PASS" : "FAIL");
    msg_signing_shutdown();
    return signed_ok && ascii_ok && unicode_ok && rejected && escaped && owned ? 0 : 1;
}
'''.replace('@@QUOTE@@', quote).replace('@@TRANSPORT@@', transport)

with tempfile.TemporaryDirectory(prefix='nexus-outbound-test-') as directory:
    directory = pathlib.Path(directory)
    cpp = directory / 'outbound_test.cpp'
    exe = directory / 'outbound_test.exe'
    cpp.write_text(harness, encoding='utf-8')
    signing = directory / 'signing.obj'
    subprocess.run(['cl', '/nologo', '/W3', '/MT', '/D_CRT_SECURE_NO_WARNINGS', '/c',
                    str(repository / '2_src_port/menu_message_signing.c'), f'/Fo:{signing}'], check=True)
    subprocess.run(['cl', '/nologo', '/W3', '/EHsc', '/MT', '/D_CRT_SECURE_NO_WARNINGS',
                    '/I', str(repository / '2_src_port'), str(cpp), str(signing),
                    f'/Fo:{directory / "outbound_test.obj"}', f'/Fe:{exe}'], check=True)
    raise SystemExit(subprocess.run([str(exe)]).returncode)
