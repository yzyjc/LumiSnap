#include "scan.h"
#include "entry.h"
#include "pair_qr.h"
#include "../../ui.h"
#include <windowsx.h>
#include <dwmapi.h>
#pragma comment(lib,"dwmapi.lib")

namespace {
using namespace discovery;
using std::wstring;
constexpr wchar_t cls[]=L"LumiSnap.Discovery.1";
constexpr UINT Show=WM_APP+80;
enum State{Off,Pending,Matched,Listening,Nearby,Failed,Request,Connecting,Online};
struct Panel {
    HWND hwnd{};
    ULONG_PTR cookie=0;
    ~Panel(){if(cookie)Gdiplus::GdiplusShutdown(cookie);}
    Scan scan;
    State state=Off;
    wstring exe,dir,path,error;
    float scale=1;
    bool saved=false,embedded=false;
    int pressed=0,hot=0;
    long long expires=0;
    bool manual=false;
    void expand(bool large){
        RECT r;GetWindowRect(hwnd,&r);
        MONITORINFO m{sizeof(m)};
        GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&m);
        const int h=int((large?466:305)*scale);
        SetWindowPos(hwnd,nullptr,r.left,std::max(m.rcWork.top,r.bottom-h),r.right-r.left,h,SWP_NOACTIVATE|SWP_NOZORDER);
    }
    std::vector<ui::Hit> hits;
    HANDLE helper=nullptr,cancel=nullptr;
    DWORD helperId=0;
    long long ticket=0;
    bool directOnly=false;
    bool ready=false;
    Phones phones;
    unsigned current=0;
    Record pending{};
    ULONGLONG seen[maxPhones]{};
    bool managing=false,removing=false;
    unsigned page=0,editing=0;
    HWND input=nullptr;
    HFONT font=nullptr;
    struct Offer { unsigned index=0;long long time=0;bool direct=false; };
    Offer offer{},next{};
    bool pairing()const{return state==Pending || state==Matched;}
    const wchar_t* name(unsigned i)const{return phones.items[i].name;}
    void stopEdit(){
        if(input){DestroyWindow(input);input=nullptr;}
        if(font){DeleteObject(font);font=nullptr;}
        removing=false;
    }
    void leaveList(){
        stopEdit();
        if(managing){managing=false;expand(false);}
        pressed=hot=0;hits.clear();
    }
    void disconnect(){
        KillTimer(hwnd,4);
        if(cancel){SetEvent(cancel);CloseHandle(cancel);cancel=nullptr;}
        if(helper){CloseHandle(helper);helper=nullptr;}
        helperId=0;ready=false;
    }
    void resetLink(const wchar_t* note){
        disconnect();state=Listening;error=note;InvalidateRect(hwnd,nullptr,FALSE);
    }
    void connect(){
        if(ticket<ticketNow()-13){resetLink(L"请求已过期，请用手机重新连接。");return;}
        auto pid=std::to_wstring(GetCurrentProcessId());
        auto cmd=L"\""+exe+L"\" "+wireless::linkArg+pid+L" "+std::to_wstring((UINT_PTR)hwnd)+L" "+std::to_wstring(ticket+(directOnly?directFlag:0))+L" "+std::to_wstring(current);
        cancel=CreateEventW(nullptr,TRUE,FALSE,(L"Local\\LumiSnap.Disconnect."+pid).c_str());
        if(!cancel || GetLastError()==ERROR_ALREADY_EXISTS){
            resetLink(L"上一连接正在释放，请稍后重试。");return;
        }
        STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
        if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)){
            resetLink(L"无法启动无线连接进程");return;
        }
        helper=pi.hProcess;helperId=pi.dwProcessId;CloseHandle(pi.hThread);
        state=Connecting;SetTimer(hwnd,4,400,nullptr);
    }
    void show(bool activate=true){
        pressed=0;hits.clear();
        ShowWindow(hwnd,activate?SW_SHOW:SW_SHOWNOACTIVATE);
        if(activate)SetForegroundWindow(hwnd);
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void halt(){
        leaveList();
        if(state==Pending && !manual)expand(false);
        disconnect();scan.stop();
        for(int i=1;i<=5;i++)KillTimer(hwnd,i);
        SecureZeroMemory(&pending,sizeof(pending));ticket=0;offer={};next={};
    }
    void fail(const wchar_t* text){
        halt();state=Failed;error=text;show(false);
    }
    void begin(bool existing){
        error.clear();
        halt();
        if(existing){
            if(!load(path,phones)){fail(L"无法读取配对记录，原文件已保留。");return;}
            if(current>=phones.count)current=0;
        }else pending.key=generate();
        if(!(existing?scan.start(hwnd,phones):scan.start(hwnd,pending))){
            fail(L"扫描启动失败，请检查蓝牙和系统权限。");return;
        }
        state=existing?Listening:Pending;
        SetTimer(hwnd,1,4000,nullptr);
        if(!existing){
            manual=false;expires=std::time(nullptr)+180;
            SetTimer(hwnd,2,180000,nullptr);expand(true);
        }
    }
    void cancelPair(){
        if(saved)begin(true);
        else {halt();state=Off;}
    }
    void clearOffer(){
        offer={};KillTimer(hwnd,5);pressed=0;InvalidateRect(hwnd,nullptr,FALSE);
    }
    void startAccepted(Offer o){
        current=o.index;ticket=o.time;directOnly=o.direct;
        connect();InvalidateRect(hwnd,nullptr,FALSE);
    }
    void found(unsigned i,long long value){
        if(!value)return;
        bool skip=value<=-directFlag;
        if(skip)value+=directFlag;
        if(pairing()){
            if(value<0){ticket=-value;directOnly=skip;}
            else pending.last=value;
            if(state==Pending){state=Matched;expand(false);show();}
            return;
        }
        if(!saved || i>=phones.count)return;
        auto& record=phones.items[i].record;
        if(value<0){
            if(!record.accept(-value,ticketNow()))return;
            if(!store(path,phones)){
                error=L"无法保存连接记录，请检查 Data 文件夹。";
                if(!helper)fail(L"无法保存连接记录，请检查 Data 文件夹。");
                return;
            }
            Offer attempt{i,-value,skip};
            if(helper){
                if(next.time){
                    if(next.index==i)next=attempt;
                }else if(i==current){
                    if(!offer.time){next=attempt;SetEvent(cancel);}
                }else if(!offer.time || offer.index==i){
                    leaveList();offer=attempt;show(false);FlashWindow(hwnd,TRUE);
                    SetTimer(hwnd,5,45000,nullptr);
                }
                return;
            }
            if(offer.time){
                if(offer.index==i)offer=attempt;
                return;
            }
            if(state==Request && current!=i)return;
            leaveList();KillTimer(hwnd,3);current=i;ticket=-value;directOnly=skip;state=Request;
            if(!record.manual){connect();InvalidateRect(hwnd,nullptr,FALSE);return;}
            show(false);FlashWindow(hwnd,TRUE);SetTimer(hwnd,3,45000,nullptr);return;
        }
        const auto now=slot();
        if(value<=record.last || value<now-1 || value>now+1)return;
        record.last=value;
        const auto tick=GetTickCount64();
        const bool repeated=seen[i] && tick-seen[i]<75000;
        seen[i]=tick;
        if(managing)InvalidateRect(hwnd,nullptr,FALSE);
        if(repeated || helper || offer.time || state==Request || managing)return;
        if(!store(path,phones)){fail(L"无法保存发现记录，请检查 Data 文件夹。");return;}
        current=i;state=Nearby;
        show(false);FlashWindow(hwnd,TRUE);SetTimer(hwnd,3,15000,nullptr);
    }
    void close(){
        if(pairing())cancelPair();
        leaveList();clearOffer();
        if(saved && state!=Failed){
            if(state==Request){KillTimer(hwnd,3);resetLink(L"已忽略连接请求。");}
            if(state==Nearby)state=Listening;
            ShowWindow(hwnd,SW_HIDE);
        }else DestroyWindow(hwnd);
    }
    void manageClick(int id){
        if(id==6){leaveList();return;}
        if(id==7 && !helper && phones.count<maxPhones){begin(false);return;}
        if(id==8){page=1-page;return;}
        if(id==9){stopEdit();error.clear();return;}
        if(id==10 && (input || removing)){
            Phones copy=phones;
            if(input){
                wchar_t buf[25]{};GetWindowTextW(input,buf,25);
                wstring s=buf;auto first=s.find_first_not_of(L" \t　");
                if(first==wstring::npos){error=L"请输入手机名称。";return;}
                s=s.substr(first,s.find_last_not_of(L" \t　")-first+1);
                for(unsigned i=0;i<copy.count;i++)if(i!=editing && s==name(i)){
                    error=L"名称已使用，请换一个。";return;
                }
                wcscpy_s(copy.items[editing].name,s.c_str());
            }else{
                if(helper)return;
                copy.erase(editing);
            }
            bool ok=copy.count?store(path,copy):DeleteFileW(path.c_str())!=0;
            if(!ok){error=L"保存失败，请检查 Data 文件夹。";return;}
            const bool removed=removing;
            phones=copy;stopEdit();error.clear();
            if(removed){
                current=0;SecureZeroMemory(seen,sizeof(seen));
                saved=phones.count!=0;cancelPair();
                if(saved && state==Listening){managing=true;page=0;expand(true);}
            }
            return;
        }
        if(id<20 || input || removing)return;
        unsigned i=(id-20)/3;
        if(i>=phones.count)return;
        editing=i;error.clear();
        switch((id-20)%3){
        case 0:{
            auto& policy=phones.items[i].record.manual;
            policy=!policy;
            if(!store(path,phones)){policy=!policy;error=L"设置未保存，请检查 Data 文件夹。";}
            break;
        }
        case 1:
            input=CreateWindowExW(0,L"EDIT",name(i),WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
                int(45*scale),int(179*scale),int(338*scale),int(32*scale),hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
            if(!input){error=L"无法打开名称编辑框。";return;}
            font=CreateFontW(-int(17*scale),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Microsoft YaHei UI");
            SendMessageW(input,WM_SETFONT,(WPARAM)font,TRUE);
            SendMessageW(input,EM_SETLIMITTEXT,24,0);SendMessageW(input,EM_SETSEL,0,-1);SetFocus(input);break;
        case 2:if(!helper)removing=true;break;
        }
    }
    void click(int id){
        if(id==3){close();return;}
        if(offer.time){
            if(id!=1 && id!=2)return;
            auto chosen=offer;clearOffer();
            if(id==1 && chosen.time>=ticketNow()-13){
                if(helper){next=chosen;SetEvent(cancel);}
                else startAccepted(chosen);
            }else if(id==1)error=L"请求已过期，请用手机重新连接。";
            return;
        }
        if(managing){manageClick(id);return;}
        if(id==6 && saved && !pairing() && state!=Failed && state!=Request){
            KillTimer(hwnd,3);if(state==Nearby)state=Listening;
            managing=true;page=current/4;error.clear();expand(true);return;
        }
        if(id==7 && state==Listening && !helper && phones.count<maxPhones){begin(false);return;}
        if(id==4 && state==Pending){manual=!manual;expand(!manual);return;}
        if(state==Request){
            if(id!=1 && id!=2)return;
            KillTimer(hwnd,3);
            if(id==1)connect();else resetLink(L"已忽略连接请求。");
            return;
        }
        if(helper){if(id==1){next={};resetLink(L"已停止连接。");}return;}
        if(id==2 || state==Pending){cancelPair();return;}
        if(state==Matched){
            CreateDirectoryW(dir.c_str(),nullptr);
            Phones copy=phones;
            if(copy.count>=maxPhones){cancelPair();return;}
            auto label=copy.nextName();auto& item=copy.items[copy.count++];
            item.record=pending;wcscpy_s(item.name,label.c_str());
            if(!store(path,copy)){fail(L"无法保存密钥，请检查 Data 文件夹权限。");return;}
            auto t=ticket;auto direct=directOnly;
            saved=true;current=copy.count-1;begin(true);
            if(state==Listening && t>0 && t>=ticketNow()-13)found(current,-t-(direct?directFlag:0));
        }else if(state==Nearby || state==Listening){if(embedded)close();else DestroyWindow(hwnd);}
        else begin(saved);
    }
    void listView(ui::Canvas& c){
        auto action=[&](int id,ui::Box b,const wstring& label,bool solid=false){
            if(id)c.link(id,b);
            c.box(b,10,solid?ui::pine:hot==id && id?c.theme.hover:ui::bg);
            c.text(label,b,14,solid?ui::white:id?ui::pine:ui::dim,true,1);
        };
        c.text(L"我的手机",{24,12,170,48},20,ui::dark,true);
        c.text(std::to_wstring(phones.count)+L" / 8",{177,15,74,42},14,ui::dim);
        c.button(3,{378,16,40,40},ui::Glyph::Close,L"收起到后台");
        if(input || removing){
            c.box({22,84,386,225},16,ui::bg);
            c.text(input?L"修改手机名称":L"解除这台手机的绑定？",{39,102,352,48},18,ui::pine,true);
            if(input){
                c.box({36,169,357,52},9,ui::white);
                c.text(L"最多 24 个字符，仅在这台电脑上显示。",{39,230,351,44},14,ui::dim);
            }else{
                c.text(name(editing),{39,163,350,50},17,ui::dark,true);
                c.text(L"再次连接需要在手机上清除配对并重新扫码。",{39,227,352,48},14,ui::dim);
            }
            action(9,{22,400,150,44},L"取消");
            action(10,{198,400,210,44},input?L"保存名称":L"确认解绑",true);
        }else{
            if(phones.count>4)action(8,{268,17,96,37},page?L"上一页":L"下一页");
            for(unsigned i=page*4;i<phones.count && i<page*4+4;i++){
                float y=73.f+70*(i%4);
                c.box({20,y,390,64},12,ui::bg);
                c.text(name(i),{32,y+4,145,31},15,ui::dark,true);
                bool active=helper && current==i;
                auto status=active?(state==Online?L"已连接":L"连接中"):seen[i] && GetTickCount64()-seen[i]<75000?L"附近":L"未连接";
                c.text(status,{32,y+32,135,24},13,active?ui::pine:ui::dim);
                int id=20+int(i)*3;
                action(id,{177,y+12,96,40},phones.items[i].record.manual?L"每次询问":L"自动接受");
                action(id+1,{274,y+12,64,40},L"改名");
                action(helper?0:id+2,{340,y+12,61,40},L"解绑");
            }
            action(6,{22,400,126,44},L"返回");
            bool add=!helper && phones.count<maxPhones;
            action(add?7:0,{164,400,244,44},phones.count>=maxPhones?L"已满 8 台":L"＋  添加手机",add);
        }
        c.text(!error.empty()?error:input || removing?L"":helper?L"断开当前连接后可添加或解绑手机。":L"点击接受方式，单独设置每台手机。",{22,354,386,36},13,error.empty()?ui::dim:ui::red,false,1);
    }
    void paint(){
        if(!cookie){
            Gdiplus::GdiplusStartupInput opts;
            if(Gdiplus::GdiplusStartup(&cookie,&opts,nullptr)!=Gdiplus::Ok){DestroyWindow(hwnd);return;}
        }
        PAINTSTRUCT ps{};
        HDC dc=BeginPaint(hwnd,&ps);
        RECT r;GetClientRect(hwnd,&r);
        {
            Gdiplus::Bitmap buffer(r.right,r.bottom,PixelFormat32bppPARGB);
            Gdiplus::Graphics g(&buffer);g.Clear(Gdiplus::Color(ui::white));
            ui::Canvas c(g,hits,hot,r.right,r.bottom,scale);
            if(managing)listView(c);
            else{
            c.icon(ui::Glyph::Camera,38,37,25,ui::pine);
            c.text(L"无线摄像头",{60,14,210,46},19,ui::dark,true);
            if(saved && !offer.time && !pairing() && state!=Failed && state!=Request){
                ui::Box policy{224,19,149,36};
                c.link(6,policy);c.box(policy,10,hot==6?c.theme.hover:ui::bg);
                c.text(L"管理手机  ·  "+std::to_wstring(phones.count),policy,14,ui::pine,true,1);
            }else c.text(L"无线拍照",{264,15,110,44},13,ui::dim);
            c.button(3,{378,16,40,40},ui::Glyph::Close,saved && state!=Failed?L"收起到后台":L"关闭");
            const bool qr=state==Pending && !manual;
            if(qr){
                c.text(L"用拾光 Companion 扫码配对",{18,69,394,34},17,ui::pine,true,1);
                c.text(L"3 分钟内有效 · 请勿分享",{18,101,394,26},13,ui::dim,false,1);
                PairQr matrix(pending.key,expires);
                auto savedState=g.Save();
                g.ResetTransform();
                g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
                g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
                int unit=std::max(1,int(260*scale/37));
                int left=(r.right-29*unit)/2,top=(int(516*scale)-29*unit)/2;
                Gdiplus::SolidBrush brush(Gdiplus::Color(0xff101c20));
                for(int y=0;y<29;y++)for(int x=0;x<29;x++)
                    if(matrix.black[y][x])g.FillRectangle(&brush,left+x*unit,top+y*unit,unit,unit);
                g.Restore(savedState);
            }
            if(!qr)c.box({22,72,386,142},14,ui::bg);
            const wchar_t* title[]={L"添加 Android 手机",L"在手机上输入下方密钥",L"已匹配，请确认是你的手机",L"正在等待已配对的手机",L"发现已配对的手机",L"设备发现已暂停",L"已配对的手机请求连接",L"正在建立无线连接",L"手机已连接"};
            if(!qr)c.text(offer.time?L"切换无线摄像头？":title[state],{39,82,355,36},17,ui::pine,true);
            wstring line,sub,button,other;
            switch(state){
            case Off:line=L"打开拾光 Companion，保持在前台。";sub=L"点击手机上的「扫码配对」即可。";button=L"生成配对二维码";break;
            case Pending:{
                button=L"取消配对";if(qr)break;
                wchar_t part[8]{};
                for(int i=0;i<16;i++){
                    swprintf_s(part,L"%02X",unsigned(pending.key[i]));
                    (i<8?line:sub)+=part;
                    if(i%2 && i!=7 && i!=15)(i<8?line:sub)+=L"   ";
                }
                break;
            }
            case Matched:line=L"已验证手机广播的临时标识。";sub=L"确认后自动接受此手机，可改为每次询问。";button=L"确认并启用";other=L"拒绝";break;
            case Listening:line=error.empty()?L"配对密钥已保存在本机。":error;sub=L"打开手机拾光，或在手机点「连接电脑」。";button=embedded?L"后台等待":L"退出发现";other=L"管理手机";break;
            case Nearby:line=L"已验证配对，等待手机连接。";sub=L"在手机点击「连接电脑」继续。";button=embedded?L"知道了":L"退出发现";other=L"管理手机";break;
            case Request:line=L"允许通过局域网或临时 Wi-Fi 连接？";sub=L"连接后可从手机发送照片。";button=L"允许连接";other=L"忽略";break;
            case Connecting:line=ready?L"请在手机的系统弹窗中确认连接。":L"正在查找可用网络…";sub=L"请保持手机应用在前台。";button=L"取消连接";break;
            case Online:line=L"已通过双向身份验证。";sub=L"请在手机上控制预览和拍照。";button=L"断开连接";break;
            case Failed:line=error;sub=L"请保持两台设备的系统时间同步。";button=L"重试";break;
            }
            if(offer.time){
                line=L"请求连接  ·  "+wstring(name(offer.index));
                sub=helper?wstring(L"切换将断开 ")+name(current):L"之前的连接已结束。";
                other=L"忽略";button=L"允许切换";
            }else if(next.time){line=L"正在释放上一台手机的连接…";sub=name(next.index);}
            else if(state==Listening){
                line=error.empty()?L"已绑定 "+std::to_wstring(phones.count)+L" 台手机":error;
                sub=L"在已绑定的手机上打开拾光即可连接。";
                other=phones.count<maxPhones?L"＋  添加手机":L"管理手机";
            }else if(state==Online || state==Connecting || state==Nearby || state==Request){
                if(state==Connecting)sub=line;
                line=name(current);
                if(state==Nearby)other=L"管理手机";
            }else if(state==Matched)line=L"新设备将保存为「"+phones.nextName()+L"」。";
            c.text(line,{39,120,355,35},state==Pending?19.f:14.f,ui::dark,state==Pending,0,state==Pending);
            c.text(sub,{39,156,355,35},state==Pending?19.f:14.f,ui::dark,state==Pending,0,state==Pending);
            if(state==Pending){SecureZeroMemory(line.data(),line.size()*2);SecureZeroMemory(sub.data(),sub.size()*2);}
            float y=qr?399.f:237.f;
            const ui::Box primary{246,y,162,44},secondary{22,y,194,44};
            c.link(1,primary);c.box(primary,11,hot==1?c.theme.hover:ui::pine);
            c.text(button,primary,15,ui::white,true,1);
            if(state==Pending){c.link(4,secondary);c.text(qr?L"改用手动输入":L"切回二维码",secondary,14,ui::pine,true,1);}
            else if(!other.empty()){c.link(!offer.time && (state==Listening || state==Nearby)?(state==Listening && phones.count<maxPhones?7:6):2,secondary);c.text(other,secondary,14,hot==2?ui::red:ui::dim,false,1);}
            else c.text(L"仅限本机 · 无需联网",secondary,13,ui::dim);
            }
            Gdiplus::Graphics out(dc);out.DrawImage(&buffer,0,0);
        }
        EndPaint(hwnd,&ps);
    }
    int hit(LPARAM l){
        for(auto& h:hits)if(h.box.Contains(GET_X_LPARAM(l)/scale,GET_Y_LPARAM(l)/scale))return h.id;
        return 0;
    }
    LRESULT event(UINT m,WPARAM w,LPARAM l){
        switch(m){
        case Show:if(saved && state==Failed)begin(true);show();return 0;
        case Found:if(w==scan.generation && scan.active && (UINT_PTR)l<scan.active->count)found(unsigned(l),scan.active->phones[l].take());return 0;
        case Stopped:if(w==scan.generation)fail(L"蓝牙扫描中断，请打开蓝牙后重试。");return 0;
        case progressMessage:
            if(helper && w==helperId && state==Connecting){
                ready=true;if(l==2)state=Online;InvalidateRect(hwnd,nullptr,FALSE);
            }
            return 0;
        case WM_TIMER:
            if(w==4){
                if(helper && WaitForSingleObject(helper,0)==WAIT_OBJECT_0){
                    DWORD code=0;GetExitCodeProcess(helper,&code);
                    const auto follow=next;next={};
                    resetLink(code==0?L"手机已断开。":code==3?L"无法组网，请检查 Wi-Fi 和移动热点。":
                       code==4?L"临时网络端口不可用。":code==5?L"未收到手机连接，请检查防火墙。":L"连接已结束，请重试。");
                    if(follow.time && follow.time>=ticketNow()-13)startAccepted(follow);
                }
                return 0;
            }
            if(w==3 && state==Request)resetLink(L"连接请求已过期。");
            KillTimer(hwnd,w);
            if(w==1 && scan.watcher && scan.watcher.Status()!=ble::BluetoothLEAdvertisementWatcherStatus::Started)
                fail(L"扫描未就绪，请检查蓝牙和系统权限。");
            if(w==2 && pairing()){cancelPair();error=L"配对已超时，请重新生成密钥。";InvalidateRect(hwnd,nullptr,FALSE);}
            if(w==5)clearOffer();
            if(w==3 && state==Nearby){state=Listening;if(embedded)ShowWindow(hwnd,SW_HIDE);InvalidateRect(hwnd,nullptr,FALSE);}
            return 0;
        case WM_PAINT:paint();return 0;
        case WM_LBUTTONDOWN:
            pressed=hit(l);
            if(pressed)SetCapture(hwnd);
            else SendMessageW(hwnd,WM_NCLBUTTONDOWN,HTCAPTION,0);
            return 0;
        case WM_MOUSEMOVE:if(hot!=hit(l)){hot=hit(l);InvalidateRect(hwnd,nullptr,FALSE);}return 0;
        case WM_LBUTTONUP:{
            int id=pressed;pressed=0;ReleaseCapture();
            if(id && id==hit(l)){click(id);if(IsWindow(hwnd))InvalidateRect(hwnd,nullptr,FALSE);}
            return 0;
        }
        case WM_KEYDOWN:
            if(w==VK_ESCAPE){
                if(removing || input)manageClick(9);
                else if(managing)leaveList();
                else if(pairing())cancelPair();
                else close();
                if(IsWindow(hwnd))InvalidateRect(hwnd,nullptr,FALSE);
            }
            return 0;
        case WM_CLOSE:close();return 0;
        case WM_DESTROY:halt();PostQuitMessage(0);return 0;
        }
        return DefWindowProcW(hwnd,m,w,l);
    }
};
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
    auto p=(Panel*)GetWindowLongPtrW(h,GWLP_USERDATA);
    if(!p)return DefWindowProcW(h,m,w,l);
    try{return p->event(m,w,l);}catch(...){p->fail(L"设备发现异常，请重试。");return 0;}
}
int run(HINSTANCE instance,const wchar_t* args){
    HANDLE parent=nullptr;
    bool background=wcsncmp(args,L"--auto ",7)==0;
    if(background || wcsncmp(args,L"--open ",7)==0){
        parent=OpenProcess(SYNCHRONIZE,FALSE,wcstoul(args+7,nullptr,10));
        if(!parent)return 1;
    }
    Panel panel;panel.embedded=parent!=nullptr;
    wchar_t exe[MAX_PATH]{};
    if(GetModuleFileNameW(nullptr,exe,MAX_PATH)>=MAX_PATH)return 1;
    panel.exe=exe;
    panel.dir=wstring(exe).substr(0,wstring(exe).find_last_of(L"\\/"))+L"\\Data";
    panel.path=panel.dir+L"\\Discovery.bin";
    panel.saved=GetFileAttributesW(panel.path.c_str())!=INVALID_FILE_ATTRIBUTES;
    if(background && !panel.saved)return 0;
    WNDCLASSW wc{};wc.lpfnWndProc=proc;wc.hInstance=instance;wc.lpszClassName=cls;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.style=CS_DROPSHADOW;
    if(!RegisterClassW(&wc))return 2;
    RECT work{};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    panel.scale=GetDpiForSystem()/96.f;
    int width=int(430*panel.scale),height=int(305*panel.scale);
    auto h=CreateWindowExW(WS_EX_TOPMOST,cls,L"拾光 · 无线摄像头",WS_POPUP|WS_SYSMENU|WS_CLIPCHILDREN,
        work.right-width-18,work.bottom-height-18,width,height,nullptr,nullptr,instance,nullptr);
    if(!h)return 3;
    panel.hwnd=h;SetWindowLongPtrW(h,GWLP_USERDATA,(LONG_PTR)&panel);
    DWORD round=2;DwmSetWindowAttribute(h,static_cast<DWMWINDOWATTRIBUTE>(33),&round,sizeof(round));
    SetWindowDisplayAffinity(h,0x11);
    if(background)ShowWindow(h,SW_HIDE);
    if(panel.saved)panel.begin(true);
    if(!background)panel.show();
    MSG msg;
    for(;;){
        auto result=MsgWaitForMultipleObjectsEx(parent?1:0,&parent,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(result==WAIT_FAILED || (parent && result==WAIT_OBJECT_0)){DestroyWindow(h);break;}
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            if(msg.message==WM_QUIT)return 0;
            if(panel.input && msg.hwnd==panel.input && msg.message==WM_KEYDOWN && (msg.wParam==VK_RETURN || msg.wParam==VK_ESCAPE)){
                panel.manageClick(msg.wParam==VK_RETURN?10:9);InvalidateRect(h,nullptr,FALSE);continue;
            }
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
    }
    return 0;
}
}
int wireless::discover(HINSTANCE instance,const wchar_t* args){
    HANDLE mutex=CreateMutexW(nullptr,FALSE,L"Local\\LumiSnap.Discovery.v1");
    if(!mutex)return 1;
    if(GetLastError()==ERROR_ALREADY_EXISTS){
        if(wcsncmp(args,L"--auto ",7)!=0)if(auto h=FindWindowW(cls,nullptr))PostMessageW(h,Show,0,0);
        return 0;
    }
    try{
        winrt::init_apartment();
        return run(instance,args);
    }catch(...){return 1;}
}
