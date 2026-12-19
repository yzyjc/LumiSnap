#pragma once
#include <windows.h>
#include <string>

// A user may be able to write in these two subdirectories but not their parent.
// Never follow a junction or symlink that redirects application data elsewhere.
inline bool localFolder(const std::wstring& path,bool create) {
    const auto attr=GetFileAttributesW(path.c_str());
    if(attr!=INVALID_FILE_ATTRIBUTES)
        return (attr&FILE_ATTRIBUTE_DIRECTORY) && !(attr&FILE_ATTRIBUTE_REPARSE_POINT);
    if(!create || GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
    if(!CreateDirectoryW(path.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)return false;
    return localFolder(path,false);
}
