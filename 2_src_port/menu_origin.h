/* Exact local-document policy for the native WebView bridge. */
#ifndef NEXUS_MENU_ORIGIN_H
#define NEXUS_MENU_ORIGIN_H
#include <urlmon.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <string>
#pragma comment(lib, "urlmon.lib")
#pragma comment(lib, "shlwapi.lib")

static bool nx_document_uri(const wchar_t* value, std::wstring& result) {
    result.clear();
    if (!value || _wcsnicmp(value, L"file:///", 8)) return false;
    for (const wchar_t* p = value; *p; ++p)
        if (*p < 0x20 || *p == 0x7f) return false;
    std::wstring document(value);
    // Menu tabs use fragments. Queries and paths remain part of the identity.
    size_t fragment = document.find(L'#');
    if (fragment != std::wstring::npos) document.resize(fragment);
    // Give the Windows parser one UTF-8 percent-encoded representation for
    // raw Unicode and Chromium's escaped URLs. CreateUri alone interprets
    // escaped file-path octets differently from raw UTF-16 on this runtime.
    int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, document.c_str(),
                                   -1, nullptr, 0, nullptr, nullptr);
    if (!bytes) return false;
    std::string utf8((size_t)bytes, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, document.c_str(),
                            -1, &utf8[0], bytes, nullptr, nullptr)) return false;
    utf8.resize((size_t)bytes - 1);
    std::wstring encoded;
    static const wchar_t hex[] = L"0123456789ABCDEF";
    for (unsigned char c : utf8) {
        if (c >= 0x80) {
            encoded += L'%'; encoded += hex[c >> 4]; encoded += hex[c & 15];
        } else encoded += (wchar_t)c;
    }
    Microsoft::WRL::ComPtr<IUri> uri;
    HRESULT hr = CreateUri(encoded.c_str(), Uri_CREATE_CANONICALIZE |
                          Uri_CREATE_NO_IE_SETTINGS | Uri_CREATE_NO_PRE_PROCESS_HTML_URI,
                          0, &uri);
    if (FAILED(hr) || !uri) return false;
    BSTR canonical = nullptr;
    hr = uri->GetAbsoluteUri(&canonical);
    if (hr == S_OK && canonical) result.assign(canonical, SysStringLen(canonical));
    SysFreeString(canonical);
    return hr == S_OK && !result.empty();
}

static bool nx_same_document(const wchar_t* actual, const std::wstring& expected) {
    std::wstring candidate, trusted;
    return !expected.empty() && nx_document_uri(actual, candidate) &&
           nx_document_uri(expected.c_str(), trusted) && candidate == trusted;
}

static bool nx_external_menu_link(const wchar_t* uri) {
    return uri && (!wcscmp(uri, L"https://thenexus.cc") ||
                   !wcscmp(uri, L"https://thenexus.cc/") ||
                   !wcscmp(uri, L"https://discord.gg/thenexus"));
}
#endif
