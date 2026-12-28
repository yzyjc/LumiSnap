#pragma once
#include "protocol.h"
namespace discovery {
inline std::string hex(const BYTE* data,size_t n){
    const char digits[]="0123456789ABCDEF";
    std::string out;out.reserve(2*n);
    for(size_t i=0;i<n;++i){out+=digits[data[i]>>4];out+=digits[data[i]&15];}
    return out;
}
inline std::string macBytes(const Key& key,const std::string& label,long long ticket,const std::string& context=""){
    auto msg="LumiSnap/direct/v1/"+label+"/"+std::to_string(ticket)+"/"+context;
    BYTE digest[32];
    if(BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE,const_cast<BYTE*>(key.data()),16,
        reinterpret_cast<BYTE*>(msg.data()),ULONG(msg.size()),digest,32)<0)throw std::runtime_error("hmac");
    std::string out((char*)digest,32);
    SecureZeroMemory(digest,sizeof(digest));return out;
}
inline std::string tag(const Key& key,const std::string& label,long long ticket,const std::string& context=""){
    auto bytes=macBytes(key,label,ticket,context);
    return hex((const BYTE*)bytes.data(),bytes.size());
}
inline bool equalTag(const std::string& a,const std::string& b){
    if(a.size()!=b.size())return false;
    volatile int diff=0;
    for(size_t i=0;i<a.size();i++)diff=diff|(a[i]^b[i]);
    return !diff;
}
// A separate authenticated BLE token domain means "skip LAN". Both
// variants share a single replay counter and the same handshake format.
constexpr long long directFlag=1LL<<40;
inline long long ticketNow(){return std::time(nullptr)/5;}
constexpr UINT progressMessage=WM_APP+85;
}
