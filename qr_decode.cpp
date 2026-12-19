#include "qr_decode.h"
#include "third_party/quirc/quirc_internal.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace qr {
namespace {
// Prefer UTF-8 for untagged byte-mode text, then try older Chinese encoders.
// A QR Kanji segment is returned by quirc in Shift-JIS.
std::wstring payload(const quirc_data& data) {
    if (data.payload_len<=0 || data.payload_len>QUIRC_MAX_PAYLOAD) return {};
    auto convert=[&](UINT page,DWORD flags) {
        std::wstring s(data.payload_len,L'\0');
        const auto bytes=reinterpret_cast<const char*>(data.payload);
        int n=MultiByteToWideChar(page,flags,bytes,data.payload_len,s.data(),data.payload_len);
        s.resize(n);
        // Never let an embedded NUL hide the end of the payload on Windows.
        std::replace(s.begin(),s.end(),L'\0',L'\u2400');
        return s;
    };
    if (data.data_type==QUIRC_DATA_TYPE_KANJI || data.eci==QUIRC_ECI_SHIFT_JIS)
        return convert(932,0);
    switch (data.eci) {
    case QUIRC_ECI_UTF_8: return convert(CP_UTF8,0);
    case QUIRC_ECI_ISO_8859_1: case 3: return convert(28591,0);
    case 28: return convert(950,0);   // Big5
    case 29: return convert(54936,0); // GB18030
    }
    auto text=convert(CP_UTF8,MB_ERR_INVALID_CHARS);
    if (text.empty()) text=convert(54936,MB_ERR_INVALID_CHARS);
    if (text.empty()) text=convert(28591,0);
    return text;
}

// Overlapping tiles can see the same physical code. Keep distinct instances
// of the same payload when they appear at different positions.
bool duplicate(const std::vector<Code>& found,const Code& code) {
    const LONG x=(code.corners[0].x+code.corners[2].x)/2;
    const LONG y=(code.corners[0].y+code.corners[2].y)/2;
    for (const auto& old:found) {
        if (code.text!=old.text) continue;
        LONG left=old.corners[0].x,right=left,top=old.corners[0].y,bottom=top;
        for (POINT p:old.corners) {
            left=std::min(left,p.x);right=std::max(right,p.x);
            top=std::min(top,p.y);bottom=std::max(bottom,p.y);
        }
        if (x>=left && x<=right && y>=top && y<=bottom) return true;
    }
    return false;
}

// The detector uses a single threshold. Recover a dark code in a bright
// scene (or the converse) without amplifying noise in flat areas.
void compensate(uint8_t* gray,int w,int h) {
    constexpr int side=12;
    struct Range { int low=255,high=0; };
    const int nx=(w+side-1)/side,ny=(h+side-1)/side;
    std::vector<Range> levels(nx*ny);
    for (int y=0;y<h;y+=2) for (int x=0;x<w;x+=2) {
        auto& tile=levels[(y/side)*nx+x/side];
        const int p=gray[y*w+x];
        tile.low=std::min(tile.low,p);
        tile.high=std::max(tile.high,p);
    }
    for (int y=0;y<ny;++y) for (int x=0;x<nx;++x) {
        Range local;
        for (int j=std::max(y-1,0);j<=std::min(y+1,ny-1);++j)
            for (int i=std::max(x-1,0);i<=std::min(x+1,nx-1);++i) {
                const auto& tile=levels[j*nx+i];
                local.low=std::min(local.low,tile.low);
                local.high=std::max(local.high,tile.high);
            }
        if (local.high-local.low<36 || (local.low<=96 && local.high>=160)) continue;
        const int mid=(local.low+local.high)/2;
        for (int j=y*side;j<std::min((y+1)*side,h);++j)
            for (int i=x*side;i<std::min((x+1)*side,w);++i) {
                auto& p=gray[j*w+i];
                p=p>mid?255:0;
            }
    }
}

// Rounded finder corners can make a dense dotted code look one version
// larger than it is. Reuse the bundled quirc detector's labelled regions:
// the centroids of the three solid finder cores survive that distortion.
struct Finder { double x=0,y=0,pitch=0; };
Finder finder(const quirc& q,const quirc_capstone& cap) {
    const auto& core=q.regions[cap.stone];
    const int r=int(std::sqrt(core.count)*2)+1;
    Finder f;
    int count=0;
    for(int y=std::max(0,core.seed.y-r);y<std::min(q.h,core.seed.y+r+1);++y)
        for(int x=std::max(0,core.seed.x-r);x<std::min(q.w,core.seed.x+r+1);++x)
            if(q.pixels[y*q.w+x]==cap.stone) { f.x+=x;f.y+=y;++count; }
    if(count!=core.count || !count)return {};
    f.x/=count;f.y/=count;
    // Three by three core and the seven by seven outer ring.
    f.pitch=std::sqrt((count+q.regions[cap.ring].count)/33.);
    return f;
}

template<class Accept,class Retry>
void retryFlat(const quirc& q,Accept accept,Retry retry) {
    if(q.num_capstones<3)return;
    Finder marks[QUIRC_MAX_CAPSTONES];
    for(int i=0;i<q.num_capstones;++i)marks[i]=finder(q,q.capstones[i]);
    int budget=8;
    for(int i=0;i<q.num_capstones;++i)for(int j=0;j<q.num_capstones;++j)
        for(int k=j+1;k<q.num_capstones;++k) {
            if(i==j || i==k)continue;
            const auto a=marks[i],b=marks[j],c=marks[k];
            const double pitch=(a.pitch+b.pitch+c.pitch)/3;
            if(!pitch || std::min({a.pitch,b.pitch,c.pitch})<pitch*.75)continue;
            const double ux=b.x-a.x,uy=b.y-a.y,vx=c.x-a.x,vy=c.y-a.y;
            const double u=std::hypot(ux,uy),v=std::hypot(vx,vy);
            if(u<.75*v || v<.75*u || std::abs(ux*vx+uy*vy)>.20*u*v)continue;
            // Finder centres are (size-7) modules apart. Try nearby legal
            // sizes only, bounding work regardless of spurious patterns.
            const int version=int(std::round(((u+v)/2/pitch-10)/4));
            if(version<0 || version>42)continue;
            if(--budget<0)return;
            bool matched=false;
            for(int step:{0,-1,1,-2,2}) {
                const int size=17+4*(version+step);
                if(size<21 || size>QUIRC_MAX_GRID_SIZE)continue;
                auto point=[&](double x,double y) {
                    return quirc_point{int(std::round(a.x+(x*ux+y*vx)/(size-7))),
                                       int(std::round(a.y+(x*uy+y*vy)/(size-7)))};
                };
                quirc_code raw{};
                raw.size=size;
                raw.corners[0]=point(-3.5,-3.5);
                raw.corners[1]=point(size-3.5,-3.5);
                raw.corners[2]=point(size-3.5,size-3.5);
                raw.corners[3]=point(-3.5,size-3.5);
                if(ux*vy<uy*vx)std::swap(raw.corners[1],raw.corners[3]);
                for(int y=0;y<size;++y)for(int x=0;x<size;++x) {
                    const auto p=point(x-3,y-3);
                    if(p.x<0 || p.x>=q.w || p.y<0 || p.y>=q.h)continue;
                    const int bit=y*size+x;
                    if(q.pixels[p.y*q.w+p.x])raw.cell_bitmap[bit/8]|=uint8_t(1u<<(bit%8));
                }
                if(accept(raw)) {matched=true;break;}
            }
            if(!matched && pitch<5)retry(a,b,c,pitch);
        }
}

// A bright phone in a dark room defeats a global threshold. Compare each
// sample with its neighbourhood, using two running sums and one byte per
// sample. Use the original luma here, before any tile compensation.
void localThreshold(uint8_t* dst,int w,int h,int radius,int offset) {
    std::vector<uint8_t> src(dst,dst+w*h);
    std::vector<int> cols(w);
    auto add=[&](int y,int sign) {
        const auto row=src.data()+y*w;
        for(int x=0;x<w;++x)cols[x]+=row[x]*sign;
    };
    for(int i=0;i<std::min(h,radius);++i)add(i,1);
    for(int y=0;y<h;++y) {
        if(y>radius)add(y-radius-1,-1);
        if(y && y+radius<=h)add(y+radius-1,1);
        const int rows=std::min(h,y+radius)-std::max(0,y-radius);
        int sum=0;
        for(int i=0;i<std::min(w,radius);++i)sum+=cols[i];
        for(int x=0;x<w;++x) {
            if(x>radius)sum-=cols[x-radius-1];
            if(x && x+radius<=w)sum+=cols[x+radius-1];
            const int n=rows*(std::min(w,x+radius)-std::max(0,x-radius));
            dst[y*w+x]=(src[y*w+x]+offset+1)*n<=sum?0:255;
        }
    }
}

void scan(const Frame& image,RECT crop,int w,int h,bool preview,std::vector<Code>& found,int filter=0,int phase=-1) {
    if (w<21 || h<21) return;
    std::unique_ptr<quirc,decltype(&quirc_destroy)> reader(quirc_new(),quirc_destroy);
    if (!reader || quirc_resize(reader.get(),w,h)<0) return;
    const int width=crop.right-crop.left,height=crop.bottom-crop.top;
    // Map pixel centers once per column. All resampling is local to the crop.
    std::vector<int> columns(w);
    for (int x=0;x<w;++x) columns[x]=int((2LL*x+1)*width/(2*w));
    // A still scan also checks inverted symbols.
    const auto initial=found.size();
    for (int pass=0;pass<(preview || filter?1:2);++pass) {
        uint8_t* dst=quirc_begin(reader.get(),nullptr,nullptr);
        uint8_t* gray=dst;
        const unsigned invert=pass?255:0;
        for (int y=0;y<h;++y) {
            const int sy=crop.top+int((2LL*y+1)*height/(2*h));
            const auto row=image.pixels.data()+size_t(sy)*image.width+crop.left;
            for (int x=0;x<w;++x) {
                const uint32_t p=row[columns[x]];
                const unsigned r=(p>>16)&255,g=(p>>8)&255,b=p&255;
                if(filter==3) {
                    *dst++=std::max({r,g,b})-std::min({r,g,b})>36?0:255;
                    continue;
                }
                const unsigned luma=filter?(r+2*g+b)/4:(77*r+150*g+29*b)>>8;
                *dst++=uint8_t(luma^invert);
            }
        }
        if(filter==1 || filter==2)localThreshold(gray,w,h,filter==1?34:56,filter==1?3:6);
        else if(!filter)compensate(gray,w,h);
        quirc_end(reader.get());
        const auto accept=[&](quirc_code& raw) {
            quirc_data data{};
            if (raw.size<21 || raw.size>QUIRC_MAX_GRID_SIZE) return false;
            if (quirc_decode(&raw,&data)!=QUIRC_SUCCESS) {
                quirc_flip(&raw);
                if (quirc_decode(&raw,&data)!=QUIRC_SUCCESS) return false;
            }
            Code code;
            code.text=payload(data);
            if (code.text.empty()) return false;
            for (int j=0;j<4;++j) {
                const int x=std::clamp(raw.corners[j].x,0,w);
                const int y=std::clamp(raw.corners[j].y,0,h);
                code.corners[j]={crop.left+LONG((int64_t(x)*width+w/2)/w),
                                 crop.top+LONG((int64_t(y)*height+h/2)/h)};
            }
            if (!duplicate(found,code)) found.push_back(std::move(code));
            return true;
        };
        int decoded=0;
        for (int i=0;i<quirc_count(reader.get());++i) {
            quirc_code raw{};
            quirc_extract(reader.get(),i,&raw);
            if(accept(raw))++decoded;
        }
        // Downsampling a phone display can drop individual dots. Retry up
        // to two compact targets at native resolution, never outside crop.
        int retries=0;
        const auto retry=[&](Finder a,Finder b,Finder c,double pitch) {
            if(filter || !preview || width<=w || retries>=2)return;
            const double x=b.x+c.x-a.x,y=b.y+c.y-a.y,pad=7*pitch;
            RECT r{
                crop.left+std::max(0L,LONG((std::min({a.x,b.x,c.x,x})-pad)*width/w)),
                crop.top+std::max(0L,LONG((std::min({a.y,b.y,c.y,y})-pad)*height/h)),
                crop.left+std::min(LONG(width),LONG((std::max({a.x,b.x,c.x,x})+pad)*width/w)),
                crop.top+std::min(LONG(height),LONG((std::max({a.y,b.y,c.y,y})+pad)*height/h))
            };
            if(r.right-r.left>480 || r.bottom-r.top>480)return;
            ++retries;
            scan(image,r,r.right-r.left,r.bottom-r.top,true,found,0,0);
        };
        if(reader->num_capstones>=3*(decoded+1))retryFlat(*reader,accept,retry);
    }
    if(filter || (found.size()!=initial && reader->num_capstones<=3*int(found.size()-initial)))return;
    const auto beforeFilters=found.size();
    reader.reset();
    // A second scale helps when a blurred module falls between sample centres.
    const int extent=std::max(w,h);
    const int limits[]={960,960,1280,640,960};
    const int filters[]={1,3,1,1,2};
    for(int i=0;i<5 && found.size()==beforeFilters;++i) {
        if(phase>=0 && phase!=i)continue;
        if(phase<0 && ((i==2 && extent<=960) || (i==3 && extent<=640)))continue;
        const int limit=std::min(extent,limits[i]);
        scan(image,crop,w*limit/extent,h*limit/extent,preview,found,filters[i]);
    }
}
}

std::vector<Code> decode(const Frame& image,RECT crop,bool preview,int phase) {
    if (image.width<=0 || image.height<=0 ||
        size_t(image.width)*image.height!=image.pixels.size()) return {};
    crop.left=std::max(0L,crop.left);crop.top=std::max(0L,crop.top);
    crop.right=std::min(LONG(image.width),crop.right);
    crop.bottom=std::min(LONG(image.height),crop.bottom);
    if (crop.left>=crop.right || crop.top>=crop.bottom) return {};
    const int w=crop.right-crop.left,h=crop.bottom-crop.top;
    if (w<21 || h<21) return {};
    std::vector<Code> found;
    const int extent=std::max(w,h);
    const int limit=preview?1280:1920;
    if (extent<=limit) {
        scan(image,crop,w,h,preview,found,0,phase);
        if (!preview && found.empty() && extent<=640)
            scan(image,crop,w*3,h*3,false,found);
        return found;
    }
    // Large screenshots and stitched captures can contain small codes.
    // Preserve native samples in overlapping tiles, then look for symbols
    // spanning tiles in a reduced view of the entire selection.
    if (!preview) {
        constexpr int side=1536,step=side-384;
        for (LONG y=crop.top;;y+=step) {
            const LONG bottom=std::min(crop.bottom,y+side);
            for (LONG x=crop.left;;x+=step) {
                const LONG right=std::min(crop.right,x+side);
                scan(image,{x,y,right,bottom},right-x,bottom-y,false,found);
                if (right==crop.right) break;
            }
            if (bottom==crop.bottom) break;
        }
    }
    scan(image,crop,int(int64_t(w)*limit/extent),int(int64_t(h)*limit/extent),preview,found,0,phase);
    return found;
}
}
