#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <array>
#include <string>
#include <ctime>
#include <stdexcept>
#pragma comment(lib,"bcrypt.lib")
#pragma comment(lib,"crypt32.lib")

namespace discovery {
using Key=std::array<BYTE,16>;
struct Record {
    Key key{};
    long long last=0,request=0,manual=0;
    bool accept(long long t,long long now){
        if(t<=request || t<now-13 || t>now+6)return false;
        request=t;return true;
    }
};
inline bool restoreRecord(Record& rec,const BYTE* data,size_t size){
    if(size!=sizeof(Record) && size!=offsetof(Record,request))return false;
    rec={};memcpy(&rec,data,size);return true;
}
inline long long slot(){return std::time(nullptr)/30;}
inline Key generate(){
    Key key;
    if(BCryptGenRandom(nullptr,key.data(),16,BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("rng");
    return key;
}
inline GUID token(const Key& key,long long when){
    const auto payload="LumiSnap/ble/v1/"+std::to_string(when);
    BYTE out[32];
    if(BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE,const_cast<BYTE*>(key.data()),16,
        (BYTE*)payload.data(),ULONG(payload.size()),out,32)<0)throw std::runtime_error("hmac");
    GUID id{};
    // Android UUID uses network byte order. WinRT already parses the LE wire UUID.
    for(int i=0;i<4;i++)id.Data1=(id.Data1<<8)|out[i];
    id.Data2=WORD(out[4]*256+out[5]);id.Data3=WORD(out[6]*256+out[7]);
    memcpy(id.Data4,out+8,6);id.Data4[6]=0x53;id.Data4[7]=0x4c;
    SecureZeroMemory(out,sizeof(out));
    return id;
}
struct Filter {
    GUID expected[3]{};
    long long epoch=-1;
    long long match(const Key& key,GUID id,long long now){
        if(epoch!=now){
            for(int i=0;i<3;i++)expected[i]=token(key,now+i-1);
            epoch=now;
        }
        for(int i=0;i<3;i++)if(IsEqualGUID(expected[i],id))return now+i-1;
        return 0;
    }
};
inline bool store(const std::wstring& path,const Record& rec){
    DATA_BLOB plain{sizeof(rec),(BYTE*)&rec},cipher{};
    if(!CryptProtectData(&plain,L"LumiSnap BLE v1",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&cipher))return false;
    auto tmp=path+L".new";
    HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    DWORD size=0;
    bool ok=f!=INVALID_HANDLE_VALUE && WriteFile(f,cipher.pbData,cipher.cbData,&size,nullptr) && size==cipher.cbData && FlushFileBuffers(f);
    if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);
    LocalFree(cipher.pbData);
    if(ok && MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
    DeleteFileW(tmp.c_str());return false;
}
inline bool load(const std::wstring& path,Record& rec){
    HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE)return false;
    BYTE buf[4096];DWORD n=0;
    bool ok=ReadFile(f,buf,sizeof(buf),&n,nullptr) && n && n<sizeof(buf);
    CloseHandle(f);
    DATA_BLOB cipher{n,buf},plain{};
    if(!ok || !CryptUnprotectData(&cipher,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&plain))return false;
    ok=restoreRecord(rec,plain.pbData,plain.cbData);
    SecureZeroMemory(plain.pbData,plain.cbData);LocalFree(plain.pbData);
    return ok;
}
}
