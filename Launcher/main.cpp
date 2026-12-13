#include <windows.h>

typedef int (WINAPI* WinMainFunc)(HINSTANCE, HINSTANCE, LPSTR, int);

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nShowCmd) {
    HMODULE hAppDll = LoadLibraryW(L"oldsrc.dll");
    if (!hAppDll) {
        MessageBoxW(NULL, L"Failed to load oldsrc.dll", L"Error", MB_ICONERROR);
        return 1;
    }

    WinMainFunc pAppWinMain = (WinMainFunc)GetProcAddress(hAppDll, "Entry");
    if (pAppWinMain) {
        // Pass hAppDll as hInstance if the DLL loads its own icons, menus, or dialogs
        int appExitCode = pAppWinMain(hAppDll, NULL, lpCmdLine, nShowCmd);
    }
    else {
        MessageBoxW(NULL, L"Could not find WinMain export!", L"Error", MB_ICONERROR);
    }

    FreeLibrary(hAppDll);
    return 0;
}
