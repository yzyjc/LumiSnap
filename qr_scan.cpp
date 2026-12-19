#include "qr_scan.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>

#pragma comment(lib,"user32.lib")

namespace qr {
namespace {
using Clock=std::chrono::steady_clock;
constexpr auto cadence=std::chrono::milliseconds(90);
constexpr auto grace=std::chrono::milliseconds(750);

RECT boundsOf(const Code& code) {
    const auto p=code.corners[0];
    RECT b{p.x,p.y,p.x,p.y};
    for (const auto& v:code.corners) {
        b.left=std::min(b.left,v.x); b.top=std::min(b.top,v.y);
        b.right=std::max(b.right,v.x); b.bottom=std::max(b.bottom,v.y);
    }
    return b;
}

// A newly decoded symbol always wins at its location, even if its content
// changed (for example, a phone displaying a new ticket).
bool occupied(const std::vector<Code>& codes,RECT box) {
    const POINT center{(box.left+box.right)/2,(box.top+box.bottom)/2};
    return std::any_of(codes.begin(),codes.end(),[&](const Code& code) {
        const auto b=boundsOf(code);
        return PtInRect(&b,center);
    });
}

// Keep only a small, mean-subtracted luminance sample of the last successful
// decode. Never adapt it on misses: a series of weak matches must not drift
// to a different image, or keep a box on a blank screen.
constexpr int side=20;
using Pattern=std::array<short,side*side>;
Pattern sample(const Frame& frame,RECT box) {
    Pattern patch{};
    if (IsRectEmpty(&box)) return patch;
    int sum=0;
    for (int y=0;y<side;++y) {
        const int py=box.top+(2*y+1)*(box.bottom-box.top)/(2*side);
        const auto row=frame.pixels.data()+size_t(py)*frame.width;
        for (int x=0;x<side;++x) {
            const int px=box.left+(2*x+1)*(box.right-box.left)/(2*side);
            const auto p=row[px];
            const short luma=short((77*((p>>16)&255)+150*((p>>8)&255)+29*(p&255))>>8);
            patch[y*side+x]=luma;
            sum+=luma;
        }
    }
    for (auto& p:patch) p=short(p-sum/(side*side));
    return patch;
}
bool unchanged(const Pattern& a,const Pattern& b) {
    int contrast=0,error=0;
    for (size_t i=0;i<a.size();++i) {
        contrast+=std::abs(a[i]);
        error+=std::abs(a[i]-b[i]);
    }
    return contrast>=side*side*16 && error*5<contrast;
}

struct Tracking {
    struct Target { Code code; RECT box; Pattern patch; Clock::time_point seen; };
    std::vector<Target> targets;
    unsigned round=0;
    unsigned tile=0;

    // A phone may finish moving a few pixels after the last good frame.
    // Search nearest offsets first and move the corners only on a strong
    // match to the original pattern. Reduce the budget in crowded frames.
    bool follow(Target& t,const Frame& image,RECT region) const {
        const int radius=targets.size()<=3?8:2;
        for (int d=0;d<=radius;++d) {
            for (int y=-d;y<=d;++y) for (int x=-d;x<=d;++x) {
                if (std::abs(x)!=d && std::abs(y)!=d) continue;
                auto box=t.box;
                OffsetRect(&box,x,y);
                if (box.left<region.left || box.top<region.top ||
                    box.right>region.right || box.bottom>region.bottom) continue;
                if (!unchanged(t.patch,sample(image,box))) continue;
                t.box=box;
                for (auto& p:t.code.corners) {p.x+=x; p.y+=y;}
                return true;
            }
        }
        return false;
    }

    // At most one additional bounded pass. Prefer a missed symbol with room
    // for motion. Also check native samples of an HD preview periodically.
    // Start at the centre, then visit overlapping tiles so a small second
    // code at the edge can surface even when another is already readable.
    void retry(const Frame& image,RECT region,std::vector<Code>& codes) {
        RECT crop{};
        for (size_t i=0;i<targets.size();++i) {
            const auto box=targets[(round+i)%targets.size()].box;
            if (occupied(codes,box)) continue;
            const LONG margin=std::max(box.right-box.left,box.bottom-box.top)/2;
            if (margin<1 || margin>240) continue;
            auto around=box;
            InflateRect(&around,margin,margin);
            IntersectRect(&crop,&around,&region);
            if (!EqualRect(&crop,&region)) break;
            crop={};
        }
        const LONG w=region.right-region.left,h=region.bottom-region.top;
        if (IsRectEmpty(&crop) && std::max(w,h)>1280 && round%3==0) {
            constexpr LONG span=1120, stride=span-192;
            const LONG dx=std::max(0L,w-span),dy=std::max(0L,h-span);
            const LONG cols=1+(dx+stride-1)/stride,rows=1+(dy+stride-1)/stride;
            const LONG pos=LONG(tile++%(1+cols*rows))-1;
            if (pos<0) {
                crop=region;
                InflateRect(&crop,-std::max(0L,w-768)/2,-std::max(0L,h-768)/2);
            } else {
                const LONG x=region.left+std::min(dx,pos%cols*stride);
                const LONG y=region.top+std::min(dy,pos/cols*stride);
                crop={x,y,x+w-dx,y+h-dy};
            }
        }
        ++round;
        if (IsRectEmpty(&crop)) return;
        for (auto& code:decode(image,crop,true,int(round%5)))
            if (!occupied(codes,boundsOf(code))) codes.push_back(std::move(code));
    }

    std::vector<Code> scan(const Frame& image,RECT region) {
        auto codes=decode(image,region,true,int(round%5));
        retry(image,region,codes);
        const auto now=Clock::now();
        std::vector<Target> next;
        next.reserve(codes.size()+targets.size());
        for (const auto& code:codes) {
            const auto box=boundsOf(code);
            next.push_back({code,box,sample(image,box),now});
        }
        for (auto& t:targets) {
            if (occupied(codes,t.box)) continue;
            if (follow(t,image,region)) t.seen=now;
            else if (now-t.seen>=grace || std::any_of(codes.begin(),codes.end(),
                [&](const Code& c){return c.text==t.code.text;})) continue;
            codes.push_back(t.code);
            next.push_back(std::move(t));
        }
        targets=std::move(next);
        return codes;
    }
};
}
struct Scanner::Impl {
    std::thread worker;
    std::mutex mutex;
    std::condition_variable wake;
    bool closing=false, ready=false, posted=false;
    uint64_t generation=0;
    HWND window{};
    UINT message{};
    int width=0,height=0;
    RECT crop{};
    bool preview=false;
    Clock::time_point next{};
    std::shared_ptr<const Frame> pending;
    std::vector<Code> result;
    Tracking tracking;

    void invalidate() {
        ++generation;
        pending.reset();
        result.clear();
        tracking={};
        ready=posted=false;
        next={};
    }
    void publish(std::vector<Code> codes) {
        result=std::move(codes);
        ready=true;
        if (!posted && window) posted=!!PostMessageW(window,message,0,0);
    }
    void run() {
        std::unique_lock lock(mutex);
        for (;;) {
            wake.wait(lock,[&]{return closing || pending;});
            if (closing) return;
            if (preview && Clock::now()<next) {
                const auto due=next;
                wake.wait_until(lock,due);
                continue; // A manual scan or reset may have preempted the wait.
            }
            if (preview) next=Clock::now()+cadence;
            const auto ticket=generation;
            const auto region=crop;
            const bool live=preview;
            auto image=std::move(pending);
            auto history=std::move(tracking);
            lock.unlock();
            std::vector<Code> codes;
            try { codes=live?history.scan(*image,region):decode(*image,region,false); }
            catch (...) { codes.clear(); history={}; }
            image.reset();
            lock.lock();
            if (!closing && ticket==generation) {
                if (live) tracking=std::move(history);
                publish(std::move(codes));
            }
        }
    }
};

Scanner::Scanner() : impl(std::make_unique<Impl>()) {}
Scanner::~Scanner() {
    {
        std::lock_guard lock(impl->mutex);
        impl->closing=true;
        impl->invalidate();
    }
    impl->wake.notify_one();
    if (impl->worker.joinable()) impl->worker.join();
}

void Scanner::reset() {
    std::lock_guard lock(impl->mutex);
    impl->invalidate();
    impl->wake.notify_one();
}

void Scanner::submit(HWND window,UINT message,std::shared_ptr<const Frame> frame,RECT crop,bool preview) {
    auto& s=*impl;
    std::lock_guard lock(s.mutex);
    const RECT bounds{0,0,frame?frame->width:0,frame?frame->height:0};
    RECT r{};
    const bool valid=frame && IntersectRect(&r,&crop,&bounds) &&
        frame->pixels.size()==size_t(frame->width)*frame->height;
    if (!valid || !preview || !s.preview || window!=s.window || message!=s.message ||
        s.width!=bounds.right || s.height!=bounds.bottom || !EqualRect(&r,&s.crop))
        s.invalidate();
    s.window=window;
    s.message=message;
    s.width=bounds.right;
    s.height=bounds.bottom;
    s.crop=r;
    s.preview=preview;
    if (!valid) return s.publish({});
    if (!s.worker.joinable()) {
        try { s.worker=std::thread(&Impl::run,impl.get()); }
        catch (...) { return s.publish({}); }
    }
    // At most one frame waits behind the current scan. Replace it in place
    // while throttled, so the next scan samples the newest available frame.
    const bool idle=!s.pending;
    s.pending=std::move(frame);
    if (idle) s.wake.notify_one();
}

bool Scanner::take(std::vector<Code>& codes) {
    std::lock_guard lock(impl->mutex);
    if (!impl->ready) return false;
    codes=std::move(impl->result);
    impl->ready=impl->posted=false;
    return true;
}

namespace {
using View=std::wstring_view;
View trim(View s) {
    while (!s.empty() && (s.front()<=32 || s.front()==0xfeff)) s.remove_prefix(1);
    while (!s.empty() && s.back()<=32) s.remove_suffix(1);
    return s;
}
bool starts(View s,View prefix) {
    if (s.size()<prefix.size()) return false;
    for (size_t i=0;i<prefix.size();++i) {
        const auto c=s[i];
        if ((c>=L'A' && c<=L'Z'? c+32 : c)!=prefix[i]) return false;
    }
    return true;
}
enum class Kind { Text, Url, Network, Mail, Sms, Contact, Tel, Geo, Payment, Calendar, Otp };
Kind classify(View s) {
    if (starts(s,L"wifi:")) return Kind::Network;
    if (starts(s,L"smsto:") || starts(s,L"sms:") || starts(s,L"mmsto:") || starts(s,L"mms:")) return Kind::Sms;
    if (starts(s,L"begin:vcard") || starts(s,L"mecard:")) return Kind::Contact;
    if (starts(s,L"mailto:") || starts(s,L"matmsg:")) return Kind::Mail;
    if (starts(s,L"tel:")) return Kind::Tel;
    if (starts(s,L"geo:")) return Kind::Geo;
    if (starts(s,L"begin:vevent") || starts(s,L"begin:vcalendar")) return Kind::Calendar;
    if (starts(s,L"otpauth:") || starts(s,L"otpauth-migration:")) return Kind::Otp;
    if (starts(s,L"wxp:") || starts(s,L"weixin://wxpay/") || starts(s,L"alipays:") ||
        starts(s,L"alipay:") || starts(s,L"uppay:") || starts(s,L"bitcoin:") ||
        starts(s,L"ethereum:") || starts(s,L"https://qr.alipay.com/") ||
        starts(s,L"https://weixin.qq.com/pay/") || starts(s,L"https://qr.95516.com/"))
        return Kind::Payment;
    if (starts(s,L"http://") || starts(s,L"https://") || starts(s,L"ftp://") ||
        starts(s,L"www.") || starts(s,L"url:")) return Kind::Url;
    const auto scheme=s.find(L"://");
    if (scheme!=View::npos && scheme && scheme<32 &&
        s.substr(0,scheme).find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-.")==View::npos)
        return Kind::Url;
    const auto at=s.find(L'@');
    if (at!=View::npos && at && at+1<s.size() && s.find(L'.',at+1)!=View::npos &&
        s.find_first_of(L" \r\n\t:;/<>")==View::npos) return Kind::Mail;
    return Kind::Text;
}

// Read a single field, respecting backslash-escaped separators in WIFI and
// MECARD records. Never fall back to the raw record if a field is missing.
std::wstring field(View record,View key,wchar_t delimiter) {
    while (!record.empty()) {
        record=trim(record);
        const bool wanted=starts(record,key);
        std::wstring value;
        size_t i=wanted?key.size():0;
        for (;i<record.size() && record[i]!=delimiter;++i) {
            if (record[i]==L'\\' && i+1<record.size()) ++i;
            if (wanted) value+=record[i];
        }
        if (wanted) return std::wstring(trim(value));
        if (i==record.size()) break;
        record.remove_prefix(i+1);
    }
    return {};
}
std::wstring shorten(View s,bool more=false) {
    std::wstring out;
    int width=0;
    for (size_t i=0;i<s.size();++i) {
        const wchar_t c=s[i];
        if (c<=32 || (c>=127 && c<=159) || c==0x2028 || c==0x2029) {
            if (!out.empty() && out.back()!=L' ') { out+=L' '; ++width; }
            continue;
        }
        if ((c>=0x200b && c<=0x200f) || (c>=0x202a && c<=0x202e) ||
            (c>=0x2060 && c<=0x206f) || c==0xfeff) continue;
        width+=c<128?1:2;
        if (width>24) {more=true;break;}
        if (c>=0xd800 && c<=0xdfff) {
            if (c>0xdbff || i+1==s.size() || s[i+1]<0xdc00 || s[i+1]>0xdfff) continue;
            out+=c;
            ++i;
        }
        out+=s[i];
    }
    if (!out.empty() && out.back()==L' ') out.pop_back();
    if (out.empty()) return L"…";
    if (more) out+=L'…';
    return out;
}
}

std::wstring type(const std::wstring& value) {
    switch (classify(trim(value))) {
    case Kind::Url: return L"网址";
    case Kind::Network: return L"Wi-Fi";
    case Kind::Mail: return L"电子邮箱";
    case Kind::Sms: return L"短信";
    case Kind::Contact: return L"联系人";
    case Kind::Tel: return L"电话";
    case Kind::Geo: return L"地理位置";
    case Kind::Payment: return L"支付";
    case Kind::Calendar: return L"日程";
    case Kind::Otp: return L"身份验证";
    default: return L"文本";
    }
}

std::wstring summary(const std::wstring& value) {
    auto s=trim(value);
    const auto named=[](const std::wstring& name,const wchar_t* fallback) {
        return shorten(name.empty()?View(fallback):View(name),true);
    };
    switch (classify(s)) {
    case Kind::Network: return named(field(s.substr(5),L"s:",L';'),L"无线网络");
    case Kind::Contact: return named(starts(s,L"mecard:")?field(s.substr(7),L"n:",L';')
                                                          :field(s,L"fn:",L'\n'),L"联系人名片");
    case Kind::Calendar: return named(field(s,L"summary:",L'\n'),L"日程信息");
    case Kind::Otp: return L"已隐藏密钥";
    case Kind::Payment: return L"已隐藏支付信息";
    case Kind::Mail:
        if (starts(s,L"matmsg:")) return named(field(s.substr(7),L"to:",L';'),L"邮件");
        if (starts(s,L"mailto:")) s.remove_prefix(7);
        break;
    case Kind::Tel: case Kind::Sms: case Kind::Geo: {
        s.remove_prefix(s.find(L':')+1);
        const auto end=s.find_first_of(L":;?#");
        return shorten(s.substr(0,end),end!=View::npos);
    }
    case Kind::Url: {
        if (starts(s,L"url:")) s=trim(s.substr(4));
        const auto sep=s.find_first_of(L":/\\?#");
        const auto start=sep!=View::npos && s.substr(sep,3)==L"://"?sep+3:0;
        const auto end=s.find_first_of(L"/\\?#",start);
        auto origin=s.substr(0,end);
        const auto user=origin.rfind(L'@');
        if (user!=View::npos) origin.remove_prefix(user+1);
        return shorten(origin,origin.size()!=s.size());
    }
    default: break;
    }
    const auto end=s.find_first_of(L"?#");
    return shorten(s.substr(0,end),end!=View::npos);
}
}
