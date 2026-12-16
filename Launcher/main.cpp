#include <windows.h>

typedef int (WINAPI* WinMainFunc)(
    _In_ HINSTANCE,
    _In_opt_ HINSTANCE,
    _In_ LPSTR,
    _In_ int
    );


int WINAPI WinMain(
    _In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE hPrevInstance,
    _In_ LPSTR lpCmdLine,
    _In_ int nShowCmd)
{
    HMODULE hAppDll = LoadLibraryW(L"oldsrc.dll");
    if (!hAppDll) {
        MessageBoxW(NULL, L"Failed to load oldsrc.dll", L"Error", MB_ICONERROR);
        return 1;
    }

    WinMainFunc pAppWinMain = (WinMainFunc)GetProcAddress(hAppDll, "Entry");
    if (pAppWinMain) {
        // Pass hAppDll as hInstance if the DLL loads its own icons, menus, or dialogs
        int appExitCode = pAppWinMain(hAppDll, NULL, lpCmdLine, nShowCmd);

        FreeLibrary(hAppDll);
        return appExitCode; // Optional: forward the DLL's exit code
    }
    else {
        MessageBoxW(NULL, L"Could not find WinMain export!", L"Error", MB_ICONERROR);
    }

    FreeLibrary(hAppDll);
    return 0;
}
