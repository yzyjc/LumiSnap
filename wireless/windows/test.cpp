#include "scan.h"
#include "pair_qr.h"
#include <cstdio>
#include <cassert>
#include <psapi.h>
using namespace discovery;
int main(int argc,char** argv){
    winrt::init_apartment();
    Record r;
    for(int i=0;i<16;i++)r.key[i]=BYTE(i);
    assert(tag(r.key,"phone",360000000,"fixture")=="6013ED1BA6FDE1011775367D8051918B37142948FE5609D374365AF4FB8CA44E");
    // Export only this fixed, public fixture for the Android decoder test.
    if(argc==2 && !strcmp(argv[1],"--fixture")){
        PairQr qr(r.key,1800000000);
        FILE* out=nullptr;assert(!fopen_s(&out,"fixture.y","wb"));
        for(int y=0;y<296;y++)for(int x=0;x<296;x++){
            int i=y/8-4,j=x/8-4;
            fputc(i>=0 && j>=0 && i<29 && j<29 && qr.black[i][j]?16:255,out);
        }
        fclose(out);
    }
    const GUID sample={0x7d6d4aeb,0xe48c,0x875d,{0x84,0xd5,0xe9,0x80,0x32,0xd7,0x53,0x4c}};
    Filter f;
    assert(f.match(r.key,sample,60000000)==60000000);
    assert(f.match(r.key,sample,60000001)==60000000);
    assert(!f.match(r.key,sample,60000002));
    Filter other;assert(!other.match(generate(),sample,60000000));
    auto window=CreateWindowW(L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    assert(window);
    Listener listener;
    listener.key=r.key;listener.window=window;
    auto uuid=token(r.key,slot());
    listener.receive(uuid);listener.receive(uuid);
    MSG msg;assert(PeekMessageW(&msg,window,Found,Found,PM_REMOVE));
    r.last=listener.take();
    assert(r.last!=0 && listener.take()==0);
    winrt::Windows::Storage::Streams::DataWriter wire;
    for(BYTE b:std::array<BYTE,16>{0x4c,0x53,0xd7,0x32,0x80,0xe9,0xd5,0x84,0x5d,0x87,0x8c,0xe4,0xeb,0x4a,0x6d,0x7d})wire.WriteByte(b);
    ble::BluetoothLEAdvertisement packet;
    packet.DataSections().Append(ble::BluetoothLEAdvertisementDataSection(7,wire.DetachBuffer()));
    bool parsed=false;
    identifiers(packet,[&](GUID id){if(IsEqualGUID(id,sample))parsed=true;});
    assert(parsed);
    ble::BluetoothLEAdvertisement typed;
    typed.ServiceUuids().Append(winrt::guid(sample));
    parsed=false;
    identifiers(typed,[&](GUID id){if(IsEqualGUID(id,sample))parsed=true;});
    assert(parsed);
    puts("PASS WinRT BLE UUID wire parsing");
    assert(!PeekMessageW(&msg,window,Found,Found,PM_REMOVE));
    auto ticket=ticketNow();
    listener.receive(token(r.key,-ticket));listener.receive(token(r.key,-ticket));
    assert(PeekMessageW(&msg,window,Found,Found,PM_REMOVE) && listener.take()==-ticket);
    listener.receive(token(r.key,-(ticket-30)));
    assert(!PeekMessageW(&msg,window,Found,Found,PM_REMOVE));
    listener.receive(token(r.key,-(ticket+1+directFlag)));
    assert(PeekMessageW(&msg,window,Found,Found,PM_REMOVE));
    assert(listener.take()==-(ticket+1+directFlag));
    listener.receive(token(r.key,-(ticket+1)));
    listener.receive(token(r.key,-(ticket+directFlag)));
    assert(!PeekMessageW(&msg,window,Found,Found,PM_REMOVE));
    listener.receive(token(r.key,-(ticket+2)));
    assert(PeekMessageW(&msg,window,Found,Found,PM_REMOVE) && listener.take()==-(ticket+2));
    puts("PASS authenticated direct-only request, shared replay guard, normal LAN request");
    puts("PASS request, stale ticket, duplicate and cross-platform MAC");
    const auto path=L"test-"+std::to_wstring(GetCurrentProcessId())+L".bin";
    Record restored;
    assert(restoreRecord(restored,(BYTE*)&r,24) && restored.key==r.key && !restored.manual && !restored.request);
    assert(!restoreRecord(restored,(BYTE*)&r,25));
    r.manual=1;
    assert(r.accept(ticket,ticket) && !r.accept(ticket,ticket));
    assert(store(path,r) && load(path,restored) && restored.key==r.key && restored.last==r.last);
    assert(restored.manual==1 && !restored.accept(ticket,ticket));
    assert(restored.accept(ticket+1,ticket+1));
    puts("PASS legacy pairing, saved policy and duplicate request after restart");
    Phones list;
    assert(load(path,list) && list.count==1 && list.items[0].record.key==r.key);
    assert(store(path,list) && load(path,restored));
    Listeners many;
    for(unsigned i=1;i<maxPhones;i++){
        auto label=list.nextName();auto& p=list.items[list.count++];
        p.record.key=generate();wcscpy_s(p.name,label.c_str());
    }
    many.count=list.count;
    for(unsigned i=0;i<many.count;i++){
        auto& item=many.phones[i];item.key=list.items[i].record.key;
        item.window=window;item.index=i;
    }
    for(unsigned i=0;i<many.count;i++){
        auto id=token(list.items[i].record.key,-ticket);
        many.receive(id);many.receive(id);
    }
    for(unsigned i=0;i<many.count;i++){
        assert(PeekMessageW(&msg,window,Found,Found,PM_REMOVE) && msg.lParam==i);
        assert(many.phones[i].take()==-ticket);
    }
    assert(!PeekMessageW(&msg,window,Found,Found,PM_REMOVE));
    auto last=list.items[7].record.key;
    wcscpy_s(list.items[7].name,L"备用机");
    list.erase(2);assert(list.count==7 && list.nextName()==L"手机 3");
    assert(store(path,list) && load(path,list) && list.items[6].record.key==last);
    assert(wcscmp(list.items[6].name,L"备用机")==0 && list.items[0].record.manual && !list.items[6].record.manual);
    list.items[2].record.key=last;
    assert(!restoreRecord(list,(const BYTE*)&list,sizeof(list)));
    puts("PASS legacy load, eight concurrent identities, removal, naming, isolation and duplicate rejection");
    assert(DeleteFileW(path.c_str()));
    puts("PASS token, clock window, foreign key, deduplication and DPAPI");
    if(argc==2 && !strcmp(argv[1],"--probe")){
        Scan s;
        r.key=generate();
        if(!s.start(window,r)){printf("Watcher start failed %08lx status %d\n",s.error,s.watcher?int(s.watcher.Status()):-1);return 2;}
        Sleep(2000);
        auto cpu=[](){FILETIME a,b,k,u;GetProcessTimes(GetCurrentProcess(),&a,&b,&k,&u);
            return ((uint64_t(k.dwHighDateTime)+u.dwHighDateTime)<<32)+k.dwLowDateTime+u.dwLowDateTime;};
        auto before=cpu();Sleep(10000);
        PROCESS_MEMORY_COUNTERS_EX m{};GetProcessMemoryInfo(GetCurrentProcess(),(PROCESS_MEMORY_COUNTERS*)&m,sizeof(m));
        bool active=s.watcher.Status()==ble::BluetoothLEAdvertisementWatcherStatus::Started;
        printf("active=%d WS=%.2f MiB private commit=%.2f MiB CPU=%.3f%% of one core\n",int(active),
            m.WorkingSetSize/1048576.,m.PrivateUsage/1048576.,(cpu()-before)/1000000.);
        if(!active)return 3;
    }
    DestroyWindow(window);
}
