// Standalone synthetic tests. No hardware, posture, or registry queries.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string_view>

namespace fake {
struct Device {
    DWORD kind;
    const wchar_t* path;
    DWORD keys;
    bool infoAvailable=true;
};
std::vector<Device> devices;
bool hotplug=false,rotationAvailable=true;
int laptopMode=0,touches=0;
AR_STATE rotation{};
int metric(int id) {
    if(id==SM_CONVERTIBLESLATEMODE)return laptopMode;
    if(id==SM_MAXIMUMTOUCHES)return touches;
    return 0;
}
BOOL autoRotation(AR_STATE* state) {
    if(!rotationAvailable)return FALSE;
    *state=rotation;
    return TRUE;
}
UINT list(RAWINPUTDEVICELIST* out,UINT* count,UINT size) {
    if(size!=sizeof(RAWINPUTDEVICELIST))return UINT(-1);
    if(!out) {*count=UINT(devices.size());return 0;}
    if(hotplug || *count<devices.size()) {
        hotplug=false;
        *count=UINT(devices.size());
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return UINT(-1);
    }
    for(size_t i=0;i<devices.size();++i)
        out[i]={reinterpret_cast<HANDLE>(i+1),devices[i].kind};
    return UINT(devices.size());
}
UINT info(HANDLE handle,UINT command,void* buffer,UINT* size) {
    const auto& device=devices[reinterpret_cast<size_t>(handle)-1];
    if(command==RIDI_DEVICEINFO) {
        auto meta=static_cast<RID_DEVICE_INFO*>(buffer);
        if(!device.infoAvailable || !meta || *size<sizeof(*meta) || meta->cbSize!=sizeof(*meta))
            return UINT(-1);
        meta->dwType=device.kind;
        meta->keyboard.dwNumberOfKeysTotal=device.keys;
        return sizeof(*meta);
    }
    if(command!=RIDI_DEVICENAME || !device.path)return UINT(-1);
    const UINT n=UINT(std::wstring_view(device.path).size()+1);
    if(!buffer) {*size=n;return 0;}
    if(*size<n)return UINT(-1);
    std::memcpy(buffer,device.path,n*sizeof(wchar_t));
    return n;
}
}

#define GetSystemMetrics fake::metric
#define GetAutoRotationState fake::autoRotation
#define GetRawInputDeviceList fake::list
#define GetRawInputDeviceInfoW fake::info
#include "keyboard.h"
#undef GetRawInputDeviceInfoW
#undef GetRawInputDeviceList
#undef GetAutoRotationState
#undef GetSystemMetrics

#define CHECK(expr) do {if(!(expr)){std::printf("Keyboard check failed at line %d: %s\n",__LINE__,#expr);return 1;}}while(0)
int main() {
    using keyboard::State;
    using keyboard::typingKeyboard;
    fake::laptopMode=1;
    fake::touches=10;
    CHECK(!keyboard::tablet());
    fake::laptopMode=0;
    fake::rotation=AR_LAPTOP;
    CHECK(!keyboard::tablet());
    fake::rotation=AR_DOCKED;
    CHECK(!keyboard::tablet());
    fake::touches=0;
    fake::rotation=AR_ENABLED;
    CHECK(keyboard::tablet());
    for(auto posture:{AR_NOSENSOR,AR_NOT_SUPPORTED}) {
        fake::rotation=posture;
        fake::touches=0;
        CHECK(!keyboard::tablet());
        fake::touches=10;
        CHECK(keyboard::tablet());
    }
    fake::rotationAvailable=false;
    CHECK(keyboard::tablet());
    fake::touches=0;
    CHECK(!keyboard::tablet());

    CHECK(!typingKeyboard(L"",104,false));
    for(bool slate:{false,true}) {
        CHECK(!typingKeyboard(LR"(\\?\HID#buttons)",25,slate));
        CHECK(!typingKeyboard(LR"(\\.\root#virtual)",104,slate));
        CHECK(!typingKeyboard(LR"(SWD\virtual)",104,slate));
        for(auto path:{LR"(\\?\HID#cover)",LR"(\??\usb#keyboard)",LR"(BTHENUM\keyboard)"})
            CHECK(typingKeyboard(path,26,slate));
    }
    for(auto path:{LR"(\\?\AcPi#internal)",LR"(I2C\internal)"}) {
        CHECK(typingKeyboard(path,104,false));
        CHECK(!typingKeyboard(path,104,true));
    }

    CHECK(keyboard::detect(false)==State::Absent);
    fake::devices={{RIM_TYPEKEYBOARD,L"HID#buttons",8},
                   {RIM_TYPEKEYBOARD,L"ROOT#virtual",104},
                   {RIM_TYPEKEYBOARD,L"SWD#virtual",104},
                   {RIM_TYPEMOUSE,nullptr,0},{RIM_TYPEHID,nullptr,0}};
    CHECK(keyboard::detect(false)==State::Absent);
    fake::devices.push_back({RIM_TYPEKEYBOARD,L"ACPI#internal",104});
    CHECK(keyboard::detect(false)==State::Present);
    CHECK(keyboard::detect(true)==State::Absent);
    fake::hotplug=true;
    fake::devices.push_back({RIM_TYPEKEYBOARD,L"HID#cover",78});
    CHECK(keyboard::detect(true)==State::Present && !fake::hotplug);
    fake::devices.pop_back();
    CHECK(keyboard::detect(true)==State::Absent);
    fake::devices.push_back({RIM_TYPEKEYBOARD,L"HID#keyboard",104,false});
    CHECK(keyboard::detect(true)==State::Unknown);
    fake::devices.back()={RIM_TYPEKEYBOARD,nullptr,104};
    CHECK(keyboard::detect(true)==State::Unknown);
    fake::devices.push_back({RIM_TYPEKEYBOARD,L"BTHENUM#keyboard",87});
    CHECK(keyboard::detect(true)==State::Present);
    std::puts("Keyboard posture, bus and capability filters, hotplug and metadata failures: PASS");
    return 0;
}
