#include "portable.h"
#include "storage.h"
#include <shlobj.h>
#include <wrl/client.h>
#include <charconv>
#include <cstdio>
#include <string_view>
#include <vector>
#include <memory>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

using Microsoft::WRL::ComPtr;
using std::wstring;
bool Shortcut::valid() const {
    constexpr UINT mask = MOD_CONTROL|MOD_SHIFT|MOD_ALT|MOD_WIN;
    if (mods & ~mask) return false;
    if (key >= VK_F1 && key <= VK_F24) return key != VK_F12;
    if (key == VK_SNAPSHOT) return true;
    if (!(mods & (MOD_CONTROL | MOD_ALT | MOD_WIN))) return false;
    return (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')
        || (key >= VK_NUMPAD0 && key <= VK_DIVIDE) || key == VK_SPACE
        || (key >= VK_PRIOR && key <= VK_DOWN) || key == VK_INSERT || key == VK_DELETE
        || (key >= VK_OEM_1 && key <= VK_OEM_3) || (key >= VK_OEM_4 && key <= VK_OEM_7);
}
wstring Shortcut::display() const {
    wstring s;
    if (mods & MOD_CONTROL) s += L"Ctrl + ";
    if (mods & MOD_ALT) s += L"Alt + ";
    if (mods & MOD_SHIFT) s += L"Shift + ";
    if (mods & MOD_WIN) s += L"Win + ";
    if ((key>='A' && key<='Z') || (key>='0' && key<='9')) return s+wchar_t(key);
    if (key>=VK_F1 && key<=VK_F24) return s+L"F"+std::to_wstring(key-VK_F1+1);
    if (key==VK_SNAPSHOT) return s + L"PrtSc";
    if (key==VK_SPACE) return s + L"Space";
    wchar_t name[64]{};
    UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
    LONG param = (scan & 0xff) << 16;
    if (scan & 0xff00) param |= (1 << 24);
    if (GetKeyNameTextW(param,name,64)) return s+name;
    return s+L"VK "+std::to_wstring(key);
}

void Portable::init() {
    std::vector<wchar_t> path(32768);
    DWORD n = GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    exe.assign(path.data(),n);
    directory = exe.substr(0,exe.find_last_of(L'\\'));
    captures = directory + L"\\Captures";
    PWSTR startup=nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Startup, KF_FLAG_DONT_VERIFY, nullptr, &startup))) {
        startupLink = wstring(startup) + L"\\LumiSnap.lnk";
    }
    CoTaskMemFree(startup);
}

Preferences Portable::read() const {
    auto path=directory+L"\\Data\\LumiSnap.ini";
    if(!localFolder(directory+L"\\Data",false) || GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES)
        path=directory+L"\\LumiSnap.ini"; // Version 1.0 kept settings beside the executable.
    HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if (f==INVALID_HANDLE_VALUE) return {};
    char buf[512]{};
    DWORD n=0;
    BOOL ok=ReadFile(f,buf,sizeof(buf)-1,&n,nullptr);
    CloseHandle(f);
    Preferences p;
    if (!ok || sscanf_s(buf,"[LumiSnap]\nScreen=%u,%u\nCamera=%u,%u\nColor=%d\nSize=%d",
        &p.hotkey[0].mods,&p.hotkey[0].key,&p.hotkey[1].mods,&p.hotkey[1].key,&p.color,&p.thickness)!=6
        || !p.hotkey[0].valid() || !p.hotkey[1].valid() || p.hotkey[0]==p.hotkey[1]
        || p.color<0 || p.color>6 || p.thickness<0 || p.thickness>=3) return {};
    // Optional fields follow the original settings. Parse each independently
    // so a malformed value cannot invalidate hotkeys or the other fields.
    std::string_view lines(buf,n);
    while(!lines.empty()) {
        const auto end=lines.find('\n');
        if(end==lines.npos && n==sizeof(buf)-1)break; // Possibly truncated.
        auto line=lines.substr(0,end);
        lines.remove_prefix(end==lines.npos?lines.size():end+1);
        if(!line.empty() && line.back()=='\r')line.remove_suffix(1);
        if(!line.empty() && line.front()=='[' && line!="[LumiSnap]")break;
        const auto eq=line.find('=');
        if(eq==line.npos)continue;
        const auto key=line.substr(0,eq), value=line.substr(eq+1);
        const auto last=value.data()+value.size();
        if(key=="CustomColor" || key=="ThemeColor") {
            // Both settings store RRGGBB and use fully opaque colors in memory.
            if(value.size()!=6)continue;
            uint32_t rgb=0;
            const auto result=std::from_chars(value.data(),last,rgb,16);
            if(result.ec==std::errc{} && result.ptr==last) {
                auto& color=key=="ThemeColor"?p.themeColor:p.customColor;
                color=0xff000000u|rgb;
            }
            continue;
        }
        int v=0;
        const auto parsed=std::from_chars(value.data(),last,v);
        if(parsed.ec!=std::errc{} || parsed.ptr!=last)continue;
        if(key=="EdgeMode" && v>=0 && v<=int(EdgeMode::Off))p.edgeMode=EdgeMode(v);
        else if(key=="EdgeLeft" && (v==0 || v==1))p.edgeLeft=v==1;
        else if(key=="EdgeFloating" && (v==0 || v==1))p.edgeFloating=v==1;
        else if(key=="EdgeX" && v>=0 && v<=1000)p.edgeX=v;
        else if(key=="EdgeY" && v>=0 && v<=1000)p.edgeY=v;
        else if(key=="EdgeMonitorX")p.edgeMonitorX=v;
        else if(key=="EdgeMonitorY")p.edgeMonitorY=v;
        else if(key=="ShutterX" && v>=0 && v<=1000)p.shutterX=v;
        else if(key=="ShutterY" && v>=0 && v<=1000)p.shutterY=v;
        else if(key=="DesktopShutter")p.desktopShutter=v==1;
        else if(key=="DesktopX")p.desktopX=v;
        else if(key=="DesktopY")p.desktopY=v;
    }
    return p;
}

bool Portable::save(const Preferences& p) const {
    char buf[512];
    int len=sprintf_s(buf,"[LumiSnap]\r\nScreen=%u,%u\r\nCamera=%u,%u\r\nColor=%d\r\nSize=%d\r\n"
        "EdgeMode=%d\r\nEdgeLeft=%d\r\nEdgeFloating=%d\r\n"
        "EdgeX=%d\r\nEdgeY=%d\r\nEdgeMonitorX=%d\r\nEdgeMonitorY=%d\r\n"
        "CustomColor=%06X\r\nThemeColor=%06X\r\nShutterX=%d\r\nShutterY=%d\r\n"
        "DesktopShutter=%d\r\nDesktopX=%d\r\nDesktopY=%d\r\n",
        p.hotkey[0].mods,p.hotkey[0].key,p.hotkey[1].mods,p.hotkey[1].key,p.color,p.thickness,
        int(p.edgeMode),int(p.edgeLeft),int(p.edgeFloating),
        p.edgeX,p.edgeY,p.edgeMonitorX,p.edgeMonitorY,p.customColor&0xFFFFFFu,p.themeColor&0xFFFFFFu,
        p.shutterX,p.shutterY,int(p.desktopShutter),p.desktopX,p.desktopY);
    if (len<=0) return false;
    const auto data=directory+L"\\Data";
    if(!localFolder(data,true))return false;
    const auto path=data+L"\\LumiSnap.ini";
    const auto tmp=path+L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64())+L".tmp";
    HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE) return false;
    DWORD done=0;
    BOOL ok=WriteFile(f,buf,DWORD(len),&done,nullptr);
    CloseHandle(f);
    if (ok && done==DWORD(len) && MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}

namespace {
constexpr wchar_t linkDescription[]=L"拾光 LumiSnap";
constexpr wchar_t trayArgument[]=L"--tray";
}

// Old copies may still be installed. Only the user's explicit switch-on
// request can move a recognized LumiSnap link to a different directory.
Autostart Portable::state() const {
    if(startupLink.empty()) return Autostart::Unavailable;
    DWORD attributes=GetFileAttributesW(startupLink.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES)
        return GetLastError()==ERROR_FILE_NOT_FOUND ? Autostart::Off : Autostart::Unavailable;
    if(attributes & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) return Autostart::Other;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))
        || FAILED(link.As(&file)) || FAILED(file->Load(startupLink.c_str(),STGM_READ))) return Autostart::Other;
    wchar_t target[MAX_PATH]{}, args[MAX_PATH]{}, description[MAX_PATH]{};
    if(link->GetPath(target,MAX_PATH,nullptr,SLGP_RAWPATH)!=S_OK ||
       FAILED(link->GetArguments(args,MAX_PATH)) || wcscmp(args,trayArgument)) return Autostart::Other;
    if(!_wcsicmp(target,exe.c_str())) return Autostart::On;
    const auto separator=wcsrchr(target,L'\\');
    if(!separator || _wcsicmp(separator+1,L"LumiSnap.exe") ||
       FAILED(link->GetDescription(description,MAX_PATH)) || wcscmp(description,linkDescription))
        return Autostart::Other;
    return Autostart::Relocated;
}

bool Portable::setStartup(bool enable) const {
    auto existing=state();
    if(enable && existing==Autostart::On) return true;
    if(!enable) return existing==Autostart::Off || (existing==Autostart::On && DeleteFileW(startupLink.c_str()));
    if((existing!=Autostart::Off && existing!=Autostart::Relocated) || exe.size()>=MAX_PATH) return false;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))
        || FAILED(link->SetPath(exe.c_str())) || FAILED(link->SetArguments(trayArgument))
        || FAILED(link->SetWorkingDirectory(directory.c_str())) || FAILED(link->SetDescription(linkDescription))
        || FAILED(link.As(&file)) || state()!=existing || FAILED(file->Save(startupLink.c_str(),TRUE))) return false;
    return state()==Autostart::On;
}
bool Portable::openFolder(HWND owner) const {
    if(!localFolder(captures,true))return false;
    return INT_PTR(ShellExecuteW(owner,L"open",captures.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32;
}
