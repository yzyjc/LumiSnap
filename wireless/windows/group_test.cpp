#include "group.h"
#include "protocol.h"
#include <cstdio>
int main(){
    const auto start=GetTickCount64();
    winrt::init_apartment();
    WSADATA w{};WSAStartup(MAKEWORD(2,2),&w);
    try{
        linkwifi::Group g;
        std::string pass;
        for(auto b:discovery::generate()){char part[3];sprintf_s(part,"%02X",b);pass+=part;}
        printf("before start %llu ms\n",GetTickCount64()-start);
        g.start("DIRECT-LS-LumiSnap-Test",pass);
        printf("after start %llu ms\n",GetTickCount64()-start);
        for(int n=0;n<100;n++){
            Sleep(100);
            auto s=g.pub.Status();
            auto addr=g.address();
            printf("group status %d new private interface %d at %llu ms\n",int(s),int(addr!=0),GetTickCount64()-start);
            if(s==linkwifi::Status::Started && addr)return 0;
            if(s==linkwifi::Status::Aborted)return 2;
        }
    }catch(const winrt::hresult_error& e){printf("error %08x\n",unsigned(e.code().value));}
    return 1;
}
