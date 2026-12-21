#include "camera.cpp"
#include <cassert>
#include <cstdio>
int main() {
    auto volatile reference = &Camera::start;
    (void)reference;
    Camera camera;
    assert(!camera.latest() && camera.error().empty() && camera.name().empty() && !camera.count());
    camera.stop();
    Format f{3,2,-16,0};
    uint32_t pixels[] = {4,5,6,0, 1,2,3,0};
    auto b = reinterpret_cast<const BYTE*>(pixels);
    Frame dst;
    auto run = [&](UINT32 rotation, std::vector<uint32_t> expect) {
        f.rotation = rotation;
        copyRows(f, b + 16, -16, b, sizeof(pixels), dst);
        for (auto& v : expect) v |= 0xff000000;
        assert(dst.pixels == expect);
    };
    run(0,{1,2,3,4,5,6});
    run(90,{4,1,5,2,6,3});
    run(180,{6,5,4,3,2,1});
    run(270,{3,6,2,5,1,4});
    // Same upright portrait target, seen from opposite sides of the tablet.
    // Mark all four corners so an upside-down or mirrored image fails.
    const uint32_t leftUp[]={2,4,6,1,3,5};
    const uint32_t rightUp[]={5,3,1,6,4,2};
    auto portrait=[&](int facing,unsigned display,const uint32_t* raw) {
        Format input{3,2,12,cameraAngle(facing,display,0)};
        auto top=reinterpret_cast<const BYTE*>(raw);
        copyRows(input,top,12,top,24,dst);
        assert(dst.width==2 && dst.height==3);
        for(unsigned i=0;i<6;++i) assert(dst.pixels[i]==0xff000001u+i);
    };
    portrait(1,90,rightUp);
    portrait(-1,90,leftUp);
    portrait(1,270,leftUp);
    portrait(-1,270,rightUp);
    for(int facing:{1,-1,0}) {
        run(cameraAngle(facing,0,0),{1,2,3,4,5,6});
        if(facing)run(cameraAngle(facing,180,0),{6,5,4,3,2,1});
        for(unsigned angle:{0u,90u,180u,270u}) {
            if(!facing)assert(cameraAngle(facing,angle,0)==0);
            assert(cameraAngle(facing,angle,90)==(cameraAngle(facing,angle,0)+90)%360);
        }
    }
    Job rotating(nullptr,0,0,true);
    rotating.facing=1;
    rotating.display=90;
    auto pending=std::make_shared<Frame>(Frame{2,2,{0xff000000,0xffaaaaaa,0xffeeeeee,0xffffffff}});
    rotating.publish(pending,10,0);
    assert(!rotating.frame && pending);
    puts("PASS display orientation, front/rear roll, external camera, manual correction and stale frame");
    try {
        copyRows(f, b + 16, -16, b, 27, dst);
        assert(false);
    } catch(HRESULT hr) { assert(hr == MF_E_BUFFERTOOSMALL); }
    // The first plane of NV12 and L8 are both one byte per pixel. Neither
    // trailing row padding nor chroma bytes should enter the grayscale image.
    {
        Format gray{3,2,4,0,1};
        const BYTE raw[]={0,127,255,34, 11,42,77,55, 80,90,100,110};
        auto pixel=[](uint32_t value){return 0xff000000u|value*0x010101u;};
        copyRows(gray,raw,4,raw,sizeof(raw),dst);
        assert(dst.width==3 && dst.height==2 && dst.pixels==std::vector<uint32_t>(
            {pixel(0),pixel(127),pixel(255),pixel(11),pixel(42),pixel(77)}));
        gray.rotation=90;
        copyRows(gray,raw+4,-4,raw,sizeof(raw),dst);
        assert(dst.width==2 && dst.height==3 && dst.pixels==std::vector<uint32_t>(
            {pixel(0),pixel(11),pixel(127),pixel(42),pixel(255),pixel(77)}));
        const BYTE gray16[]={16,0,42,127,20,255,0,0, 12,11,18,42,19,77,0,0};
        gray={3,2,8,0,2};
        copyRows(gray,gray16,8,gray16,sizeof(gray16),dst);
        assert(dst.pixels==std::vector<uint32_t>(
            {pixel(0),pixel(127),pixel(255),pixel(11),pixel(42),pixel(77)}));
        try {
            copyRows(gray,gray16,8,gray16,13,dst);
            assert(false);
        } catch(HRESULT hr) { assert(hr==MF_E_BUFFERTOOSMALL); }
        assert(describe(E_ACCESSDENIED,true).find(L"红外")!=std::wstring::npos);
        puts("PASS: IR L8/NV12 luma, L16, stride, bounds, rotation and errors.");
    }
    {
        auto gray=[](unsigned v){return 0xff000000u|v*0x010101u;};
        Frame noisy{640,360,std::vector<uint32_t>(640*360)};
        for (unsigned i=0;i<noisy.pixels.size();++i)
            noisy.pixels[i]=gray(14+i%5);
        noisy.pixels[2*640+2]=gray(255); // a hot pixel at a sampling point
        assert(!hasInfraredImage(noisy));
        auto dim=std::make_shared<Frame>(noisy);
        for (int y=0;y<360;++y) for (int x=0;x<640;++x)
            dim->pixels[y*640+x]=gray(x<480?2:14);
        assert(hasInfraredImage(*dim));
        Job job(nullptr,0,0,true);
        job.posted=true; // do not send any window messages in this test
        auto incoming=std::make_shared<Frame>(noisy);
        job.publish(incoming,0);
        assert(!job.frame && !job.holding);
        incoming=dim;
        job.publish(incoming,100);
        assert(job.frame==dim && !incoming);
        incoming=std::make_shared<Frame>(noisy);
        for (unsigned t=150;t<1100;t+=50) job.publish(incoming,t);
        assert(job.frame==dim && !job.holding);
        job.publish(incoming,1100);
        assert(job.frame==dim && job.holding);
        std::fill(incoming->pixels.begin(),incoming->pixels.end(),gray(98));
        job.publish(incoming,1200);
        assert(incoming==dim && job.frame!=dim && !job.holding);
        job.fail(E_ACCESSDENIED);
        assert(!job.frame && !job.holding);
        puts("PASS: IR near-black noise, hot pixel, dark detail, prolonged blank, recovery and failure.");
    }
    check(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    {
        MediaPlatform platform;
        platform.open();
        f.rotation = 0;
        for (BOOL bottomUp : { TRUE, FALSE }) {
            ComPtr<IMFMediaBuffer> buffer;
            check(MFCreate2DMediaBuffer(3,2, MFVideoFormat_RGB32.Data1,bottomUp, &buffer));
            ComPtr<IMF2DBuffer> image;
            check(buffer.As(&image));
            LONG pitch = 0;
            BYTE* row = nullptr;
            check(image->Lock2D(&row,&pitch));
            memcpy(row,b+16,12);
            memcpy(row+pitch,b,12);
            check(image->Unlock2D());
            ComPtr<IMFSample> sample;
            check(MFCreateSample(&sample));
            check(sample->AddBuffer(buffer.Get()));
            unpack(f,sample.Get(),dst);
            for (unsigned i=0;i!=6;i++) assert(dst.pixels[i]==(0xff000000u+i+1));
        }
        ComPtr<IMFMediaBuffer> buffer;
        check(MFCreateMemoryBuffer(sizeof(pixels),&buffer));
        BYTE* row = nullptr;
        check(buffer->Lock(&row,nullptr,nullptr));
        memcpy(row,b,sizeof(pixels));
        check(buffer->SetCurrentLength(sizeof(pixels)));
        check(buffer->Unlock());
        ComPtr<IMFSample> sample;
        check(MFCreateSample(&sample));
        check(sample->AddBuffer(buffer.Get()));
        unpack(f,sample.Get(),dst);
        for (unsigned i=0;i!=6;i++) assert(dst.pixels[i]==(0xff000000u+i+1));
    }
    CoUninitialize();
    printf("PASS: MF Startup, positive/negative stride, aligned 2D and 1D MF Sample.\n");
    printf("PASS: idle camera, negative stride, padded rows, rotation and truncated buffer checks.\n");
}


