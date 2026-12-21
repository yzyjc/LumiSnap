#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

struct Shortcut {
    UINT mods;
    UINT key;
    bool valid() const;
    bool operator==(const Shortcut& other) const { return mods == other.mods && key == other.key; }
    std::wstring display() const;
};
enum class EdgeMode { Always, NoKeyboard, Tablet, Off };
struct Preferences {
    Shortcut hotkey[2]{{MOD_CONTROL | MOD_ALT,'S'}, {MOD_CONTROL | MOD_ALT,'C'}};
    int color=0, thickness=1;
    uint32_t customColor=0xff9054d8;
    uint32_t themeColor=0xff12584e;
    EdgeMode edgeMode=EdgeMode::Always;
    bool edgeLeft=false, edgeFloating=false;
    bool automaticBar() const {return edgeMode==EdgeMode::NoKeyboard || edgeMode==EdgeMode::Tablet;}
    int edgeX=500, edgeY=500; // Position in thousandths of the monitor work area.
    int shutterX=-1, shutterY=-1; // Thousandths within the preview, negative when docked.
    bool desktopShutter=false;
    int desktopX=0,desktopY=0;
    int edgeMonitorX=0, edgeMonitorY=0; // Physical monitor origin in virtual screen coordinates.
};

enum class Autostart { Off, On, Relocated, Other, Unavailable };

class Portable {
public:
    std::wstring exe, directory, captures, startupLink;
    void init();
    Preferences read() const;
    bool save(const Preferences& p) const;
    Autostart state() const;
    bool setStartup(bool enable) const;
    bool openFolder(HWND owner) const;
};
