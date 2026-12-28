#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Devices.WiFiDirect.h>
#include <winrt/Windows.Security.Credentials.h>
#include <string>
#include <vector>
#include <set>
#pragma comment(lib,"windowsapp.lib")
#pragma comment(lib,"iphlpapi.lib")
#pragma comment(lib,"ws2_32.lib")
namespace linkwifi {
namespace wifi=winrt::Windows::Devices::WiFiDirect;
using Status=wifi::WiFiDirectAdvertisementPublisherStatus;
using Addresses=std::set<ULONG>;
inline Addresses interfaces(ULONG* mask=nullptr){
    ULONG size=16384;
    std::vector<BYTE> buffer(size);
    auto list=[&]{return reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());};
    auto read=[&]{return GetAdaptersAddresses(AF_INET,GAA_FLAG_INCLUDE_ALL_INTERFACES | (mask?GAA_FLAG_INCLUDE_GATEWAYS:0),nullptr,list(),&size);};
    auto result=read();
    if(result==ERROR_BUFFER_OVERFLOW){buffer.resize(size);result=read();}
    if(result!=NO_ERROR)throw std::runtime_error("adapter");
    Addresses found;
    for(auto a=list();a;a=a->Next){
        if(a->OperStatus!=IfOperStatusUp || (a->IfType!=IF_TYPE_IEEE80211 && (!mask || a->IfType!=IF_TYPE_ETHERNET_CSMACD)))continue;
        for(auto p=a->FirstUnicastAddress;p;p=p->Next){
            ULONG ip=reinterpret_cast<sockaddr_in*>(p->Address.lpSockaddr)->sin_addr.s_addr;
            auto addr=ntohl(ip);
            if((addr>>16)==0xc0a8 || (addr>>24)==10 || (addr>>20)==0xac1){
                if(mask){
                    if(p->OnLinkPrefixLength<16 || p->OnLinkPrefixLength>30 || !a->FirstGatewayAddress)continue;
                    *mask=htonl(0xffffffffu<<(32-p->OnLinkPrefixLength));
                    return {ip};
                }
                found.insert(ip);
            }
        }
    }
    return found;
}
struct Group{
    wifi::WiFiDirectAdvertisementPublisher pub;
    Addresses before;
    void start(std::string name,std::string password){
        before=interfaces();
        auto a=pub.Advertisement();
        a.IsAutonomousGroupOwnerEnabled(true);
        auto legacy=a.LegacySettings();
        legacy.IsEnabled(true);
        legacy.Ssid(winrt::to_hstring(name));
        winrt::Windows::Security::Credentials::PasswordCredential credential;
        credential.Password(winrt::to_hstring(password));
        legacy.Passphrase(credential);
        pub.Start();
    }
    ULONG address(){
        for(auto ip:interfaces())if(!before.count(ip) && (ntohl(ip)&255)==1)return ip;
        return 0;
    }
    ~Group(){try{pub.Stop();}catch(...){}}
};
}
