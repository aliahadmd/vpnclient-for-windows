// vpn.cpp : Simple OpenVPN Client
//

#include "framework.h"
#include "vpn.h"
#include <string>
#include <commdlg.h>
#include <shellapi.h>

#define MAX_LOADSTRING 100

// Control IDs
#define IDC_BTN_BROWSE      1001
#define IDC_BTN_CONNECT     1002
#define IDC_BTN_DISCONNECT  1003
#define IDC_EDIT_CONFIG     1004
#define IDC_STATIC_STATUS   1005
#define IDC_EDIT_LOG        1006

// Global Variables
HINSTANCE hInst;
WCHAR szTitle[MAX_LOADSTRING];
WCHAR szWindowClass[MAX_LOADSTRING];

// VPN State
std::wstring g_configPath;
PROCESS_INFORMATION g_vpnProcess = { 0 };
bool g_isConnected = false;
HANDLE g_hReadPipe = NULL;
HANDLE g_hWritePipe = NULL;

// UI Controls
HWND g_hEditConfig = NULL;
HWND g_hBtnConnect = NULL;
HWND g_hBtnDisconnect = NULL;
HWND g_hStaticStatus = NULL;
HWND g_hEditLog = NULL;
HBRUSH g_hBrushBg = NULL;

// Forward declarations
ATOM MyRegisterClass(HINSTANCE hInstance);
BOOL InitInstance(HINSTANCE, int);
LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
void CreateControls(HWND hWnd);
void BrowseForConfig(HWND hWnd);
void ConnectVPN(HWND hWnd);
void DisconnectVPN(HWND hWnd);
void UpdateStatus(HWND hWnd, const wchar_t* status, COLORREF color);
void AppendLog(const wchar_t* text);
void ReadPipeOutput();

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE hPrevInstance,
    _In_ LPWSTR lpCmdLine,
    _In_ int nCmdShow)
{
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);

    LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
    LoadStringW(hInstance, IDC_VPN, szWindowClass, MAX_LOADSTRING);
    MyRegisterClass(hInstance);

    if (!InitInstance(hInstance, nCmdShow))
    {
        return FALSE;
    }

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    // Cleanup on exit
    if (g_isConnected)
    {
        DisconnectVPN(NULL);
    }

    return (int)msg.wParam;
}

ATOM MyRegisterClass(HINSTANCE hInstance)
{
    WNDCLASSEXW wcex;
    wcex.cbSize = sizeof(WNDCLASSEX);
    wcex.style = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc = WndProc;
    wcex.cbClsExtra = 0;
    wcex.cbWndExtra = 0;
    wcex.hInstance = hInstance;
    wcex.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_VPN));
    wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wcex.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wcex.lpszMenuName = nullptr;
    wcex.lpszClassName = szWindowClass;
    wcex.hIconSm = LoadIcon(wcex.hInstance, MAKEINTRESOURCE(IDI_SMALL));
    return RegisterClassExW(&wcex);
}

BOOL InitInstance(HINSTANCE hInstance, int nCmdShow)
{
    hInst = hInstance;

    HWND hWnd = CreateWindowW(szWindowClass, L"OpenVPN Client",
        WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX & ~WS_THICKFRAME,
        CW_USEDEFAULT, 0, 500, 400,
        nullptr, nullptr, hInstance, nullptr);

    if (!hWnd)
    {
        return FALSE;
    }

    ShowWindow(hWnd, nCmdShow);
    UpdateWindow(hWnd);
    return TRUE;
}

void UpdateStatusText(const wchar_t* text)
{
    SetWindowTextW(g_hStaticStatus, text);
    InvalidateRect(g_hStaticStatus, NULL, TRUE);
}

void CreateControls(HWND hWnd)
{
    g_hBrushBg = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
    
    HFONT hFont = CreateFont(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    // Config file label
    HWND hLabel = CreateWindowW(L"STATIC", L"Config File (.ovpn):",
        WS_CHILD | WS_VISIBLE,
        20, 20, 150, 20, hWnd, nullptr, hInst, nullptr);
    SendMessage(hLabel, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Config path textbox
    g_hEditConfig = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_READONLY | ES_AUTOHSCROLL,
        20, 45, 350, 25, hWnd, (HMENU)IDC_EDIT_CONFIG, hInst, nullptr);
    SendMessage(g_hEditConfig, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Browse button
    HWND hBtnBrowse = CreateWindowW(L"BUTTON", L"Browse",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        380, 45, 80, 25, hWnd, (HMENU)IDC_BTN_BROWSE, hInst, nullptr);
    SendMessage(hBtnBrowse, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Connect button
    g_hBtnConnect = CreateWindowW(L"BUTTON", L"Connect",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_DISABLED,
        20, 90, 100, 35, hWnd, (HMENU)IDC_BTN_CONNECT, hInst, nullptr);
    SendMessage(g_hBtnConnect, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Disconnect button
    g_hBtnDisconnect = CreateWindowW(L"BUTTON", L"Disconnect",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_DISABLED,
        130, 90, 100, 35, hWnd, (HMENU)IDC_BTN_DISCONNECT, hInst, nullptr);
    SendMessage(g_hBtnDisconnect, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Status label
    g_hStaticStatus = CreateWindowW(L"STATIC", L"Status: Disconnected",
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        250, 95, 200, 25, hWnd, (HMENU)IDC_STATIC_STATUS, hInst, nullptr);
    SendMessage(g_hStaticStatus, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Log label
    HWND hLogLabel = CreateWindowW(L"STATIC", L"Connection Log:",
        WS_CHILD | WS_VISIBLE,
        20, 140, 150, 20, hWnd, nullptr, hInst, nullptr);
    SendMessage(hLogLabel, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Log textbox
    g_hEditLog = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL |
        ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
        20, 165, 440, 180, hWnd, (HMENU)IDC_EDIT_LOG, hInst, nullptr);
    SendMessage(g_hEditLog, WM_SETFONT, (WPARAM)hFont, TRUE);
}

void BrowseForConfig(HWND hWnd)
{
    OPENFILENAMEW ofn = { 0 };
    wchar_t szFile[MAX_PATH] = { 0 };

    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hWnd;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = L"OpenVPN Config\0*.ovpn\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

    if (GetOpenFileNameW(&ofn))
    {
        g_configPath = szFile;
        SetWindowTextW(g_hEditConfig, szFile);
        EnableWindow(g_hBtnConnect, TRUE);
        AppendLog(L"Config file loaded.\r\n");
    }
}

BOOL IsRunAsAdmin()
{
    BOOL isAdmin = FALSE;
    PSID adminGroup = NULL;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    
    if (AllocateAndInitializeSid(&ntAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID,
        DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adminGroup))
    {
        CheckTokenMembership(NULL, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return isAdmin;
}

void RestartAsAdmin(HWND hWnd)
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    
    SHELLEXECUTEINFOW sei = { sizeof(sei) };
    sei.lpVerb = L"runas";
    sei.lpFile = exePath;
    sei.hwnd = hWnd;
    sei.nShow = SW_NORMAL;
    
    if (ShellExecuteExW(&sei))
    {
        PostQuitMessage(0);
    }
}

void ConnectVPN(HWND hWnd)
{
    if (g_configPath.empty())
    {
        MessageBoxW(hWnd, L"Please select a config file first.", L"Error", MB_ICONERROR);
        return;
    }

    // Check for admin privileges
    if (!IsRunAsAdmin())
    {
        int result = MessageBoxW(hWnd, 
            L"OpenVPN requires Administrator privileges to configure network adapters.\n\n"
            L"Restart as Administrator?", 
            L"Admin Required", MB_YESNO | MB_ICONWARNING);
        
        if (result == IDYES)
        {
            RestartAsAdmin(hWnd);
        }
        return;
    }

    // Create pipes for reading OpenVPN output
    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), NULL, TRUE };
    HANDLE hReadPipe, hWritePipe;
    
    if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0))
    {
        AppendLog(L"Failed to create pipe.\r\n");
        return;
    }

    SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);
    g_hReadPipe = hReadPipe;
    g_hWritePipe = hWritePipe;

    // Build command line - assumes openvpn.exe is in PATH or OpenVPN install dir
    std::wstring cmdLine = L"openvpn --config \"" + g_configPath + L"\"";

    STARTUPINFOW si = { sizeof(STARTUPINFOW) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = hWritePipe;
    si.hStdError = hWritePipe;
    si.wShowWindow = SW_HIDE;

    AppendLog(L"Starting OpenVPN...\r\n");

    // Try OpenVPN from PATH first, then default install location
    BOOL success = CreateProcessW(NULL, (LPWSTR)cmdLine.c_str(), NULL, NULL, TRUE,
        CREATE_NO_WINDOW, NULL, NULL, &si, &g_vpnProcess);

    if (!success)
    {
        // Try default OpenVPN installation path
        cmdLine = L"\"C:\\Program Files\\OpenVPN\\bin\\openvpn.exe\" --config \"" + g_configPath + L"\"";
        success = CreateProcessW(NULL, (LPWSTR)cmdLine.c_str(), NULL, NULL, TRUE,
            CREATE_NO_WINDOW, NULL, NULL, &si, &g_vpnProcess);
    }

    if (!success)
    {
        CloseHandle(hReadPipe);
        CloseHandle(hWritePipe);
        g_hReadPipe = NULL;
        g_hWritePipe = NULL;
        AppendLog(L"Failed to start OpenVPN. Make sure OpenVPN is installed.\r\n");
        MessageBoxW(hWnd, L"Failed to start OpenVPN.\nMake sure OpenVPN is installed.", L"Error", MB_ICONERROR);
        return;
    }

    CloseHandle(hWritePipe);
    g_hWritePipe = NULL;

    g_isConnected = true;
    EnableWindow(g_hBtnConnect, FALSE);
    EnableWindow(g_hBtnDisconnect, TRUE);
    UpdateStatusText(L"Status: Connecting...");
    AppendLog(L"OpenVPN process started.\r\n");

    // Set a timer to read output and check connection status
    SetTimer(hWnd, 1, 500, NULL);
}

void DisconnectVPN(HWND hWnd)
{
    if (g_vpnProcess.hProcess)
    {
        // Send Ctrl+C signal to gracefully terminate
        GenerateConsoleCtrlEvent(CTRL_C_EVENT, g_vpnProcess.dwProcessId);
        
        // Wait briefly for graceful shutdown
        if (WaitForSingleObject(g_vpnProcess.hProcess, 1000) == WAIT_TIMEOUT)
        {
            // Force terminate if still running
            TerminateProcess(g_vpnProcess.hProcess, 0);
        }

        CloseHandle(g_vpnProcess.hProcess);
        CloseHandle(g_vpnProcess.hThread);
        ZeroMemory(&g_vpnProcess, sizeof(g_vpnProcess));
    }

    if (g_hReadPipe)
    {
        CloseHandle(g_hReadPipe);
        g_hReadPipe = NULL;
    }

    g_isConnected = false;
    
    if (hWnd)
    {
        KillTimer(hWnd, 1);
        EnableWindow(g_hBtnConnect, TRUE);
        EnableWindow(g_hBtnDisconnect, FALSE);
        UpdateStatusText(L"Status: Disconnected");
        AppendLog(L"Disconnected.\r\n");
    }
}

void AppendLog(const wchar_t* text)
{
    if (!g_hEditLog) return;
    
    int len = GetWindowTextLengthW(g_hEditLog);
    SendMessageW(g_hEditLog, EM_SETSEL, len, len);
    SendMessageW(g_hEditLog, EM_REPLACESEL, FALSE, (LPARAM)text);
    SendMessageW(g_hEditLog, EM_SCROLLCARET, 0, 0);
}

void ReadPipeOutput(HWND hWnd)
{
    if (!g_hReadPipe) return;

    DWORD bytesAvailable = 0;
    if (PeekNamedPipe(g_hReadPipe, NULL, 0, NULL, &bytesAvailable, NULL) && bytesAvailable > 0)
    {
        char buffer[1024];
        DWORD bytesRead = 0;
        
        while (bytesAvailable > 0)
        {
            DWORD toRead = min(bytesAvailable, sizeof(buffer) - 1);
            if (ReadFile(g_hReadPipe, buffer, toRead, &bytesRead, NULL) && bytesRead > 0)
            {
                buffer[bytesRead] = '\0';
                
                // Convert to wide string
                int wlen = MultiByteToWideChar(CP_UTF8, 0, buffer, -1, NULL, 0);
                std::wstring wstr(wlen, 0);
                MultiByteToWideChar(CP_UTF8, 0, buffer, -1, &wstr[0], wlen);
                
                AppendLog(wstr.c_str());
                
                // Check for connection success
                if (strstr(buffer, "Initialization Sequence Completed"))
                {
                    UpdateStatusText(L"Status: Connected");
                }
            }
            
            if (!PeekNamedPipe(g_hReadPipe, NULL, 0, NULL, &bytesAvailable, NULL))
                break;
        }
    }

    // Check if process is still running
    if (g_vpnProcess.hProcess)
    {
        DWORD exitCode;
        if (GetExitCodeProcess(g_vpnProcess.hProcess, &exitCode) && exitCode != STILL_ACTIVE)
        {
            AppendLog(L"OpenVPN process ended.\r\n");
            DisconnectVPN(hWnd);
        }
    }
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        CreateControls(hWnd);
        break;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDC_BTN_BROWSE:
            BrowseForConfig(hWnd);
            break;
        case IDC_BTN_CONNECT:
            ConnectVPN(hWnd);
            break;
        case IDC_BTN_DISCONNECT:
            DisconnectVPN(hWnd);
            break;
        }
        break;

    case WM_TIMER:
        if (wParam == 1)
        {
            ReadPipeOutput(hWnd);
        }
        break;

    case WM_CTLCOLORSTATIC:
        if ((HWND)lParam == g_hStaticStatus)
        {
            HDC hdc = (HDC)wParam;
            if (g_isConnected)
            {
                SetTextColor(hdc, RGB(0, 150, 0)); // Green when connected
            }
            else
            {
                SetTextColor(hdc, RGB(100, 100, 100)); // Gray when disconnected
            }
            SetBkColor(hdc, GetSysColor(COLOR_WINDOW));
            return (LRESULT)g_hBrushBg;
        }
        break;

    case WM_DESTROY:
        if (g_isConnected)
        {
            DisconnectVPN(hWnd);
        }
        if (g_hBrushBg)
        {
            DeleteObject(g_hBrushBg);
        }
        PostQuitMessage(0);
        break;

    default:
        return DefWindowProc(hWnd, message, wParam, lParam);
    }
    return 0;
}
