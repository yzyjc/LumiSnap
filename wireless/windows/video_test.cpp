#include <windows.h>
#include "avc.h"
#include <fstream>
#include <cassert>
int main(){
    CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    try{
        std::ifstream f("video.test",std::ios::binary);
        std::string data((std::istreambuf_iterator<char>(f)),{});
        linkwifi::AvcDecoder d;d.open(1920,1080);
        Frame frame;
        int got=0;
        std::string aud("\x00\x00\x00\x01\x09",5);
        size_t pos=data.find(aud);
        int i=0;
        while(pos!=std::string::npos){
            size_t next=data.find(aud,pos+5);
            size_t end=next==std::string::npos?data.size():next;
            bool ok=d.feed((BYTE*)data.data()+pos,DWORD(end-pos),i%4,frame);
            pos=next;
            if(!ok)continue;
            got++;
            assert(frame.width==(i%2?1080:1920));
            int w=frame.width,h=frame.height;
            int corners[]={0,w-1,w*h-1,w*(h-1)};
            assert((frame.pixels[corners[i%4]]&255)>220);
            assert((frame.pixels[corners[(i+2)%4]]&0xff0000)>0xe00000);
            ++i;
        }
        printf("decoded %d frames DXGI=%d\n",got,d.gpu);
        assert(got>=56 && d.gpu);
    }catch(HRESULT hr){printf("AVC error %08lx\n",hr);return 1;}
    CoUninitialize();
}