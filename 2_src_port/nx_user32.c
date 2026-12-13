/* nx_user32.c - runtime USER32 export table (see nx_user32.h). */
#include "nx_user32.h"
#include "nx_str.h"

static HMODULE nx_ui_module;

NXPFN_AttachThreadInput nx_AttachThreadInput;
NXPFN_BeginPaint nx_BeginPaint;
NXPFN_BringWindowToTop nx_BringWindowToTop;
NXPFN_CallNextHookEx nx_CallNextHookEx;
NXPFN_ClientToScreen nx_ClientToScreen;
NXPFN_CloseClipboard nx_CloseClipboard;
NXPFN_CreateWindowExA nx_CreateWindowExA;
NXPFN_CreateWindowExW nx_CreateWindowExW;
NXPFN_DefWindowProcA nx_DefWindowProcA;
NXPFN_DefWindowProcW nx_DefWindowProcW;
NXPFN_DestroyWindow nx_DestroyWindow;
NXPFN_DispatchMessageA nx_DispatchMessageA;
NXPFN_DispatchMessageW nx_DispatchMessageW;
NXPFN_DrawTextW nx_DrawTextW;
NXPFN_EndPaint nx_EndPaint;
NXPFN_EnumWindows nx_EnumWindows;
NXPFN_FillRect nx_FillRect;
NXPFN_FindWindowA nx_FindWindowA;
NXPFN_GetAncestor nx_GetAncestor;
NXPFN_GetAsyncKeyState nx_GetAsyncKeyState;
NXPFN_GetClassNameW nx_GetClassNameW;
NXPFN_GetClientRect nx_GetClientRect;
NXPFN_GetClipboardData nx_GetClipboardData;
NXPFN_GetCursorPos nx_GetCursorPos;
NXPFN_GetDC nx_GetDC;
NXPFN_GetDpiForSystem nx_GetDpiForSystem;
NXPFN_GetForegroundWindow nx_GetForegroundWindow;
NXPFN_GetMessageA nx_GetMessageA;
NXPFN_GetRawInputData nx_GetRawInputData;
NXPFN_GetSystemMetrics nx_GetSystemMetrics;
NXPFN_GetTopWindow nx_GetTopWindow;
NXPFN_GetWindow nx_GetWindow;
NXPFN_GetWindowLongPtrW nx_GetWindowLongPtrW;
NXPFN_GetWindowRect nx_GetWindowRect;
NXPFN_GetWindowTextLengthW nx_GetWindowTextLengthW;
NXPFN_GetWindowTextW nx_GetWindowTextW;
NXPFN_GetWindowThreadProcessId nx_GetWindowThreadProcessId;
NXPFN_InvalidateRect nx_InvalidateRect;
NXPFN_IsChild nx_IsChild;
NXPFN_IsIconic nx_IsIconic;
NXPFN_IsWindow nx_IsWindow;
NXPFN_IsWindowVisible nx_IsWindowVisible;
NXPFN_LoadCursorA nx_LoadCursorA;
NXPFN_LoadCursorW nx_LoadCursorW;
NXPFN_LoadIconA nx_LoadIconA;
NXPFN_LoadIconW nx_LoadIconW;
NXPFN_MessageBoxA nx_MessageBoxA;
NXPFN_MessageBoxW nx_MessageBoxW;
NXPFN_MoveWindow nx_MoveWindow;
NXPFN_MsgWaitForMultipleObjectsEx nx_MsgWaitForMultipleObjectsEx;
NXPFN_OpenClipboard nx_OpenClipboard;
NXPFN_PeekMessageA nx_PeekMessageA;
NXPFN_PeekMessageW nx_PeekMessageW;
NXPFN_PostMessageA nx_PostMessageA;
NXPFN_PostMessageW nx_PostMessageW;
NXPFN_PostQuitMessage nx_PostQuitMessage;
NXPFN_PostThreadMessageW nx_PostThreadMessageW;
NXPFN_RegisterClassA nx_RegisterClassA;
NXPFN_RegisterClassExW nx_RegisterClassExW;
NXPFN_RegisterClassW nx_RegisterClassW;
NXPFN_RegisterHotKey nx_RegisterHotKey;
NXPFN_RegisterRawInputDevices nx_RegisterRawInputDevices;
NXPFN_ReleaseDC nx_ReleaseDC;
NXPFN_ScreenToClient nx_ScreenToClient;
NXPFN_SendInput nx_SendInput;
NXPFN_SendMessageA nx_SendMessageA;
NXPFN_SendMessageW nx_SendMessageW;
NXPFN_SetCursorPos nx_SetCursorPos;
NXPFN_SetFocus nx_SetFocus;
NXPFN_SetForegroundWindow nx_SetForegroundWindow;
NXPFN_SetLayeredWindowAttributes nx_SetLayeredWindowAttributes;
NXPFN_SetProcessDPIAware nx_SetProcessDPIAware;
NXPFN_SetTimer nx_SetTimer;
NXPFN_SetWindowDisplayAffinity nx_SetWindowDisplayAffinity;
NXPFN_SetWindowLongPtrW nx_SetWindowLongPtrW;
NXPFN_SetWindowPos nx_SetWindowPos;
NXPFN_SetWindowTextW nx_SetWindowTextW;
NXPFN_SetWindowsHookExW nx_SetWindowsHookExW;
NXPFN_ShowWindow nx_ShowWindow;
NXPFN_TranslateMessage nx_TranslateMessage;
NXPFN_UnhookWindowsHookEx nx_UnhookWindowsHookEx;
NXPFN_UnregisterClassW nx_UnregisterClassW;
NXPFN_UpdateWindow nx_UpdateWindow;
NXPFN_WindowFromPoint nx_WindowFromPoint;

static const unsigned char nx_ui_name[11] = {
    0x2F, 0x29, 0x3F, 0x28, 0x69, 0x68, 0x74, 0x3E, 0x36, 0x36, 0x06
};

static void nx_ui_decode(char* out) {
    for (int i = 0; i < 10; ++i) out[i] = (char)(nx_ui_name[i] ^ 0x5A);
    out[10] = 0;
}

int nx_user32_init(void) {
    if (nx_ui_module) return 1;
    char name[11]; nx_ui_decode(name);
    nx_ui_module = LoadLibraryA(name);
    if (!nx_ui_module) return 0;
    nx_AttachThreadInput = (NXPFN_AttachThreadInput)GetProcAddress(nx_ui_module, "AttachThreadInput");
    nx_BeginPaint = (NXPFN_BeginPaint)GetProcAddress(nx_ui_module, "BeginPaint");
    nx_BringWindowToTop = (NXPFN_BringWindowToTop)GetProcAddress(nx_ui_module, "BringWindowToTop");
    nx_CallNextHookEx = (NXPFN_CallNextHookEx)GetProcAddress(nx_ui_module, "CallNextHookEx");
    nx_ClientToScreen = (NXPFN_ClientToScreen)GetProcAddress(nx_ui_module, "ClientToScreen");
    nx_CloseClipboard = (NXPFN_CloseClipboard)GetProcAddress(nx_ui_module, "CloseClipboard");
    nx_CreateWindowExA = (NXPFN_CreateWindowExA)GetProcAddress(nx_ui_module, "CreateWindowExA");
    nx_CreateWindowExW = (NXPFN_CreateWindowExW)GetProcAddress(nx_ui_module, "CreateWindowExW");
    nx_DefWindowProcA = (NXPFN_DefWindowProcA)GetProcAddress(nx_ui_module, "DefWindowProcA");
    nx_DefWindowProcW = (NXPFN_DefWindowProcW)GetProcAddress(nx_ui_module, "DefWindowProcW");
    nx_DestroyWindow = (NXPFN_DestroyWindow)GetProcAddress(nx_ui_module, "DestroyWindow");
    nx_DispatchMessageA = (NXPFN_DispatchMessageA)GetProcAddress(nx_ui_module, "DispatchMessageA");
    nx_DispatchMessageW = (NXPFN_DispatchMessageW)GetProcAddress(nx_ui_module, "DispatchMessageW");
    nx_DrawTextW = (NXPFN_DrawTextW)GetProcAddress(nx_ui_module, "DrawTextW");
    nx_EndPaint = (NXPFN_EndPaint)GetProcAddress(nx_ui_module, "EndPaint");
    nx_EnumWindows = (NXPFN_EnumWindows)GetProcAddress(nx_ui_module, "EnumWindows");
    nx_FillRect = (NXPFN_FillRect)GetProcAddress(nx_ui_module, "FillRect");
    nx_FindWindowA = (NXPFN_FindWindowA)GetProcAddress(nx_ui_module, "FindWindowA");
    nx_GetAncestor = (NXPFN_GetAncestor)GetProcAddress(nx_ui_module, "GetAncestor");
    nx_GetAsyncKeyState = (NXPFN_GetAsyncKeyState)GetProcAddress(nx_ui_module, "GetAsyncKeyState");
    nx_GetClassNameW = (NXPFN_GetClassNameW)GetProcAddress(nx_ui_module, "GetClassNameW");
    nx_GetClientRect = (NXPFN_GetClientRect)GetProcAddress(nx_ui_module, "GetClientRect");
    nx_GetClipboardData = (NXPFN_GetClipboardData)GetProcAddress(nx_ui_module, "GetClipboardData");
    nx_GetCursorPos = (NXPFN_GetCursorPos)GetProcAddress(nx_ui_module, "GetCursorPos");
    nx_GetDC = (NXPFN_GetDC)GetProcAddress(nx_ui_module, "GetDC");
    nx_GetDpiForSystem = (NXPFN_GetDpiForSystem)GetProcAddress(nx_ui_module, "GetDpiForSystem");
    nx_GetForegroundWindow = (NXPFN_GetForegroundWindow)GetProcAddress(nx_ui_module, "GetForegroundWindow");
    nx_GetMessageA = (NXPFN_GetMessageA)GetProcAddress(nx_ui_module, "GetMessageA");
    nx_GetRawInputData = (NXPFN_GetRawInputData)GetProcAddress(nx_ui_module, "GetRawInputData");
    nx_GetSystemMetrics = (NXPFN_GetSystemMetrics)GetProcAddress(nx_ui_module, "GetSystemMetrics");
    nx_GetTopWindow = (NXPFN_GetTopWindow)GetProcAddress(nx_ui_module, "GetTopWindow");
    nx_GetWindow = (NXPFN_GetWindow)GetProcAddress(nx_ui_module, "GetWindow");
    nx_GetWindowLongPtrW = (NXPFN_GetWindowLongPtrW)GetProcAddress(nx_ui_module, "GetWindowLongPtrW");
    nx_GetWindowRect = (NXPFN_GetWindowRect)GetProcAddress(nx_ui_module, "GetWindowRect");
    nx_GetWindowTextLengthW = (NXPFN_GetWindowTextLengthW)GetProcAddress(nx_ui_module, "GetWindowTextLengthW");
    nx_GetWindowTextW = (NXPFN_GetWindowTextW)GetProcAddress(nx_ui_module, "GetWindowTextW");
    nx_GetWindowThreadProcessId = (NXPFN_GetWindowThreadProcessId)GetProcAddress(nx_ui_module, "GetWindowThreadProcessId");
    nx_InvalidateRect = (NXPFN_InvalidateRect)GetProcAddress(nx_ui_module, "InvalidateRect");
    nx_IsChild = (NXPFN_IsChild)GetProcAddress(nx_ui_module, "IsChild");
    nx_IsIconic = (NXPFN_IsIconic)GetProcAddress(nx_ui_module, "IsIconic");
    nx_IsWindow = (NXPFN_IsWindow)GetProcAddress(nx_ui_module, "IsWindow");
    nx_IsWindowVisible = (NXPFN_IsWindowVisible)GetProcAddress(nx_ui_module, "IsWindowVisible");
    nx_LoadCursorA = (NXPFN_LoadCursorA)GetProcAddress(nx_ui_module, "LoadCursorA");
    nx_LoadCursorW = (NXPFN_LoadCursorW)GetProcAddress(nx_ui_module, "LoadCursorW");
    nx_LoadIconA = (NXPFN_LoadIconA)GetProcAddress(nx_ui_module, "LoadIconA");
    nx_LoadIconW = (NXPFN_LoadIconW)GetProcAddress(nx_ui_module, "LoadIconW");
    nx_MessageBoxA = (NXPFN_MessageBoxA)GetProcAddress(nx_ui_module, nx_join2(nx_join2("Mess","ageB"),"oxA"));
    nx_MessageBoxW = (NXPFN_MessageBoxW)GetProcAddress(nx_ui_module, nx_join2(nx_join2("Mess","ageB"),"oxW"));
    nx_MoveWindow = (NXPFN_MoveWindow)GetProcAddress(nx_ui_module, "MoveWindow");
    nx_MsgWaitForMultipleObjectsEx = (NXPFN_MsgWaitForMultipleObjectsEx)GetProcAddress(nx_ui_module, "MsgWaitForMultipleObjectsEx");
    nx_OpenClipboard = (NXPFN_OpenClipboard)GetProcAddress(nx_ui_module, "OpenClipboard");
    nx_PeekMessageA = (NXPFN_PeekMessageA)GetProcAddress(nx_ui_module, "PeekMessageA");
    nx_PeekMessageW = (NXPFN_PeekMessageW)GetProcAddress(nx_ui_module, "PeekMessageW");
    nx_PostMessageA = (NXPFN_PostMessageA)GetProcAddress(nx_ui_module, "PostMessageA");
    nx_PostMessageW = (NXPFN_PostMessageW)GetProcAddress(nx_ui_module, "PostMessageW");
    nx_PostQuitMessage = (NXPFN_PostQuitMessage)GetProcAddress(nx_ui_module, "PostQuitMessage");
    nx_PostThreadMessageW = (NXPFN_PostThreadMessageW)GetProcAddress(nx_ui_module, "PostThreadMessageW");
    nx_RegisterClassA = (NXPFN_RegisterClassA)GetProcAddress(nx_ui_module, "RegisterClassA");
    nx_RegisterClassExW = (NXPFN_RegisterClassExW)GetProcAddress(nx_ui_module, "RegisterClassExW");
    nx_RegisterClassW = (NXPFN_RegisterClassW)GetProcAddress(nx_ui_module, "RegisterClassW");
    nx_RegisterHotKey = (NXPFN_RegisterHotKey)GetProcAddress(nx_ui_module, "RegisterHotKey");
    nx_RegisterRawInputDevices = (NXPFN_RegisterRawInputDevices)GetProcAddress(nx_ui_module, "RegisterRawInputDevices");
    nx_ReleaseDC = (NXPFN_ReleaseDC)GetProcAddress(nx_ui_module, "ReleaseDC");
    nx_ScreenToClient = (NXPFN_ScreenToClient)GetProcAddress(nx_ui_module, "ScreenToClient");
    nx_SendInput = (NXPFN_SendInput)GetProcAddress(nx_ui_module, "SendInput");
    nx_SendMessageA = (NXPFN_SendMessageA)GetProcAddress(nx_ui_module, "SendMessageA");
    nx_SendMessageW = (NXPFN_SendMessageW)GetProcAddress(nx_ui_module, "SendMessageW");
    nx_SetCursorPos = (NXPFN_SetCursorPos)GetProcAddress(nx_ui_module, "SetCursorPos");
    nx_SetFocus = (NXPFN_SetFocus)GetProcAddress(nx_ui_module, "SetFocus");
    nx_SetForegroundWindow = (NXPFN_SetForegroundWindow)GetProcAddress(nx_ui_module, "SetForegroundWindow");
    nx_SetLayeredWindowAttributes = (NXPFN_SetLayeredWindowAttributes)GetProcAddress(nx_ui_module, "SetLayeredWindowAttributes");
    nx_SetProcessDPIAware = (NXPFN_SetProcessDPIAware)GetProcAddress(nx_ui_module, "SetProcessDPIAware");
    nx_SetTimer = (NXPFN_SetTimer)GetProcAddress(nx_ui_module, "SetTimer");
    nx_SetWindowDisplayAffinity = (NXPFN_SetWindowDisplayAffinity)GetProcAddress(nx_ui_module, "SetWindowDisplayAffinity");
    nx_SetWindowLongPtrW = (NXPFN_SetWindowLongPtrW)GetProcAddress(nx_ui_module, "SetWindowLongPtrW");
    nx_SetWindowPos = (NXPFN_SetWindowPos)GetProcAddress(nx_ui_module, "SetWindowPos");
    nx_SetWindowTextW = (NXPFN_SetWindowTextW)GetProcAddress(nx_ui_module, "SetWindowTextW");
    nx_SetWindowsHookExW = (NXPFN_SetWindowsHookExW)GetProcAddress(nx_ui_module, "SetWindowsHookExW");
    nx_ShowWindow = (NXPFN_ShowWindow)GetProcAddress(nx_ui_module, "ShowWindow");
    nx_TranslateMessage = (NXPFN_TranslateMessage)GetProcAddress(nx_ui_module, "TranslateMessage");
    nx_UnhookWindowsHookEx = (NXPFN_UnhookWindowsHookEx)GetProcAddress(nx_ui_module, "UnhookWindowsHookEx");
    nx_UnregisterClassW = (NXPFN_UnregisterClassW)GetProcAddress(nx_ui_module, "UnregisterClassW");
    nx_UpdateWindow = (NXPFN_UpdateWindow)GetProcAddress(nx_ui_module, "UpdateWindow");
    nx_WindowFromPoint = (NXPFN_WindowFromPoint)GetProcAddress(nx_ui_module, "WindowFromPoint");
    return 1;
}

HMODULE nx_user32_module(void) { return nx_ui_module; }

HMODULE nx_ntdll_module(void) {
    static HMODULE cached;
    if (cached) return cached;
    /* "ntdll.dll" XOR 0x5A; never a contiguous literal in the image. */
    static const unsigned char enc[10] = {
        0x34, 0x2E, 0x3E, 0x36, 0x36, 0x74, 0x3E, 0x36, 0x36, 0x06
    };
    char name[10];
    for (int i = 0; i < 9; ++i) name[i] = (char)(enc[i] ^ 0x5A);
    name[9] = 0;
    cached = GetModuleHandleA(name);
    return cached;
}
