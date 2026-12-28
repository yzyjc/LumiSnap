#include "group.h"
#include "entry.h"
#include "photo.h"
#include "preview.h"
#include <cstdio>
using namespace discovery;
namespace {
struct Socket{
    SOCKET fd=INVALID_SOCKET;
    ~Socket(){if(fd!=INVALID_SOCKET)closesocket(fd);}
    bool sendAll(const std::string& s){
        for(int i=0;i<int(s.size());){
            int n=send(fd,s.data()+i,int(s.size())-i,0);
            if(n<=0)return false;i+=n;
        }
        return true;
    }
    std::string take(int count){
        std::string s(count,0);
        const auto until=GetTickCount64()+5000;
        for(int i=0;i<count;){
            int n=recv(fd,s.data()+i,count-i,0);
            if(n<=0 || GetTickCount64()>until)return {};
            i+=n;
        }
        return s;
    }
};
bool authenticate(Socket& peer,const Key& key,long long ticket,std::string& context){
    auto random=generate();
    auto challenge=hex(random.data(),random.size());
    if(!peer.sendAll(challenge))return false;
    auto reply=peer.take(96);
    if(reply.size()!=96)return false;
    context=challenge+reply.substr(0,32);
    if(!equalTag(tag(key,"phone",ticket,context),reply.substr(32)))return false;
    return peer.sendAll(tag(key,"pc",ticket,context)) &&
        equalTag(peer.take(64),tag(key,"ready",ticket,context));
}
int run(HWND panel,HANDLE parent,HANDLE cancel,long long ticket,unsigned index){
    auto alive=[&](DWORD ms){
        HANDLE events[]={parent,cancel};
        return WaitForMultipleObjects(2,events,FALSE,ms)==WAIT_TIMEOUT;
    };
    auto report=[&](int n){PostMessageW(panel,progressMessage,GetCurrentProcessId(),n);};
    wchar_t path[MAX_PATH]{};
    if(GetModuleFileNameW(nullptr,path,MAX_PATH)>=MAX_PATH)return 1;
    auto directory=std::wstring(path).substr(0,std::wstring(path).find_last_of(L'\\'));
    Phones list;
    if(!load(directory+L"\\Data\\Discovery.bin",list) || index>=list.count)return 1;
    const auto rec=list.items[index].record;
    SecureZeroMemory(list.items,sizeof(list.items));
    const bool directOnly=ticket>=directFlag;
    if(directOnly)ticket-=directFlag;
    if(ticket!=rec.request || ticket<ticketNow()-14 || ticket>ticketNow()+6)return 2;
    // Only probe the current private network during an authenticated BLE request.
    auto serve=[&](ULONG ip,ULONG mask,linkwifi::Group* direct)->int{
        Socket server{socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)};
        sockaddr_in sa{};sa.sin_family=AF_INET;sa.sin_port=htons(47731);sa.sin_addr.s_addr=ip;
        BOOL exclusive=TRUE;
        if(setsockopt(server.fd,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,(char*)&exclusive,sizeof(exclusive)) ||
           bind(server.fd,(sockaddr*)&sa,sizeof(sa)) || listen(server.fd,1))return 4;
        Socket beacon;
        sockaddr_in dest=sa;
        std::string invitation;
        if(direct)report(1);
        else{
            beacon.fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
            auto local=sa;local.sin_port=0;
            if(setsockopt(beacon.fd,SOL_SOCKET,SO_BROADCAST,(char*)&exclusive,sizeof(exclusive)) ||
                bind(beacon.fd,(sockaddr*)&local,sizeof(local)))return 5;
            dest.sin_port=htons(47732);dest.sin_addr.s_addr=ip|~mask;
            invitation=tag(rec.key,"lan",ticket,std::to_string(ntohl(ip)));
        }
        auto deadline=GetTickCount64()+(direct?65000:1100);
        while(alive(0) && GetTickCount64()<deadline){
            if(direct && direct->pub.Status()!=linkwifi::Status::Started)return 3;
            if(!direct)sendto(beacon.fd,invitation.data(),int(invitation.size()),0,(sockaddr*)&dest,sizeof(dest));
            fd_set rf;FD_ZERO(&rf);FD_SET(server.fd,&rf);timeval timeout{0,250000};
            int selected=select(0,&rf,nullptr,nullptr,&timeout);
            if(selected<0)return 4;
            if(!selected)continue;
            sockaddr_in remote{};int peerSize=sizeof(remote);
            Socket peer{accept(server.fd,(sockaddr*)&remote,&peerSize)};
            if(peer.fd==INVALID_SOCKET || ((remote.sin_addr.s_addr^ip)&mask)!=0)continue;
            DWORD ms=direct?4000:1200;
            if(setsockopt(peer.fd,SOL_SOCKET,SO_RCVTIMEO,(char*)&ms,sizeof(ms)) ||
               setsockopt(peer.fd,SOL_SOCKET,SO_SNDTIMEO,(char*)&ms,sizeof(ms)))continue;
            std::string context;
            if(!authenticate(peer,rec.key,ticket,context))continue;
            ms=4000;
            setsockopt(peer.fd,SOL_SOCKET,SO_RCVTIMEO,(char*)&ms,sizeof(ms));
            setsockopt(peer.fd,SOL_SOCKET,SO_SNDTIMEO,(char*)&ms,sizeof(ms));
            report(2);
            auto secret=macBytes(rec.key,"photo",ticket,context);
            auto liveKey=macBytes(rec.key,"preview",ticket,context);
            linkwifi::Preview preview;
            bool parked=false;
            ULONG count=0;
            auto last=GetTickCount64();
            while(alive(0)){
                // An idle Android client can be scheduled much less often in the background.
                // Wait only for the first byte here, preserving short partial-packet timeouts.
                {
                    if(preview.window)preview.pump();
                    fd_set readSet;FD_ZERO(&readSet);FD_SET(peer.fd,&readSet);
                    if(parked)FD_SET(server.fd,&readSet);
                    timeval wait{0,preview.window?20000L:500000L};
                    int ready=select(0,&readSet,nullptr,nullptr,&wait);
                    if(ready<0 || (!ready && GetTickCount64()-last>(preview.window?10000u:90000u)))break;
                    if(!ready)continue;
                    // During sleep the old TCP peer can go silent without a FIN.
                    // The next socket still needs a fresh mutual handshake.
                    if(parked && FD_ISSET(server.fd,&readSet) && !FD_ISSET(peer.fd,&readSet))break;
                }
                auto kind=peer.take(1);
                last=GetTickCount64();
                if(kind=="?"){if(!peer.sendAll("!"))break;continue;}
                bool live=kind=="V";
                if(!live && kind!="J")break;
                auto header=peer.take(4);
                if(header.size()!=4)break;
                ULONG size=0;memcpy(&size,header.data(),4);size=ntohl(size);
                if(size<=16 || size>(live?2048u*1024:32u*1024*1024)+16)break;
                auto jpg=peer.take(int(size));
                if(jpg.size()!=size || !linkwifi::decrypt(jpg,live?liveKey:secret,++count) || !alive(0))break;
                parked=direct && live && jpg.size()==1 && jpg[0]==2;
                if(parked)preview.stop();
                bool shown=parked || (live?preview.show(jpg):linkwifi::editPhoto(path,directory,jpg));
                last=GetTickCount64();
                const char* status=parked?"parked":live?preview.receipt(shown):(shown?"opened":"failed");
                SecureZeroMemory(jpg.data(),jpg.size());
                if(!peer.sendAll(tag(rec.key,status,ticket,context+std::to_string(count))))break;
            }
            SecureZeroMemory(liveKey.data(),liveKey.size());
            SecureZeroMemory(secret.data(),secret.size());
            if(parked && alive(0)){
                deadline=GetTickCount64()+65000;
                continue;
            }
            return 0;
        }
        return 5;
    };
    if(!directOnly){
        ULONG mask=0;
        auto lan=linkwifi::interfaces(&mask);
        if(!lan.empty() && serve(*lan.begin(),mask,nullptr)==0)return 0;
    }
    if(!alive(0))return 0;
    linkwifi::Group group;
    group.start("DIRECT-LS-"+tag(rec.key,"ssid",ticket).substr(0,12),tag(rec.key,"wifi",ticket).substr(0,32));
    for(int i=0;i<50 && alive(200);i++){
        if(group.pub.Status()==linkwifi::Status::Aborted)return 3;
        if(group.pub.Status()==linkwifi::Status::Started){
            auto ip=group.address();
            if(ip)return serve(ip,htonl(0xffffff00u),&group);
        }
    }
    return 3;
}
}
int wireless::connectPhone(const wchar_t* args){
    unsigned long pid;unsigned long long window;long long ticket;
    unsigned index;
    if(swscanf_s(args,L"%lu %llu %lld %u",&pid,&window,&ticket,&index)!=4)return 1;
    DWORD check=0;auto panel=reinterpret_cast<HWND>(window);
    GetWindowThreadProcessId(panel,&check);if(check!=pid)return 1;
    auto parent=OpenProcess(SYNCHRONIZE,FALSE,pid);
    auto cancel=OpenEventW(SYNCHRONIZE,FALSE,(L"Local\\LumiSnap.Disconnect."+std::to_wstring(pid)).c_str());
    if(!parent || !cancel)return 1;
    try{
        winrt::init_apartment();
        WSADATA w{};if(WSAStartup(MAKEWORD(2,2),&w))return 4;
        int code=run(panel,parent,cancel,ticket,index);
        WSACleanup();return code;
    }catch(...){return 3;}
}
