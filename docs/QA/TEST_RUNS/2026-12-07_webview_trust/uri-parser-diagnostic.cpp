#include <windows.h>
#include <cstdio>
#include "menu_origin.h"
int main() {
    const wchar_t* values[] = { L"file:///C:/Nexus%20Test/\u0645\u0631\u062D\u0628\u0627/NxLogin.html", L"file:///C:/Nexus%20Test/%D9%85%D8%B1%D8%AD%D8%A8%D8%A7/NxLogin.html" };
    const DWORD extra[] = {0, Uri_CREATE_NORMALIZE_INTL_CHARACTERS, Uri_CREATE_CANONICALIZE_ABSOLUTE, Uri_CREATE_NORMALIZE_INTL_CHARACTERS | Uri_CREATE_CANONICALIZE_ABSOLUTE};
    for (DWORD flag : extra) {
        std::wstring results[2];
        bool ok = true;
        for (int i = 0; i < 2; ++i) {
            Microsoft::WRL::ComPtr<IUri> uri;
            HRESULT hr = CreateUri(values[i], Uri_CREATE_CANONICALIZE | Uri_CREATE_NO_IE_SETTINGS | Uri_CREATE_NO_PRE_PROCESS_HTML_URI | flag, 0, &uri);
            BSTR value = nullptr;
            if (SUCCEEDED(hr)) hr = uri->GetAbsoluteUri(&value);
            ok &= hr == S_OK && value;
            if (value) results[i] = value;
            SysFreeString(value);
        }
        printf("flags=%08lX parsed=%d equal=%d\n", flag, ok, results[0] == results[1]);
    }
}
