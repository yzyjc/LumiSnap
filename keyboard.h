#pragma once
#include <windows.h>
#include <string_view>
#include <vector>
#include <new>

namespace keyboard {
enum class State { Absent, Present, Unknown };

// ConvertibleSlateMode describes posture. On a desktop without a posture
// sensor a zero metric alone does not imply a tablet.
inline bool tablet() {
    if(GetSystemMetrics(SM_CONVERTIBLESLATEMODE)!=0)return false;
    AR_STATE rotation{};
    if(GetAutoRotationState(&rotation)) {
        if(rotation & (AR_LAPTOP | AR_DOCKED))return false;
        if(!(rotation & (AR_NOT_SUPPORTED | AR_NOSENSOR)))return true;
    }
    return GetSystemMetrics(SM_MAXIMUMTOUCHES)>0;
}

// Filter by the Windows enumerator and keyboard capabilities. A handful
// of hardware buttons can expose a keyboard interface of their own.
inline bool typingKeyboard(std::wstring_view path,DWORD keys,bool slate) {
    if(keys<26 || path.empty())return false;
    if(path.substr(0,4)==L"\\\\?\\" || path.substr(0,4)==L"\\\\.\\" ||
       path.substr(0,4)==L"\\??\\")path.remove_prefix(4);
    auto bus=path.substr(0,path.find_first_of(L"#\\"));
    auto is=[&](std::wstring_view name) {
        return bus.size()==name.size() && CompareStringOrdinal(bus.data(),int(bus.size()),
            name.data(),int(name.size()),TRUE)==CSTR_EQUAL;
    };
    if(is(L"ROOT") || is(L"SWD"))return false;
    if(slate && (is(L"ACPI") || is(L"I2C")))return false;
    return true;
}

// Enumerate interface metadata only. No input registration, event or key reads.
inline State detect(bool slate) {
    constexpr UINT failure=UINT(-1);
    try {
        std::vector<RAWINPUTDEVICELIST> devices;
        std::vector<wchar_t> name;
        // A cover can be attached or detached between the two enumeration calls.
        for(int attempt=0;attempt<3;++attempt) {
            UINT count=0;
            if(GetRawInputDeviceList(nullptr,&count,sizeof(RAWINPUTDEVICELIST))==failure)
                return State::Unknown;
            if(!count)return State::Absent;
            devices.resize(count);
            const UINT got=GetRawInputDeviceList(devices.data(),&count,sizeof(RAWINPUTDEVICELIST));
            if(got==failure) {
                if(GetLastError()==ERROR_INSUFFICIENT_BUFFER)continue;
                return State::Unknown;
            }
            bool incomplete=false;
            for(UINT i=0;i<got;++i) {
                const auto& device=devices[i];
                if(device.dwType!=RIM_TYPEKEYBOARD)continue;
                RID_DEVICE_INFO meta{};
                UINT bytes=meta.cbSize=sizeof(meta);
                if(GetRawInputDeviceInfoW(device.hDevice,RIDI_DEVICEINFO,&meta,&bytes)==failure) {
                    incomplete=true;continue;
                }
                UINT chars=0; // RIDI_DEVICENAME takes a count of wchar_t units.
                if(GetRawInputDeviceInfoW(device.hDevice,RIDI_DEVICENAME,nullptr,&chars)==failure ||
                   !chars || chars>32768) {
                    incomplete=true;continue;
                }
                name.assign(size_t(chars)+1,L'\0');
                if(GetRawInputDeviceInfoW(device.hDevice,RIDI_DEVICENAME,name.data(),&chars)==failure ||
                   !name.front()) {
                    incomplete=true;continue;
                }
                if(typingKeyboard(name.data(),meta.keyboard.dwNumberOfKeysTotal,slate))return State::Present;
            }
            if(!incomplete)return State::Absent;
        }
    } catch(const std::bad_alloc&) {}
    return State::Unknown;
}
} // namespace keyboard
