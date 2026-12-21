#include "camera.h"
#ifndef LUMI_TEST
#include "ir_support.h"
#include <winrt/Windows.Devices.Enumeration.h>
#endif
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <ks.h>
#include <wrl.h>
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "delayimp.lib")

namespace {
using namespace Microsoft::WRL;
// copyRows rotates pixels clockwise. The rear stream follows the display
// angle; the unmirrored front stream (including front IR) sees opposite roll.
unsigned cameraAngle(int facing,unsigned display,unsigned manual) {
    return (manual+(facing>0?360-display:facing<0?display:0))%360;
}
int cameraFacing(IMFActivate* selected) {
#ifndef LUMI_TEST
    using namespace winrt::Windows::Devices::Enumeration;
    wchar_t link[2048]{};
    if(SUCCEEDED(selected->GetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
                                     link,ARRAYSIZE(link),nullptr))) {
        try {
            auto device=DeviceInformation::CreateFromIdAsync(link).get();
            if(device)if(auto location=device.EnclosureLocation()) {
                if(location.Panel()==Panel::Front)return 1;
                if(location.Panel()==Panel::Back)return -1;
            }
        } catch (...) {}
    }
#else
    (void)selected;
#endif
    return 0;
}
constexpr DWORD video = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

void check(HRESULT result) {
    if (FAILED(result)) throw result;
}

std::wstring describe(HRESULT hr, bool infrared) {
    if (infrared) {
        if (hr == MF_E_NO_CAPTURE_DEVICES_AVAILABLE)
            return L"此设备未提供可用的红外视频流，请切回彩色或切换设备";
        if (hr == E_ACCESSDENIED)
            return L"Windows 或驱动未允许访问红外摄像头，可切回彩色";
        if (hr == MF_E_INVALIDMEDIATYPE)
            return L"红外画面格式不受支持，可切回彩色";
    }
    switch (hr) {
    case E_ACCESSDENIED: return L"请在 Windows 隐私设置中允许桌面应用访问相机";
    case HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND): return L"缺少 Windows 媒体功能包";
    case MF_E_NO_CAPTURE_DEVICES_AVAILABLE: return L"未找到摄像头，请检查设备连接";
    case MF_E_INVALIDMEDIATYPE: return L"摄像头输出格式不受支持";
    case MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED: return L"摄像头已断开，请重新连接";
    case MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED:
    case MF_E_VIDEO_DEVICE_LOCKED:
    case HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION): return L"摄像头正被其他应用占用";
    case HRESULT_FROM_WIN32(ERROR_TIMEOUT): return L"摄像头无响应，请检查设备或占用情况";
    default:
        wchar_t text[64]{};
        swprintf_s(text, L"无法使用摄像头，请检查权限或占用情况（%08X）", unsigned(hr));
        return text;
    }
}

// Delay-load makes the rest of the app usable on systems without Media
// Foundation. Check the system copies before calling any delay imports.
struct MediaPlatform {
    HMODULE modules[3] = {};
    bool ready = false;
    void open() {
        const wchar_t* names[] = {L"mfplat.dll", L"mf.dll", L"mfreadwrite.dll"};
        for (int i = 0; i != 3; ++i) {
            modules[i] = LoadLibraryExW(names[i], nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!modules[i]) check(HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND));
        }
        check(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET));
        ready = true;
    }
    ~MediaPlatform() {
        if (ready) MFShutdown();
        for (auto m : modules) if (m) FreeLibrary(m);
    }
};

struct Devices {
    IMFActivate** items = nullptr;
    UINT32 size = 0;
    ~Devices() {
        if (items) {
            for (UINT32 i = 0; i < size; ++i) items[i]->Release();
            CoTaskMemFree(items);
        }
    }
};

struct Source {
    ComPtr<IMFMediaSource> device;
    ~Source() { if (device) device->Shutdown(); }
};

// Only one outstanding ReadSample. SetEvent hands the sample to the worker.
// A late callback owns its data and has no pointers to the UI or camera job.
struct Callback final : RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFSourceReaderCallback> {
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ComPtr<IMFSample> sample;
    HRESULT status = S_OK;
    DWORD flags = 0;
    ~Callback() { if (ready) CloseHandle(ready); }

    STDMETHODIMP OnReadSample(HRESULT result, DWORD, DWORD events, LONGLONG, IMFSample* in) override {
        status = result;
        flags = events;
        sample = in;
        SetEvent(ready);
        return S_OK;
    }
    STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }
};

struct Format {
    UINT32 width = 0, height = 0;
    LONG stride = 0;
    UINT32 rotation = 0;
    UINT32 bytes = 4;

    void read(IMFSourceReader* reader, DWORD stream, bool infrared) {
        ComPtr<IMFMediaType> type;
        check(reader->GetCurrentMediaType(stream, &type));
        GUID subtype{};
        check(type->GetGUID(MF_MT_SUBTYPE, &subtype));
        check(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height));
        if (!width || !height || width > 8192 || height > 8192 ||
            uint64_t(width) * height > 16777216) check(MF_E_INVALIDMEDIATYPE);
        if (!infrared && subtype==MFVideoFormat_RGB32) bytes=4;
        else if (infrared && (subtype==MFVideoFormat_L8 || subtype==MFVideoFormat_NV12)) bytes=1;
        else if (infrared && subtype==MFVideoFormat_L16) bytes=2;
        else check(MF_E_INVALIDMEDIATYPE);
        const LONG row=LONG(width*bytes);
        stride = LONG(MFGetAttributeUINT32(type.Get(), MF_MT_DEFAULT_STRIDE, UINT32(infrared?row:-row)));
        if (!stride) stride=infrared?row:-row;
        rotation = MFGetAttributeUINT32(type.Get(), MF_MT_VIDEO_ROTATION, 0);
    }
};

// A sensor device may have independent color, depth and IR pins. Use the
// driver's stream type, never the device's label or a hard-coded USB ID.
DWORD infraredStream(IMFMediaSource* device) {
    ComPtr<IMFPresentationDescriptor> presentation;
    check(device->CreatePresentationDescriptor(&presentation));
    DWORD count=0;
    check(presentation->GetStreamDescriptorCount(&count));
    ComPtr<IMFMediaSourceEx> extended;
    device->QueryInterface(IID_PPV_ARGS(&extended));
    for (DWORD i=0;i<count;++i) {
        ComPtr<IMFStreamDescriptor> stream;
        BOOL selected=FALSE;
        if (FAILED(presentation->GetStreamDescriptorByIndex(i,&selected,&stream))) continue;
        auto kind=MFGetAttributeUINT32(stream.Get(),MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES,0);
        if (!kind && extended) {
            DWORD id=0;
            ComPtr<IMFAttributes> attrs;
            if (SUCCEEDED(stream->GetStreamIdentifier(&id)) &&
                SUCCEEDED(extended->GetStreamAttributes(id,&attrs)))
                kind=MFGetAttributeUINT32(attrs.Get(),MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES,0);
        }
        if (kind==MFFrameSourceTypes_Infrared) return i;
    }
    throw HRESULT(MF_E_NO_CAPTURE_DEVICES_AVAILABLE);
}

// Prefer native monochrome over upscaled color-compatible formats. NV12
// carries luminance in its first plane, so a color conversion is unnecessary.
void setInfraredFormat(IMFSourceReader* reader,DWORD stream) {
    struct Choice { int score; ComPtr<IMFMediaType> type; };
    std::vector<Choice> choices;
    for (DWORD i=0;i<512;++i) {
        ComPtr<IMFMediaType> type;
        if (FAILED(reader->GetNativeMediaType(stream,i,&type))) break;
        GUID subtype{};
        UINT32 w=0,h=0,n=0,d=0;
        if (FAILED(type->GetGUID(MF_MT_SUBTYPE,&subtype)) ||
            FAILED(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&w,&h)) ||
            !w || !h || uint64_t(w)*h>1920*1080) continue;
        const bool gray=subtype==MFVideoFormat_L8 || subtype==MFVideoFormat_L16;
        if (!gray && subtype!=MFVideoFormat_NV12) continue;
        MFGetAttributeRatio(type.Get(),MF_MT_FRAME_RATE,&n,&d);
        int fps=d?int(std::min(n/d,30u)):15;
        choices.push_back({(gray?6000000:0)+(fps>=10?3000000:0)+int(w*h)+fps*1000,type});
    }
    std::stable_sort(choices.begin(),choices.end(),[](const Choice& a,const Choice& b){
        return a.score>b.score;
    });
    for (auto& item:choices)
        if (SUCCEEDED(reader->SetCurrentMediaType(stream,nullptr,item.type.Get()))) return;
    // Let Media Foundation decode compressed IR formats if a decoder exists.
    ComPtr<IMFMediaType> output;
    check(MFCreateMediaType(&output));
    check(output->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video));
    check(output->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_NV12));
    check(reader->SetCurrentMediaType(stream,nullptr,output.Get()));
}

// Choose a native camera mode, avoiding huge buffers or high-speed video.
// The default mode remains a fallback for devices with incomplete metadata.
void setFormat(IMFSourceReader* reader) {
    ComPtr<IMFMediaType> best;
    int score = 0;
    for (DWORD i = 0; i < 512; ++i) {
        ComPtr<IMFMediaType> type;
        if (FAILED(reader->GetNativeMediaType(video, i, &type))) break;
        UINT32 w = 0, h = 0, n = 0, d = 0;
        if (FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h)) ||
            !w || !h || uint64_t(w) * h > 1920 * 1080) continue;
        MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &n, &d);
        int fps = d ? int(std::min(n / d, 240U)) : 30;
        int value = int(w * h) - 2000 * std::abs(30 - fps) + (fps >= 15 ? 3000000 : 0);
        if (value > score) { best = type; score = value; }
    }
    ComPtr<IMFMediaType> rgb;
    check(MFCreateMediaType(&rgb));
    check(rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check(rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32));
    if (best && SUCCEEDED(reader->SetCurrentMediaType(video, nullptr, best.Get()))) {
        UINT64 size;
        if (SUCCEEDED(best->GetUINT64(MF_MT_FRAME_SIZE, &size))) {
            check(rgb->SetUINT64(MF_MT_FRAME_SIZE, size));
            if (SUCCEEDED(reader->SetCurrentMediaType(video, nullptr, rgb.Get()))) return;
            rgb->DeleteItem(MF_MT_FRAME_SIZE);
        }
    }
    check(reader->SetCurrentMediaType(video, nullptr, rgb.Get()));
}

// pitch may be negative (bottom-up DIB) and may include alignment padding.
void copyRows(const Format& f, const BYTE* top, LONG pitch, const BYTE* base, DWORD length, Frame& dst) {
    const int64_t offset = top - base;
    const int64_t last = offset + int64_t(pitch) * (f.height - 1);
    const auto rowSize=int64_t(f.width)*f.bytes;
    if (std::abs(int64_t(pitch)) < rowSize || std::min(offset, last) < 0 ||
        std::max(offset, last) + rowSize > length) check(MF_E_BUFFERTOOSMALL);

    const bool turn = f.rotation == 90 || f.rotation == 270;
    dst.width = int(turn ? f.height : f.width);
    dst.height = int(turn ? f.width : f.height);
    dst.pixels.resize(size_t(f.width) * f.height);
    for (UINT32 y = 0; y < f.height; ++y) {
        const auto row = top + int64_t(y) * pitch;
        auto out = dst.pixels.data() + y * f.width;
        if (!f.rotation && f.bytes==4) {
            std::memcpy(out, row, f.width * 4);
            for (UINT32 x = 0; x < f.width; ++x) out[x] |= 0xff000000u;
        } else {
            for (UINT32 x = 0; x < f.width; ++x) {
                uint32_t pixel;
                if (f.bytes==4) std::memcpy(&pixel, row + x * 4, 4);
                else {
                    // L16 is little-endian. Map its high byte to display luminance.
                    const BYTE luma=row[(x+1)*f.bytes-1];
                    pixel=uint32_t(luma)*0x010101u;
                }
                const auto i = !f.rotation ? y*f.width+x :
                               f.rotation == 90 ? x * f.height + f.height - 1 - y :
                               f.rotation == 270 ? (f.width - 1 - x) * f.height + y :
                               (f.height - 1 - y) * f.width + f.width - 1 - x;
                dst.pixels[i] = pixel | 0xff000000u;
            }
        }
    }
}

void unpack(const Format& f, IMFSample* sample, Frame& dst) {
    ComPtr<IMFMediaBuffer> bytes;
    check(sample->ConvertToContiguousBuffer(&bytes));
    ComPtr<IMF2DBuffer2> image;
    BYTE *base = nullptr, *top = nullptr;
    LONG pitch = 0;
    DWORD length = 0;
    if (SUCCEEDED(bytes.As(&image)) &&
        SUCCEEDED(image->Lock2DSize(MF2DBuffer_LockFlags_Read, &top, &pitch, &base, &length))) {
        struct Unlock { IMF2DBuffer2* b; ~Unlock() { b->Unlock2D(); } } unlock{image.Get()};
        copyRows(f, top, pitch, base, length, dst);
    } else {
        check(bytes->Lock(&base, nullptr, &length));
        struct Unlock { IMFMediaBuffer* b; ~Unlock() { b->Unlock(); } } unlock{bytes.Get()};
        const auto offset = f.stride < 0 ? -int64_t(f.stride) * (f.height - 1) : 0;
        if (offset >= length) check(MF_E_BUFFERTOOSMALL);
        copyRows(f, base + offset, f.stride, base, length, dst);
    }
}

// Ignore isolated hot pixels and small variations around black (including
// video-range black at 16). A dim scene with real contrast is still useful.
bool hasInfraredImage(const Frame& image) {
    unsigned histogram[256]{};
    unsigned samples=0;
    const int dx=std::max(1,image.width/160),dy=std::max(1,image.height/90);
    for (int y=dy/2;y<image.height;y+=dy) {
        const auto row=image.pixels.data()+size_t(y)*image.width;
        for (int x=dx/2;x<image.width;x+=dx) {
            ++histogram[row[x]&255];
            ++samples;
        }
    }
    if (!samples) return false;
    auto percentile=[&](unsigned rank) {
        unsigned count=0;
        for (unsigned i=0;i<256;++i)
            if ((count+=histogram[i])>rank) return i;
        return 255u;
    };
    const auto low=percentile(samples/20), high=percentile(samples-1-samples/100);
    return high>=24 || (high>=10 && high-low>=9);
}

struct Job {
    HWND hwnd;
    UINT message;
    unsigned index;
    bool infrared;
    HANDLE cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    std::mutex lock;
    bool posted = false;
    int facing=0;
    unsigned display=0,manual=0;
    bool irAvailable = false;
    unsigned irQuery = 0;
    unsigned count = 0;
    std::wstring name, error;
    std::shared_ptr<Frame> frame;
    ULONGLONG lastImage = 0;
    bool holding = false;

    Job(HWND h, UINT m, unsigned i, bool ir) : hwnd(h), message(m), index(i), infrared(ir) {}
    ~Job() { if (cancel) CloseHandle(cancel); }
    bool stopped() const { return cancel && WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0; }
    void notify() {
        if (!posted && !stopped()) posted = !!PostMessageW(hwnd, message, 0, 0);
    }
    void fail(HRESULT hr) {
        std::lock_guard guard(lock);
        frame.reset();
        holding=false;
        error = describe(hr,infrared);
        notify();
    }
    void publish(std::shared_ptr<Frame>& spare, ULONGLONG now,unsigned angle=0) {
        // Filter before UI notifications can coalesce. A blank exposure
        // stays in the worker's spare buffer, never in the shutter slot.
        const bool blank=infrared && !hasInfraredImage(*spare);
        std::lock_guard guard(lock);
        if(angle!=cameraAngle(facing,display,manual))return;
        if (blank) {
            if (frame && !holding && now-lastImage>=1000) {
                holding=true;
                notify();
            }
            return;
        }
        frame.swap(spare);
        lastImage=now;
        holding=false;
        notify();
    }
    void capture() {
        MediaPlatform platform;
        platform.open();
        Devices devices;
        ComPtr<IMFAttributes> attributes;
        check(MFCreateAttributes(&attributes, 2));
        check(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
        if (infrared) check(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_CATEGORY,
                                                KSCATEGORY_SENSOR_CAMERA));
        check(MFEnumDeviceSources(attributes.Get(), &devices.items, &devices.size));
        if (!devices.size) check(MF_E_NO_CAPTURE_DEVICES_AVAILABLE);
        IMFActivate* selected = devices.items[index % devices.size];
        const int direction=cameraFacing(selected);
        wchar_t label[512]{};
        selected->GetString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, label, ARRAYSIZE(label), nullptr);
        {
            std::lock_guard guard(lock);
            facing=direction;
            count = devices.size;
            name = label[0] ? label : L"摄像头";
            if (infrared && (!label[0] || !_wcsicmp(label,L"AvStream Media Device")))
                name=L"红外摄像头";
            notify();
        }
        if (stopped()) return;
        Source source;
        check(selected->ActivateObject(IID_PPV_ARGS(&source.device)));
        if (stopped()) return;
        const DWORD stream=infrared?infraredStream(source.device.Get()):video;
        auto callback = Make<Callback>();
        if (!callback || !callback->ready) check(E_OUTOFMEMORY);
        ComPtr<IMFAttributes> options;
        check(MFCreateAttributes(&options, 2));
        check(options->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback.Get()));
        if (!infrared) check(options->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE));
        ComPtr<IMFSourceReader> reader;
        check(MFCreateSourceReaderFromMediaSource(source.device.Get(), options.Get(), &reader));
        check(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE));
        check(reader->SetStreamSelection(stream, TRUE));
        if (infrared) setInfraredFormat(reader.Get(),stream);
        else setFormat(reader.Get());
        Format format;
        format.read(reader.Get(),stream,infrared);

        HANDLE events[] = {cancel, callback->ready};
        std::shared_ptr<Frame> spare;
        ULONGLONG lastFrame = GetTickCount64();
        while (!stopped()) {
            check(reader->ReadSample(stream, 0, nullptr, nullptr, nullptr, nullptr));
            const auto signal = WaitForMultipleObjects(2, events, FALSE, 10000);
            if (signal == WAIT_OBJECT_0) {
                reader->Flush(stream);
                break;
            }
            if (signal != WAIT_OBJECT_0 + 1) check(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
            check(callback->status);
            if (callback->flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))
                check(MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED);
            if (callback->flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) format.read(reader.Get(),stream,infrared);
            auto sample = std::move(callback->sample);
            if (!sample) {
                if (GetTickCount64() - lastFrame > 10000) check(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
                continue;
            }
            lastFrame = GetTickCount64();
            // Reuse a buffer only if neither the UI nor a shutter snapshot holds it.
            if (spare.use_count() != 1) spare = std::make_shared<Frame>();
            unsigned angle;
            {
                std::lock_guard guard(lock);
                angle=cameraAngle(facing,display,manual);
            }
            auto oriented=format;
            oriented.rotation=(format.rotation+angle)%360;
            unpack(oriented, sample.Get(), *spare);
            publish(spare,lastFrame,angle);
        }
    }
};
} // namespace

// A single lazy worker serializes release/reopen when switching cameras.
struct Camera::Impl {
    std::shared_ptr<Job> active, pending;
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    bool exiting = false;

    void run() {
        const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;) {
            std::unique_lock guard(mutex);
            wake.wait(guard, [&] { return exiting || pending; });
            if (exiting) break;
            auto job = std::move(pending);
            guard.unlock();
            if (job->stopped()) continue;
            try {
                check(com);
                job->capture();
            } catch (HRESULT hr) { job->fail(hr); }
              catch (...) { job->fail(E_OUTOFMEMORY); }
        }
        if (SUCCEEDED(com)) CoUninitialize();
    }

    template<class T> T get(T Job::*field) {
        if (!active) return {};
        std::lock_guard guard(active->lock);
        active->posted = false;
        return active.get()->*field;
    }
};

Camera::Camera() : impl(std::make_unique<Impl>()) {}

Camera::~Camera() {
    stop();
    {
        std::lock_guard guard(impl->mutex);
        impl->exiting = true;
    }
    impl->wake.notify_one();
    if (impl->worker.joinable()) impl->worker.join();
}

void Camera::start(HWND hwnd, UINT message, unsigned deviceIndex, bool infrared) {
    stop();
    impl->active = std::make_shared<Job>(hwnd, message, deviceIndex, infrared);
    if (!impl->active->cancel) return impl->active->fail(E_OUTOFMEMORY);
#ifndef LUMI_TEST
    if (!infrared) refreshInfrared();
    if (!impl->worker.joinable()) {
        try { impl->worker = std::thread(&Impl::run, impl.get()); }
        catch (...) { return impl->active->fail(E_OUTOFMEMORY); }
    }
    {
        std::lock_guard guard(impl->mutex);
        impl->pending = impl->active;
    }
    impl->wake.notify_one();
#endif
}

void Camera::detectDevices(HWND hwnd,UINT message,WPARAM generation) {
#ifndef LUMI_TEST
    irSupport::detect(irSupport::Request::AnyCamera,[=](bool present) noexcept {
        PostMessageW(hwnd,message,generation,present);
    });
#else
    PostMessageW(hwnd,message,generation,TRUE);
#endif
}

void Camera::refreshInfrared() {
#ifndef LUMI_TEST
    auto job = impl->active;
    if (!job || job->infrared || !job->cancel) return;
    unsigned query;
    {
        std::lock_guard guard(job->lock);
        query = ++job->irQuery;
    }
    irSupport::detect(irSupport::Request::Infrared,[weak=std::weak_ptr<Job>(job),query](bool available) noexcept {
        if (auto current = weak.lock()) {
            std::lock_guard guard(current->lock);
            if (current->stopped() || current->irQuery != query) return;
            current->irAvailable = available;
            current->notify();
        }
    });
#endif
}

bool Camera::hasInfrared() { return impl->get(&Job::irAvailable); }

#ifdef LUMI_TEST
void Camera::testInfrared(bool available) { impl->active->irAvailable = available; }
void Camera::testFrame(std::shared_ptr<Frame> incoming, ULONGLONG now) {
    impl->active->publish(incoming,now);
}
#endif

bool Camera::orient(unsigned displayDegrees,unsigned manualDegrees) {
    auto job=impl->active;
    if(!job)return false;
    std::lock_guard guard(job->lock);
    const auto before=cameraAngle(job->facing,job->display,job->manual);
    job->display=displayDegrees;
    job->manual=manualDegrees;
    if(before==cameraAngle(job->facing,job->display,job->manual))return false;
    job->frame.reset();
    job->holding=false;
    job->notify();
    return true;
}

void Camera::stop() {
    auto job = std::move(impl->active);
    if (job && job->cancel) {
        std::lock_guard guard(job->lock);
        SetEvent(job->cancel);
    }
}

std::shared_ptr<const Frame> Camera::latest() { return impl->get(&Job::frame); }
bool Camera::holding() { return impl->get(&Job::holding); }
std::wstring Camera::name() { return impl->get(&Job::name); }
std::wstring Camera::error() { return impl->get(&Job::error); }
unsigned Camera::count() { return impl->get(&Job::count); }
