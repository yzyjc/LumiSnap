#pragma once
#include "frame.h"
#include <windows.h>
#include <memory>
#include <string>

std::shared_ptr<Frame> captureDesktop(std::wstring& error);
bool savePng(const Frame& frame, const std::wstring& folder, const std::wstring& prefix,
             std::wstring& filename, std::wstring& error);
bool copyImage(HWND owner, const Frame& frame, std::wstring& error);
