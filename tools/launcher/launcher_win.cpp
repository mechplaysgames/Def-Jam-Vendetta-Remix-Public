// Windows only: the standard "Open" file box for the launcher. Kept apart from launcher.cpp because windows.h
// and raylib.h define the same names (CloseWindow, ShowCursor, Rectangle, ...).
#if defined(_WIN32)
#include <windows.h>
#include <commdlg.h>
#include <string>

std::string ps2xWinChooseDisc()
{
    char file[MAX_PATH * 4] = "";
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = "Disc images (*.iso)\0*.iso\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof(file);
    ofn.lpstrTitle = "Choose your Def Jam Vendetta disc file";
    // NOCHANGEDIR: the launcher relies on staying in the game folder
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    return GetOpenFileNameA(&ofn) ? std::string(file) : std::string();
}
#endif
