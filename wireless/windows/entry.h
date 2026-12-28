#pragma once
#include <windows.h>
#include <string_view>

// These roles run in separate processes, all from the same portable image.
namespace wireless {
inline constexpr wchar_t discoveryArg[]=L"--discovery ";
inline constexpr wchar_t linkArg[]=L"--link ";
int discover(HINSTANCE instance,const wchar_t* args);
int connectPhone(const wchar_t* args);
}
