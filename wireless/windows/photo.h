#pragma once
#include "channel.h"
namespace linkwifi {
struct Handle {
    HANDLE h{};
    ~Handle(){if(h)CloseHandle(h);}
};
inline bool editPhoto(const std::wstring& directory,const std::string& jpg){
    if(jpg.size()<4 || (BYTE)jpg[0]!=255 || (BYTE)jpg[1]!=216)return false;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle data{CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,DWORD(jpg.size()),nullptr)};
    Handle ready{CreateEventW(&sa,TRUE,FALSE,nullptr)};
    if(!data.h || !ready.h)return false;
    auto view=MapViewOfFile(data.h,FILE_MAP_WRITE,0,0,jpg.size());
    if(!view)return false;
    memcpy(view,jpg.data(),jpg.size());UnmapViewOfFile(view);
    auto exe=directory+L"\\LumiSnap.exe";
    auto cmd=L"\""+exe+L"\" --mobile "+std::to_wstring((UINT_PTR)data.h)+L" "+
        std::to_wstring(jpg.size())+L" "+std::to_wstring((UINT_PTR)ready.h);
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,0,nullptr,directory.c_str(),&si,&pi))return false;
    CloseHandle(pi.hThread);
    Handle child{pi.hProcess};
    HANDLE waits[]={ready.h,child.h};
    return WaitForMultipleObjects(2,waits,FALSE,10000)==WAIT_OBJECT_0;
}
// One fresh session key per handshake. The receiver constructs the next IV
// locally, so reordered or replayed photographs fail authentication.
inline bool decrypt(std::string& bytes,const std::string& secret,ULONG sequence){
    if(bytes.size()<=16 || secret.size()<32 || !sequence)return false;
    BCRYPT_ALG_HANDLE alg=nullptr;
    BCRYPT_KEY_HANDLE key=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_AES_ALGORITHM,nullptr,0)<0)return false;
    bool ok=false;
    if(BCryptSetProperty(alg,BCRYPT_CHAINING_MODE,(PUCHAR)BCRYPT_CHAIN_MODE_GCM,sizeof(BCRYPT_CHAIN_MODE_GCM),0)>=0 &&
        BCryptGenerateSymmetricKey(alg,&key,nullptr,0,(PUCHAR)secret.data(),32,0)>=0){
        BYTE iv[12]{};
        for(int i=0;i<4;i++)iv[11-i]=BYTE(sequence>>(8*i));
        ULONG length=ULONG(bytes.size()-16),written=0;
        auto data=(PUCHAR)bytes.data();
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce=iv;info.cbNonce=12;info.pbTag=data+length;info.cbTag=16;
        ok=BCryptDecrypt(key,data,length,&info,nullptr,0,data,length,&written,0)>=0 && written==length;
        if(ok)bytes.resize(length);
        BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(alg,0);return ok;
}
}
