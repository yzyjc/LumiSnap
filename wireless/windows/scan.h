#pragma once
#include "channel.h"
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Storage.Streams.h>
#include <mutex>
#include <memory>
#pragma comment(lib,"windowsapp.lib")

namespace discovery {
namespace ble=winrt::Windows::Devices::Bluetooth::Advertisement;
constexpr UINT Found=WM_APP+71,Stopped=Found+1;
// WinRT exposes generated UUIDs and manually appended raw sections differently.
template<typename Sink>
void identifiers(const ble::BluetoothLEAdvertisement& packet,Sink sink){
    for(auto const& uuid:packet.ServiceUuids())sink(static_cast<GUID>(uuid));
    for(auto const& section:packet.GetSectionsByType(7)){
        auto reader=winrt::Windows::Storage::Streams::DataReader::FromBuffer(section.Data());
        reader.ByteOrder(winrt::Windows::Storage::Streams::ByteOrder::LittleEndian);
        while(reader.UnconsumedBufferLength()>=16){
            GUID id{};
            for(int i=7;i>=0;--i)id.Data4[i]=reader.ReadByte();
            id.Data3=reader.ReadUInt16();
            id.Data2=reader.ReadUInt16();
            id.Data1=reader.ReadUInt32();
            sink(id);
        }
    }
}
struct Listener {
    Filter filter;
    Key key;
    HWND window{};
    unsigned generation=0,index=0;
    std::mutex mutex;
    long long reported=0,verified=0,lastRequest=0,requestTime=0;
    GUID requests[40]{};
    long long take(){
        std::lock_guard lock(mutex);
        return std::exchange(verified,0LL);
    }
    ~Listener(){SecureZeroMemory(key.data(),key.size());}
    void receive(GUID id){
        std::lock_guard lock(mutex);
        const auto value=filter.match(key,id,slot());
        if(value){
            if(value>reported && verified>=0 && PostMessageW(window,Found,generation,index))verified=reported=value;
            return;
        }
        // Negative time slots distinguish explicit requests from presence.
        auto now=ticketNow();
        if(requestTime!=now){
            for(int i=0;i<20;i++){
                requests[i]=token(key,-(now+i-13));
                requests[i+20]=token(key,-(now+i-13+directFlag));
            }
            requestTime=now;
        }
        for(int i=0;i<40;i++)if(IsEqualGUID(id,requests[i])){
            auto ticket=now+(i%20)-13;
            if(ticket>lastRequest && PostMessageW(window,Found,generation,index)){
                lastRequest=ticket;verified=-(ticket+(i>=20?directFlag:0));
            }
            break;
        }
    }
};
struct Listeners {
    Listener phones[maxPhones];
    unsigned count=0;
    void receive(GUID id){
        for(unsigned i=0;i<count;i++)phones[i].receive(id);
    }
};
struct Scan {
    std::shared_ptr<Listeners> active;
    ble::BluetoothLEAdvertisementWatcher watcher{nullptr};
    unsigned generation=0;
    void stop(){
        ++generation;active.reset();
        if(watcher)try{watcher.Stop();}catch(...){}
        watcher=nullptr;
    }
    ~Scan(){stop();}
    HRESULT error=S_OK;
    bool start(HWND window,const Record& rec){
        Phones one;one.items[0].record=rec;one.count=1;
        return start(window,one);
    }
    bool start(HWND window,const Phones& list){
        stop();
        try {
            auto ctx=std::make_shared<Listeners>();
            ctx->count=list.count;
            for(unsigned i=0;i<list.count;i++){
                auto& listener=ctx->phones[i];
                const auto& rec=list.items[i].record;
                listener.key=rec.key;listener.reported=rec.last;listener.lastRequest=rec.request;
                listener.generation=generation;listener.window=window;listener.index=i;
            }
            watcher=ble::BluetoothLEAdvertisementWatcher();
            watcher.ScanningMode(ble::BluetoothLEScanningMode::Passive);
            winrt::Windows::Storage::Streams::DataWriter marker;
            marker.WriteByte(0x4c);marker.WriteByte(0x53);
            watcher.AdvertisementFilter().BytePatterns().Append(
                ble::BluetoothLEAdvertisementBytePattern(0x07,0,marker.DetachBuffer()));
            watcher.Received([ctx,window,gen=generation](auto const&,ble::BluetoothLEAdvertisementReceivedEventArgs const& args) noexcept {
                try {
                    identifiers(args.Advertisement(),[&](GUID id){ctx->receive(id);});
                }catch(...){PostMessageW(window,Stopped,gen,1);}
            });
            watcher.Stopped([window,gen=generation](auto const&,auto const&) noexcept {
                PostMessageW(window,Stopped,gen,0);
            });
            active=ctx;
            watcher.Start();
            return true; // Start is asynchronous. Check status after dispatch.
        }catch(...){error=winrt::to_hresult();stop();return false;}
    }
};
}
