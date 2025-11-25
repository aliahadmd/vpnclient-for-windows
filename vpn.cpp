// vpn.cpp : Simple OpenVPN Client
//

#include "framework.h"
#include "vpn.h"
#include <string>
#include <vector>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#define MAX_LOADSTRING 100
#define MAX_SAVED_CONFIGS 10

// Control IDs
#define IDC_BTN_BROWSE      1001
#define IDC_BTN_CONNECT     1002
#define IDC_BTN_DISCONNECT  1003
#define IDC_EDIT_CONFIG     1004
#define IDC_STATIC_STATUS   1005
#define IDC_EDIT_LOG        1006
#define IDC_COMBO_CONFIGS   1007
#define IDC_BTN_SAVE        1008
#define IDC_BTN_REMOVE      1009

// Registry key for saving configs
#define REG_KEY_PATH L"SOFTWARE\\OpenVPNClient"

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
HWND g_hComboConfigs = NULL;
HWND g_hBtnSave = NULL;
HWND g_hBtnRemove = NULL;
HBRUSH g_hBrushBg = NULL;

// Saved configs
std::vector<std::wstring> g_savedConfigs;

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
void LoadSavedConfigs();
void SaveConfigToRegistry();
void RemoveSelectedConfig();
void UpdateComboBox();
void SelectConfig(int index);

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

// Get just the filename from a full path
std::wstring GetFileName(const std::wstring& path)
{
    size_t pos = path.find_last_of(L"\\/");
    if (pos != std::wstring::npos)
        return path.substr(pos + 1);
    return path;
}

void LoadSavedConfigs()
{
    g_savedConfigs.clear();
    
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_KEY_PATH, 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        for (int i = 0; i < MAX_SAVED_CONFIGS; i++)
        {
            wchar_t valueName[32];
            swprintf_s(valueName, L"Config%d", i);
            
            wchar_t path[MAX_PATH];
            DWORD size = sizeof(path);
            if (RegQueryValueExW(hKey, valueName, NULL, NULL, (LPBYTE)path, &size) == ERROR_SUCCESS)
            {
                // Only add if file exists
                if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
                {
                    g_savedConfigs.push_back(path);
                }
            }
        }
        RegCloseKey(hKey);
    }
}

void SaveConfigsToRegistry()
{
    HKEY hKey;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY_PATH, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        // Clear old values first
        for (int i = 0; i < MAX_SAVED_CONFIGS; i++)
        {
            wchar_t valueName[32];
            swprintf_s(valueName, L"Config%d", i);
            RegDeleteValueW(hKey, valueName);
        }
        
        // Save current list
        for (size_t i = 0; i < g_savedConfigs.size() && i < MAX_SAVED_CONFIGS; i++)
        {
            wchar_t valueName[32];
            swprintf_s(valueName, L"Config%d", (int)i);
            RegSetValueExW(hKey, valueName, 0, REG_SZ, 
                (LPBYTE)g_savedConfigs[i].c_str(), 
                (DWORD)((g_savedConfigs[i].length() + 1) * sizeof(wchar_t)));
        }
        RegCloseKey(hKey);
    }
}

void SaveCurrentConfig()
{
    if (g_configPath.empty()) return;
    
    // Check if already saved
    for (const auto& cfg : g_savedConfigs)
    {
        if (_wcsicmp(cfg.c_str(), g_configPath.c_str()) == 0)
            return; // Already exists
    }
    
    // Add to list (at the beginning)
    g_savedConfigs.insert(g_savedConfigs.begin(), g_configPath);
    
    // Limit to max configs
    if (g_savedConfigs.size() > MAX_SAVED_CONFIGS)
        g_savedConfigs.pop_back();
    
    SaveConfigsToRegistry();
    UpdateComboBox();
}

void RemoveSelectedConfig()
{
    int sel = (int)SendMessageW(g_hComboConfigs, CB_GETCURSEL, 0, 0);
    if (sel == CB_ERR || sel >= (int)g_savedConfigs.size()) return;
    
    g_savedConfigs.erase(g_savedConfigs.begin() + sel);
    SaveConfigsToRegistry();
    UpdateComboBox();
    
    // Clear current selection
    g_configPath.clear();
    SetWindowTextW(g_hEditConfig, L"");
    EnableWindow(g_hBtnConnect, FALSE);
    EnableWindow(g_hBtnSave, FALSE);
    EnableWindow(g_hBtnRemove, FALSE);
}

void UpdateComboBox()
{
    if (!g_hComboConfigs) return;
    
    SendMessageW(g_hComboConfigs, CB_RESETCONTENT, 0, 0);
    
    for (const auto& cfg : g_savedConfigs)
    {
        std::wstring displayName = GetFileName(cfg);
        SendMessageW(g_hComboConfigs, CB_ADDSTRING, 0, (LPARAM)displayName.c_str());
    }
}

void SelectConfig(int index)
{
    if (index < 0 || index >= (int)g_savedConfigs.size()) return;
    
    g_configPath = g_savedConfigs[index];
    SetWindowTextW(g_hEditConfig, g_configPath.c_str());
    EnableWindow(g_hBtnConnect, TRUE);
    EnableWindow(g_hBtnSave, TRUE);
    EnableWindow(g_hBtnRemove, TRUE);
    AppendLog(L"Config selected: ");
    AppendLog(GetFileName(g_configPath).c_str());
    AppendLog(L"\r\n");
}

void CreateControls(HWND hWnd)
{
    g_hBrushBg = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
    
    HFONT hFont = CreateFont(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    // Saved configs label
    HWND hSavedLabel = CreateWindowW(L"STATIC", L"Saved Configs:",
        WS_CHILD | WS_VISIBLE,
        20, 15, 120, 20, hWnd, nullptr, hInst, nullptr);
    SendMessage(hSavedLabel, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Saved configs dropdown
    g_hComboConfigs = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | CBS_DROPDOWNLIST | WS_VSCROLL,
        140, 12, 220, 200, hWnd, (HMENU)IDC_COMBO_CONFIGS, hInst, nullptr);
    SendMessage(g_hComboConfigs, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Remove saved config button
    g_hBtnRemove = CreateWindowW(L"BUTTON", L"Remove",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_DISABLED,
        370, 12, 70, 24, hWnd, (HMENU)IDC_BTN_REMOVE, hInst, nullptr);
    SendMessage(g_hBtnRemove, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Config file label
    HWND hLabel = CreateWindowW(L"STATIC", L"Config File (.ovpn):",
        WS_CHILD | WS_VISIBLE,
        20, 50, 150, 20, hWnd, nullptr, hInst, nullptr);
    SendMessage(hLabel, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Config path textbox
    g_hEditConfig = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_READONLY | ES_AUTOHSCROLL,
        20, 72, 280, 25, hWnd, (HMENU)IDC_EDIT_CONFIG, hInst, nullptr);
    SendMessage(g_hEditConfig, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Browse button
    HWND hBtnBrowse = CreateWindowW(L"BUTTON", L"Browse",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        310, 72, 70, 25, hWnd, (HMENU)IDC_BTN_BROWSE, hInst, nullptr);
    SendMessage(hBtnBrowse, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Save config button
    g_hBtnSave = CreateWindowW(L"BUTTON", L"Save",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_DISABLED,
        390, 72, 60, 25, hWnd, (HMENU)IDC_BTN_SAVE, hInst, nullptr);
    SendMessage(g_hBtnSave, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Connect button
    g_hBtnConnect = CreateWindowW(L"BUTTON", L"Connect",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_DISABLED,
        20, 110, 100, 35, hWnd, (HMENU)IDC_BTN_CONNECT, hInst, nullptr);
    SendMessage(g_hBtnConnect, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Disconnect button
    g_hBtnDisconnect = CreateWindowW(L"BUTTON", L"Disconnect",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_DISABLED,
        130, 110, 100, 35, hWnd, (HMENU)IDC_BTN_DISCONNECT, hInst, nullptr);
    SendMessage(g_hBtnDisconnect, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Status label
    g_hStaticStatus = CreateWindowW(L"STATIC", L"Status: Disconnected",
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        250, 115, 200, 25, hWnd, (HMENU)IDC_STATIC_STATUS, hInst, nullptr);
    SendMessage(g_hStaticStatus, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Log label
    HWND hLogLabel = CreateWindowW(L"STATIC", L"Connection Log:",
        WS_CHILD | WS_VISIBLE,
        20, 155, 150, 20, hWnd, nullptr, hInst, nullptr);
    SendMessage(hLogLabel, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Log textbox
    g_hEditLog = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL |
        ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
        20, 178, 440, 170, hWnd, (HMENU)IDC_EDIT_LOG, hInst, nullptr);
    SendMessage(g_hEditLog, WM_SETFONT, (WPARAM)hFont, TRUE);

    // Load saved configs and populate dropdown
    LoadSavedConfigs();
    UpdateComboBox();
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
        EnableWindow(g_hBtnSave, TRUE);
        
        // Clear combo selection since we browsed for a new file
        SendMessageW(g_hComboConfigs, CB_SETCURSEL, (WPARAM)-1, 0);
        EnableWindow(g_hBtnRemove, FALSE);
        
        AppendLog(L"Config file loaded: ");
        AppendLog(GetFileName(g_configPath).c_str());
        AppendLog(L"\r\n");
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
        case IDC_BTN_SAVE:
            SaveCurrentConfig();
            AppendLog(L"Config saved.\r\n");
            break;
        case IDC_BTN_REMOVE:
            RemoveSelectedConfig();
            AppendLog(L"Config removed from saved list.\r\n");
            break;
        case IDC_COMBO_CONFIGS:
            if (HIWORD(wParam) == CBN_SELCHANGE)
            {
                int sel = (int)SendMessageW(g_hComboConfigs, CB_GETCURSEL, 0, 0);
                if (sel != CB_ERR)
                {
                    SelectConfig(sel);
                }
            }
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
