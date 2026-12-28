// Exercise the same panel transitions with local event handles, no radios or photos.
#include "discovery.cpp"
#include <cassert>
#include <cstdio>
int main(){
    Panel p;
    p.hwnd=CreateWindowW(L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    assert(p.hwnd);
    p.path=L"switch-"+std::to_wstring(GetCurrentProcessId())+L".bin";
    p.saved=true;p.state=Online;
    for(unsigned i=0;i<3;i++){
        auto label=p.phones.nextName();auto& item=p.phones.items[p.phones.count++];
        item.record.key=generate();wcscpy_s(item.name,label.c_str());
    }
    p.helper=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    p.cancel=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    auto t=ticketNow();
    p.ticket=t;
    p.found(1,-t);
    assert(p.offer.index==1 && p.current==0 && p.state==Online);
    p.found(2,-t);
    assert(p.offer.index==1 && WaitForSingleObject(p.cancel,0)==WAIT_TIMEOUT);
    p.click(2);
    assert(!p.offer.time && WaitForSingleObject(p.cancel,0)==WAIT_TIMEOUT);
    p.found(1,-t);assert(!p.offer.time);
    p.found(1,-(t+1+directFlag));
    p.click(1);
    assert(p.next.index==1 && p.next.direct && p.next.time==t+1);
    assert(p.current==0 && WaitForSingleObject(p.cancel,0)==WAIT_OBJECT_0);
    p.found(2,-(t+1));assert(p.next.index==1);
    p.next={};p.resetLink(L"");
    p.phones.items[2].record.manual=1;
    p.found(2,-(t+2));assert(p.state==Request && p.current==2 && !p.helper);
    p.click(2);assert(p.state==Listening);
    assert(DeleteFileW(p.path.c_str()));
    p.halt();DestroyWindow(p.hwnd);
    puts("PASS switch prompt, reject, replay, confirm, competing request, per-phone manual mode");
}
