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
constexpr unsigned maxPhones=8;
struct Phone {
    Record record{};
    wchar_t name[25]{};
};
struct PhoneData {
    unsigned version=1,count=0;
    Phone items[maxPhones]{};

    void erase(unsigned i){
        if(i>=count)return;
        for(;i+1<count;i++)items[i]=items[i+1];
        items[--count]={};
    }
    std::wstring nextName()const{
        for(unsigned n=1;;n++){
            auto name=L"手机 "+std::to_wstring(n);
            unsigned i=0;
            while(i<count && name!=items[i].name)i++;
            if(i==count)return name;
        }
    }
};
struct Phones:PhoneData {
    ~Phones(){SecureZeroMemory(items,sizeof(items));}
};
static_assert(sizeof(Phones)==sizeof(PhoneData));
inline bool restoreRecord(Phones& phones,const BYTE* data,size_t size){
    if(size==sizeof(Phones)){
        Phones tmp;
        memcpy(static_cast<PhoneData*>(&tmp),data,size);
        if(tmp.version!=1 || !tmp.count || tmp.count>maxPhones)return false;
        for(unsigned i=0;i<tmp.count;i++){
            auto& p=tmp.items[i];
            if(!p.name[0] || p.name[24])return false;
            for(unsigned j=0;j<i;j++)if(tmp.items[j].record.key==p.record.key)return false;
        }
        phones=tmp;return true;
    }
    Record legacy;
    if(!restoreRecord(legacy,data,size))return false;
    phones=Phones{};phones.count=1;
    phones.items[0].record=legacy;
    wcscpy_s(phones.items[0].name,L"手机 1");
    SecureZeroMemory(&legacy,sizeof(legacy));
    return true;
}
template<typename T>
inline bool store(const std::wstring& path,const T& rec){
    DATA_BLOB plain{sizeof(T),(BYTE*)&rec},cipher{};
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
// Keep a lone default pairing readable by Preview 9 until extra metadata is needed.
inline bool store(const std::wstring& path,const Phones& phones){
    if(!phones.count || phones.count>maxPhones)return false;
    if(phones.count==1 && wcscmp(phones.items[0].name,L"手机 1")==0)
        return store(path,phones.items[0].record);
    return store<PhoneData>(path,phones);
}
template<typename T>
inline bool load(const std::wstring& path,T& rec){
    HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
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
