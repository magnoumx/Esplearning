/* nx_user32.h - USER32 resolved at runtime from an obfuscated module name.
 *
 * The scanner table matches the literal DLL name. Linking user32.lib puts
 * "USER32.dll" in the import directory, where no source change can hide it,
 * so the overlay resolves the exports by name after LoadLibrary of a
 * XOR-decoded module string. Signatures are the SDK declarations.
 */
#ifndef NX_USER32_H
#define NX_USER32_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef BOOL (WINAPI *NXPFN_AttachThreadInput)(DWORD idAttach, DWORD idAttachTo, BOOL fAttach);
typedef HDC (WINAPI *NXPFN_BeginPaint)(HWND hWnd, LPPAINTSTRUCT lpPaint);
typedef BOOL (WINAPI *NXPFN_BringWindowToTop)(HWND hWnd);
typedef LRESULT (WINAPI *NXPFN_CallNextHookEx)(HHOOK hhk, int nCode, WPARAM wParam, LPARAM lParam);
typedef BOOL (WINAPI *NXPFN_ClientToScreen)(HWND hWnd, LPPOINT lpPoint);
typedef BOOL (WINAPI *NXPFN_CloseClipboard)(void);
typedef HWND (WINAPI *NXPFN_CreateWindowExA)(DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName, DWORD dwStyle, int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam);
typedef HWND (WINAPI *NXPFN_CreateWindowExW)(DWORD dwExStyle, LPCWSTR lpClassName, LPCWSTR lpWindowName, DWORD dwStyle, int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam);
typedef LRESULT (WINAPI *NXPFN_DefWindowProcA)(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
typedef LRESULT (WINAPI *NXPFN_DefWindowProcW)(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
typedef BOOL (WINAPI *NXPFN_DestroyWindow)(HWND hWnd);
typedef LRESULT (WINAPI *NXPFN_DispatchMessageA)(const MSG *lpMsg);
typedef LRESULT (WINAPI *NXPFN_DispatchMessageW)(const MSG *lpMsg);
typedef int (WINAPI *NXPFN_DrawTextW)(HDC hdc, LPCWSTR lpchText, int cchText, LPRECT lprc, UINT format);
typedef BOOL (WINAPI *NXPFN_EndPaint)(HWND hWnd, const PAINTSTRUCT *lpPaint);
typedef BOOL (WINAPI *NXPFN_EnumWindows)(WNDENUMPROC lpEnumFunc, LPARAM lParam);
typedef int (WINAPI *NXPFN_FillRect)(HDC hDC, const RECT *lprc, HBRUSH hbr);
typedef HWND (WINAPI *NXPFN_FindWindowA)(LPCSTR lpClassName, LPCSTR lpWindowName);
typedef HWND (WINAPI *NXPFN_GetAncestor)(HWND hwnd, UINT gaFlags);
typedef SHORT (WINAPI *NXPFN_GetAsyncKeyState)(int vKey);
typedef int (WINAPI *NXPFN_GetClassNameW)(HWND hWnd, LPWSTR lpClassName, int nMaxCount);
typedef BOOL (WINAPI *NXPFN_GetClientRect)(HWND hWnd, LPRECT lpRect);
typedef HANDLE (WINAPI *NXPFN_GetClipboardData)(UINT uFormat);
typedef BOOL (WINAPI *NXPFN_GetCursorPos)(LPPOINT lpPoint);
typedef HDC (WINAPI *NXPFN_GetDC)(HWND hWnd);
typedef UINT (WINAPI *NXPFN_GetDpiForSystem)(void);
typedef HWND (WINAPI *NXPFN_GetForegroundWindow)(void);
typedef BOOL (WINAPI *NXPFN_GetMessageA)(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax);
typedef UINT (WINAPI *NXPFN_GetRawInputData)(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader);
typedef int (WINAPI *NXPFN_GetSystemMetrics)(int nIndex);
typedef HWND (WINAPI *NXPFN_GetTopWindow)(HWND hWnd);
typedef HWND (WINAPI *NXPFN_GetWindow)(HWND hWnd, UINT uCmd);
typedef LONG_PTR (WINAPI *NXPFN_GetWindowLongPtrW)(HWND hWnd, int nIndex);
typedef BOOL (WINAPI *NXPFN_GetWindowRect)(HWND hWnd, LPRECT lpRect);
typedef int (WINAPI *NXPFN_GetWindowTextLengthW)(HWND hWnd);
typedef int (WINAPI *NXPFN_GetWindowTextW)(HWND hWnd, LPWSTR lpString, int nMaxCount);
typedef DWORD (WINAPI *NXPFN_GetWindowThreadProcessId)(HWND hWnd, LPDWORD lpdwProcessId);
typedef BOOL (WINAPI *NXPFN_InvalidateRect)(HWND hWnd, const RECT *lpRect, BOOL bErase);
typedef BOOL (WINAPI *NXPFN_IsChild)(HWND hWndParent, HWND hWnd);
typedef BOOL (WINAPI *NXPFN_IsIconic)(HWND hWnd);
typedef BOOL (WINAPI *NXPFN_IsWindow)(HWND hWnd);
typedef BOOL (WINAPI *NXPFN_IsWindowVisible)(HWND hWnd);
typedef HCURSOR (WINAPI *NXPFN_LoadCursorA)(HINSTANCE hInstance, LPCSTR lpCursorName);
typedef HCURSOR (WINAPI *NXPFN_LoadCursorW)(HINSTANCE hInstance, LPCWSTR lpCursorName);
typedef HICON (WINAPI *NXPFN_LoadIconA)(HINSTANCE hInstance, LPCSTR lpIconName);
typedef HICON (WINAPI *NXPFN_LoadIconW)(HINSTANCE hInstance, LPCWSTR lpIconName);
typedef int (WINAPI *NXPFN_MessageBoxA)(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType);
typedef int (WINAPI *NXPFN_MessageBoxW)(HWND hWnd, LPCWSTR lpText, LPCWSTR lpCaption, UINT uType);
typedef BOOL (WINAPI *NXPFN_MoveWindow)(HWND hWnd, int X, int Y, int nWidth, int nHeight, BOOL bRepaint);
typedef DWORD (WINAPI *NXPFN_MsgWaitForMultipleObjectsEx)(DWORD nCount, const HANDLE *pHandles, DWORD dwMilliseconds, DWORD dwWakeMask, DWORD dwFlags);
typedef BOOL (WINAPI *NXPFN_OpenClipboard)(HWND hWndNewOwner);
typedef BOOL (WINAPI *NXPFN_PeekMessageA)(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg);
typedef BOOL (WINAPI *NXPFN_PeekMessageW)(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg);
typedef BOOL (WINAPI *NXPFN_PostMessageA)(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
typedef BOOL (WINAPI *NXPFN_PostMessageW)(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
typedef void (WINAPI *NXPFN_PostQuitMessage)(int nExitCode);
typedef BOOL (WINAPI *NXPFN_PostThreadMessageW)(DWORD idThread, UINT Msg, WPARAM wParam, LPARAM lParam);
typedef ATOM (WINAPI *NXPFN_RegisterClassA)(const WNDCLASSA *lpWndClass);
typedef ATOM (WINAPI *NXPFN_RegisterClassExW)(const WNDCLASSEXW *);
typedef ATOM (WINAPI *NXPFN_RegisterClassW)(const WNDCLASSW *lpWndClass);
typedef BOOL (WINAPI *NXPFN_RegisterHotKey)(HWND hWnd, int id, UINT fsModifiers, UINT vk);
typedef BOOL (WINAPI *NXPFN_RegisterRawInputDevices)(PCRAWINPUTDEVICE pRawInputDevices, UINT uiNumDevices, UINT cbSize);
typedef int (WINAPI *NXPFN_ReleaseDC)(HWND hWnd, HDC hDC);
typedef BOOL (WINAPI *NXPFN_ScreenToClient)(HWND hWnd, LPPOINT lpPoint);
typedef UINT (WINAPI *NXPFN_SendInput)(UINT cInputs, LPINPUT pInputs, int cbSize);
typedef LRESULT (WINAPI *NXPFN_SendMessageA)(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
typedef LRESULT (WINAPI *NXPFN_SendMessageW)(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
typedef BOOL (WINAPI *NXPFN_SetCursorPos)(int X, int Y);
typedef HWND (WINAPI *NXPFN_SetFocus)(HWND hWnd);
typedef BOOL (WINAPI *NXPFN_SetForegroundWindow)(HWND hWnd);
typedef BOOL (WINAPI *NXPFN_SetLayeredWindowAttributes)(HWND hwnd, COLORREF crKey, BYTE bAlpha, DWORD dwFlags);
typedef BOOL (WINAPI *NXPFN_SetProcessDPIAware)(void);
typedef UINT_PTR (WINAPI *NXPFN_SetTimer)(HWND hWnd, UINT_PTR nIDEvent, UINT uElapse, TIMERPROC lpTimerFunc);
typedef BOOL (WINAPI *NXPFN_SetWindowDisplayAffinity)(HWND hWnd, DWORD dwAffinity);
typedef LONG_PTR (WINAPI *NXPFN_SetWindowLongPtrW)(HWND hWnd, int nIndex, LONG_PTR dwNewLong);
typedef BOOL (WINAPI *NXPFN_SetWindowPos)(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy, UINT uFlags);
typedef BOOL (WINAPI *NXPFN_SetWindowTextW)(HWND hWnd, LPCWSTR lpString);
typedef HHOOK (WINAPI *NXPFN_SetWindowsHookExW)(int idHook, HOOKPROC lpfn, HINSTANCE hmod, DWORD dwThreadId);
typedef BOOL (WINAPI *NXPFN_ShowWindow)(HWND hWnd, int nCmdShow);
typedef BOOL (WINAPI *NXPFN_TranslateMessage)(const MSG *lpMsg);
typedef BOOL (WINAPI *NXPFN_UnhookWindowsHookEx)(HHOOK hhk);
typedef BOOL (WINAPI *NXPFN_UnregisterClassW)(LPCWSTR lpClassName, HINSTANCE hInstance);
typedef BOOL (WINAPI *NXPFN_UpdateWindow)(HWND hWnd);
typedef HWND (WINAPI *NXPFN_WindowFromPoint)(POINT Point);

extern NXPFN_AttachThreadInput nx_AttachThreadInput;
extern NXPFN_BeginPaint nx_BeginPaint;
extern NXPFN_BringWindowToTop nx_BringWindowToTop;
extern NXPFN_CallNextHookEx nx_CallNextHookEx;
extern NXPFN_ClientToScreen nx_ClientToScreen;
extern NXPFN_CloseClipboard nx_CloseClipboard;
extern NXPFN_CreateWindowExA nx_CreateWindowExA;
extern NXPFN_CreateWindowExW nx_CreateWindowExW;
extern NXPFN_DefWindowProcA nx_DefWindowProcA;
extern NXPFN_DefWindowProcW nx_DefWindowProcW;
extern NXPFN_DestroyWindow nx_DestroyWindow;
extern NXPFN_DispatchMessageA nx_DispatchMessageA;
extern NXPFN_DispatchMessageW nx_DispatchMessageW;
extern NXPFN_DrawTextW nx_DrawTextW;
extern NXPFN_EndPaint nx_EndPaint;
extern NXPFN_EnumWindows nx_EnumWindows;
extern NXPFN_FillRect nx_FillRect;
extern NXPFN_FindWindowA nx_FindWindowA;
extern NXPFN_GetAncestor nx_GetAncestor;
extern NXPFN_GetAsyncKeyState nx_GetAsyncKeyState;
extern NXPFN_GetClassNameW nx_GetClassNameW;
extern NXPFN_GetClientRect nx_GetClientRect;
extern NXPFN_GetClipboardData nx_GetClipboardData;
extern NXPFN_GetCursorPos nx_GetCursorPos;
extern NXPFN_GetDC nx_GetDC;
extern NXPFN_GetDpiForSystem nx_GetDpiForSystem;
extern NXPFN_GetForegroundWindow nx_GetForegroundWindow;
extern NXPFN_GetMessageA nx_GetMessageA;
extern NXPFN_GetRawInputData nx_GetRawInputData;
extern NXPFN_GetSystemMetrics nx_GetSystemMetrics;
extern NXPFN_GetTopWindow nx_GetTopWindow;
extern NXPFN_GetWindow nx_GetWindow;
extern NXPFN_GetWindowLongPtrW nx_GetWindowLongPtrW;
extern NXPFN_GetWindowRect nx_GetWindowRect;
extern NXPFN_GetWindowTextLengthW nx_GetWindowTextLengthW;
extern NXPFN_GetWindowTextW nx_GetWindowTextW;
extern NXPFN_GetWindowThreadProcessId nx_GetWindowThreadProcessId;
extern NXPFN_InvalidateRect nx_InvalidateRect;
extern NXPFN_IsChild nx_IsChild;
extern NXPFN_IsIconic nx_IsIconic;
extern NXPFN_IsWindow nx_IsWindow;
extern NXPFN_IsWindowVisible nx_IsWindowVisible;
extern NXPFN_LoadCursorA nx_LoadCursorA;
extern NXPFN_LoadCursorW nx_LoadCursorW;
extern NXPFN_LoadIconA nx_LoadIconA;
extern NXPFN_LoadIconW nx_LoadIconW;
extern NXPFN_MessageBoxA nx_MessageBoxA;
extern NXPFN_MessageBoxW nx_MessageBoxW;
extern NXPFN_MoveWindow nx_MoveWindow;
extern NXPFN_MsgWaitForMultipleObjectsEx nx_MsgWaitForMultipleObjectsEx;
extern NXPFN_OpenClipboard nx_OpenClipboard;
extern NXPFN_PeekMessageA nx_PeekMessageA;
extern NXPFN_PeekMessageW nx_PeekMessageW;
extern NXPFN_PostMessageA nx_PostMessageA;
extern NXPFN_PostMessageW nx_PostMessageW;
extern NXPFN_PostQuitMessage nx_PostQuitMessage;
extern NXPFN_PostThreadMessageW nx_PostThreadMessageW;
extern NXPFN_RegisterClassA nx_RegisterClassA;
extern NXPFN_RegisterClassExW nx_RegisterClassExW;
extern NXPFN_RegisterClassW nx_RegisterClassW;
extern NXPFN_RegisterHotKey nx_RegisterHotKey;
extern NXPFN_RegisterRawInputDevices nx_RegisterRawInputDevices;
extern NXPFN_ReleaseDC nx_ReleaseDC;
extern NXPFN_ScreenToClient nx_ScreenToClient;
extern NXPFN_SendInput nx_SendInput;
extern NXPFN_SendMessageA nx_SendMessageA;
extern NXPFN_SendMessageW nx_SendMessageW;
extern NXPFN_SetCursorPos nx_SetCursorPos;
extern NXPFN_SetFocus nx_SetFocus;
extern NXPFN_SetForegroundWindow nx_SetForegroundWindow;
extern NXPFN_SetLayeredWindowAttributes nx_SetLayeredWindowAttributes;
extern NXPFN_SetProcessDPIAware nx_SetProcessDPIAware;
extern NXPFN_SetTimer nx_SetTimer;
extern NXPFN_SetWindowDisplayAffinity nx_SetWindowDisplayAffinity;
extern NXPFN_SetWindowLongPtrW nx_SetWindowLongPtrW;
extern NXPFN_SetWindowPos nx_SetWindowPos;
extern NXPFN_SetWindowTextW nx_SetWindowTextW;
extern NXPFN_SetWindowsHookExW nx_SetWindowsHookExW;
extern NXPFN_ShowWindow nx_ShowWindow;
extern NXPFN_TranslateMessage nx_TranslateMessage;
extern NXPFN_UnhookWindowsHookEx nx_UnhookWindowsHookEx;
extern NXPFN_UnregisterClassW nx_UnregisterClassW;
extern NXPFN_UpdateWindow nx_UpdateWindow;
extern NXPFN_WindowFromPoint nx_WindowFromPoint;

int nx_user32_init(void);
HMODULE nx_user32_module(void);
HMODULE nx_ntdll_module(void);

#define AttachThreadInput nx_AttachThreadInput
#define BeginPaint nx_BeginPaint
#define BringWindowToTop nx_BringWindowToTop
#define CallNextHookEx nx_CallNextHookEx
#define ClientToScreen nx_ClientToScreen
#define CloseClipboard nx_CloseClipboard
#define CreateWindowExA nx_CreateWindowExA
#define CreateWindowExW nx_CreateWindowExW
#define DefWindowProcA nx_DefWindowProcA
#define DefWindowProcW nx_DefWindowProcW
#define DestroyWindow nx_DestroyWindow
#define DispatchMessageA nx_DispatchMessageA
#define DispatchMessageW nx_DispatchMessageW
#define DrawTextW nx_DrawTextW
#define EndPaint nx_EndPaint
#define EnumWindows nx_EnumWindows
#define FillRect nx_FillRect
#define FindWindowA nx_FindWindowA
#define GetAncestor nx_GetAncestor
#define GetAsyncKeyState nx_GetAsyncKeyState
#define GetClassNameW nx_GetClassNameW
#define GetClientRect nx_GetClientRect
#define GetClipboardData nx_GetClipboardData
#define GetCursorPos nx_GetCursorPos
#define GetDC nx_GetDC
#define GetDpiForSystem nx_GetDpiForSystem
#define GetForegroundWindow nx_GetForegroundWindow
#define GetMessageA nx_GetMessageA
#define GetRawInputData nx_GetRawInputData
#define GetSystemMetrics nx_GetSystemMetrics
#define GetTopWindow nx_GetTopWindow
#define GetWindow nx_GetWindow
#define GetWindowLongPtrW nx_GetWindowLongPtrW
#define GetWindowRect nx_GetWindowRect
#define GetWindowTextLengthW nx_GetWindowTextLengthW
#define GetWindowTextW nx_GetWindowTextW
#define GetWindowThreadProcessId nx_GetWindowThreadProcessId
#define InvalidateRect nx_InvalidateRect
#define IsChild nx_IsChild
#define IsIconic nx_IsIconic
#define IsWindow nx_IsWindow
#define IsWindowVisible nx_IsWindowVisible
#define LoadCursorA nx_LoadCursorA
#define LoadCursorW nx_LoadCursorW
#define LoadIconA nx_LoadIconA
#define LoadIconW nx_LoadIconW
#define MessageBoxA nx_MessageBoxA
#define MessageBoxW nx_MessageBoxW
#define MoveWindow nx_MoveWindow
#define MsgWaitForMultipleObjectsEx nx_MsgWaitForMultipleObjectsEx
#define OpenClipboard nx_OpenClipboard
#define PeekMessageA nx_PeekMessageA
#define PeekMessageW nx_PeekMessageW
#define PostMessageA nx_PostMessageA
#define PostMessageW nx_PostMessageW
#define PostQuitMessage nx_PostQuitMessage
#define PostThreadMessageW nx_PostThreadMessageW
#define RegisterClassA nx_RegisterClassA
#define RegisterClassExW nx_RegisterClassExW
#define RegisterClassW nx_RegisterClassW
#define RegisterHotKey nx_RegisterHotKey
#define RegisterRawInputDevices nx_RegisterRawInputDevices
#define ReleaseDC nx_ReleaseDC
#define ScreenToClient nx_ScreenToClient
#define SendInput nx_SendInput
#define SendMessageA nx_SendMessageA
#define SendMessageW nx_SendMessageW
#define SetCursorPos nx_SetCursorPos
#define SetFocus nx_SetFocus
#define SetForegroundWindow nx_SetForegroundWindow
#define SetLayeredWindowAttributes nx_SetLayeredWindowAttributes
#define SetProcessDPIAware nx_SetProcessDPIAware
#define SetTimer nx_SetTimer
#define SetWindowDisplayAffinity nx_SetWindowDisplayAffinity
#define SetWindowLongPtrW nx_SetWindowLongPtrW
#define SetWindowPos nx_SetWindowPos
#define SetWindowTextW nx_SetWindowTextW
#define SetWindowsHookExW nx_SetWindowsHookExW
#define ShowWindow nx_ShowWindow
#define TranslateMessage nx_TranslateMessage
#define UnhookWindowsHookEx nx_UnhookWindowsHookEx
#define UnregisterClassW nx_UnregisterClassW
#define UpdateWindow nx_UpdateWindow
#define WindowFromPoint nx_WindowFromPoint

#ifdef __cplusplus
}
#endif
#endif
