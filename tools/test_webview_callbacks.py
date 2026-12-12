"""Exercise callback ABI, reference ownership, and invalid QueryInterface.

An optional header directory permits testing the saved custom adapters.
"""
import pathlib
import subprocess
import sys
import tempfile

repository = pathlib.Path(__file__).resolve().parent.parent
headers = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else repository / '2_src_port'
harness = r'''
#include <windows.h>
#include <objbase.h>
#include <rpc.h>
#include <rpcndr.h>
#include <combaseapi.h>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>
#include "WebView2.h"
#include "wv2_cb_impl.h"
static HRESULT query_null(IUnknown* callback) {
    __try { return callback->QueryInterface(IID_IUnknown, nullptr); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return E_UNEXPECTED; }
}
static bool check(IUnknown* callback, REFIID iid, const char* label,
                  const std::weak_ptr<int>& lease, bool invoked) {
    bool null_safe = query_null(callback) == E_POINTER;
    void* queried = nullptr;
    bool identity = callback->QueryInterface(iid, &queried) == S_OK && queried;
    if (queried) static_cast<IUnknown*>(queried)->Release();
    HANDLE gate = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<std::thread> readers;
    for (int i = 0; i < 8; ++i) readers.emplace_back([callback, gate] {
        WaitForSingleObject(gate, INFINITE);
        for (int n = 0; n < 10000; ++n) callback->AddRef();
    });
    SetEvent(gate);
    for (auto& reader : readers) reader.join();
    CloseHandle(gate);
    ULONG observed = callback->AddRef();
    bool counted = observed == 80002;
    if (counted) {
        readers.clear();
        for (int i = 0; i < 8; ++i) readers.emplace_back([callback] {
            for (int n = 0; n < 10000; ++n) callback->Release();
        });
        for (auto& reader : readers) reader.join();
        // Keep two owner references while releases race, so no worker can
        // destroy the object before the main thread checks the final count.
        ULONG after_release = callback->AddRef();
        counted = after_release == 3;
        observed = after_release;
    }
    ULONG remaining = observed;
    for (ULONG n = 0; n < observed; ++n) remaining = callback->Release();
    bool destroyed = remaining == 0 && lease.expired();
    printf("%s %s null_QI=%d interface=%d invoke=%d refs=%lu destroyed=%d\n",
           null_safe && identity && invoked && counted && destroyed ? "PASS" : "FAIL",
           label, null_safe, identity, invoked, observed, destroyed);
    return null_safe && identity && invoked && counted && destroyed;
}
int main() {
    bool valid = true;
    auto marker = std::make_shared<int>(1);
    std::weak_ptr<int> lease = marker;
    auto env = MakeEnvCb([marker](HRESULT hr, ICoreWebView2Environment* value) -> HRESULT {
        return hr == E_FAIL && !value ? S_FALSE : E_FAIL;
    });
    marker.reset();
    valid &= check(env, __uuidof(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler),
                   "environment", lease, env->Invoke(E_FAIL, nullptr) == S_FALSE);
    marker = std::make_shared<int>(1); lease = marker;
    auto ctl = MakeCtlCb([marker](HRESULT hr, ICoreWebView2Controller* value) -> HRESULT {
        return hr == E_FAIL && !value ? S_FALSE : E_FAIL;
    });
    marker.reset();
    valid &= check(ctl, __uuidof(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler),
                   "controller", lease, ctl->Invoke(E_FAIL, nullptr) == S_FALSE);
    marker = std::make_shared<int>(1); lease = marker;
    auto msg = MakeMsgCb([marker](ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
        return !sender && !args ? S_FALSE : E_FAIL;
    });
    marker.reset();
    valid &= check(msg, __uuidof(ICoreWebView2WebMessageReceivedEventHandler),
                   "message", lease, msg->Invoke(nullptr, nullptr) == S_FALSE);
    marker = std::make_shared<int>(1); lease = marker;
    auto fail = MakeFailCb([marker](ICoreWebView2* sender, ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
        return !sender && !args ? S_FALSE : E_FAIL;
    });
    marker.reset();
    valid &= check(fail, __uuidof(ICoreWebView2ProcessFailedEventHandler),
                   "failure", lease, fail->Invoke(nullptr, nullptr) == S_FALSE);
    return valid ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix='nexus-callback-test-') as directory:
    directory = pathlib.Path(directory)
    cpp = directory / 'callbacks.cpp'
    exe = directory / 'callbacks.exe'
    cpp.write_text(harness, encoding='utf-8')
    subprocess.run(['cl', '/nologo', '/W3', '/MT', '/EHsc', '/I', str(headers),
                    '/I', str(repository / '2_src_port/WebView2SDK/include'), str(cpp),
                    f'/Fo:{directory / "callbacks.obj"}', f'/Fe:{exe}', 'ole32.lib', 'uuid.lib'], check=True)
    raise SystemExit(subprocess.run([str(exe)]).returncode)
