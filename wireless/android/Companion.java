package io.github.yzyjc.lumisnap;

import android.app.Activity;
import android.os.*;
import android.bluetooth.*;
import android.bluetooth.le.*;
import android.security.keystore.*;
import android.view.*;
import android.widget.*;
import android.graphics.Typeface;
import android.content.pm.PackageManager;
import android.Manifest;
import java.security.KeyStore;
import java.util.Arrays;
import javax.crypto.SecretKey;
import javax.crypto.spec.SecretKeySpec;

public final class Companion extends Activity {
    static final String ALIAS="LumiSnap.discovery.v1";
    final Handler timer=new Handler(Looper.getMainLooper());
    KeyStore vault;
    EditText code;
    TextView status;
    Button action,forget,scan,manual,connect;
    Direct direct;
    Photo photo;
    RearLenses rear;
    int photoMode=CameraModes.STANDARD;
    Button modes;
    Button capture;
    Switch auto;
    boolean launchPending,previewPending,resumed,diagnosticStart;
    boolean automatic(){return paired && auto.isChecked() && Build.VERSION.SDK_INT>=29;}
    void autoLaunch(){
        if(!resumed || !visible || !hasWindowFocus() || isFinishing() || isDestroyed())return;
        if(external || reading)return;
        if(resumeUntil!=0 && direct==null){
            launchPending=false;retryLink=false;requestLink();return;
        }
        if(pending!=null){
            if(direct==null && retryLink){retryLink=false;requestLink();}
            else if(direct!=null && direct.online && !queued && !uncertain)sendPending();
            return;
        }
        if(restore && direct!=null && direct.online && photo==null){
            restore=false;previewPending=false;
            if(checkSelfPermission(Manifest.permission.CAMERA)==PackageManager.PERMISSION_GRANTED){
                openPhoto();
                if(photo!=null){
                    photo.startShared=restoreShare;photo.selected=resumeLens;photo.zoom=resumeZoom;
                }
            }
            return;
        }
        if(launchPending && automatic() && direct==null && scanner==null){
            launchPending=false;paused=false;requestLink();
        }
        if(previewPending && automatic() && direct!=null && direct.online && photo==null){
            previewPending=false;
            if(checkSelfPermission(Manifest.permission.CAMERA)!=PackageManager.PERMISSION_GRANTED){
                requestPermissions(new String[]{Manifest.permission.CAMERA},10);return;
            }
            openPhoto();
        }
    }
    void authenticated(){
        LinkService.hold(this);
        connect.setText("断开连接");
        stop();
        previewPending=pending==null && !reading && automatic();
        pendingUi();
        autoLaunch();
    }
    @Override public void onWindowFocusChanged(boolean focus){
        super.onWindowFocusChanged(focus);
        if(focus)autoLaunch();
    }
    @Override public void onResume(){super.onResume();resumed=true;if(direct!=null)direct.background(false);autoLaunch();}
    long ticket;
    boolean typing;
    Scanner scanner;
    ScrollView scroll;
    BluetoothLeAdvertiser radio;
    AdvertiseCallback callback;
    boolean visible,paused,paired;
    int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    void add(LinearLayout root,TextView v,String text,int size,int color) {
        v.setText(text);v.setTextColor(color);v.setTextSize(size);
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
        lp.topMargin=dp(12);
        if(v instanceof Button && !(v instanceof Switch)){
            Style.button(this,(Button)v,Style.white,Style.pine,15);
            v.setMinHeight(dp(52));
        }
        root.addView(v,lp);
    }
    @Override public void onCreate(Bundle b) {
        super.onCreate(b);
        if(getIntent().getBooleanExtra("verifyDecoder",false)){
            new Thread(()->{
                try(java.io.InputStream in=getAssets().open("sample.y")){
                    byte[] data=new byte[296*296];
                    new java.io.DataInputStream(in).readFully(data);
                    String decoded=PairCode.read(data,296,296);
                    boolean ok=java.util.Arrays.equals(PairCode.key(decoded,1799999900L),Beacon.parse("000102030405060708090a0b0c0d0e0f"));
                    android.util.Log.i("LumiScan","fixture="+ok);
                }catch(Throwable e){android.util.Log.e("LumiScan","public fixture error",e);}
            }).start();
        }
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        scroll=new ScrollView(this);
        getWindow().setStatusBarColor(Style.base);getWindow().setNavigationBarColor(Style.white);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR|View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
        Style.insets(scroll);scroll.setBackgroundColor(Style.base);scroll.setClipToPadding(true);
        LinearLayout root=new LinearLayout(this);root.setOrientation(LinearLayout.VERTICAL);
        scroll.addOnLayoutChangeListener((v,l,t,r,bottom,ol,ot,orr,ob)->{
            int side=Math.max(dp(22),(r-l-dp(500))/2);
            root.setPadding(side,dp(26),side,dp(30));
        });
        scroll.addView(root);
        LinearLayout brand=new LinearLayout(this);brand.setGravity(Gravity.CENTER_VERTICAL);root.addView(brand);
        brand.addView(new Style.Lens(this,false),new LinearLayout.LayoutParams(dp(36),dp(36)));
        TextView name=new TextView(this);name.setText("拾光  LumiSnap");name.setTypeface(Typeface.DEFAULT_BOLD);
        name.setTextSize(17);name.setTextColor(Style.ink);name.setPadding(dp(12),0,0,0);brand.addView(name);
        TextView title=new TextView(this);add(root,title,"无线摄像头",29,Style.ink);
        title.setTypeface(Typeface.DEFAULT_BOLD);title.setPadding(0,dp(16),0,0);
        LinearLayout link=new LinearLayout(this);link.setOrientation(LinearLayout.VERTICAL);
        link.setBackground(Style.panel(this,Style.white,22,Style.line));link.setPadding(dp(18),dp(7),dp(18),dp(18));
        LinearLayout.LayoutParams box=new LinearLayout.LayoutParams(-1,-2);box.topMargin=dp(20);root.addView(link,box);
        TextView label=new TextView(this);add(link,label,"电脑连接",13,Style.dim);
        status=new TextView(this);add(link,status,"",17,Style.ink);status.setTypeface(Typeface.DEFAULT_BOLD);
        status.setLineSpacing(dp(3),1);status.setPadding(0,0,0,dp(5));
        scan=new Button(this);add(link,scan,"扫码配对",16,0xffffffff);
        Style.button(this,scan,Style.pine,Style.white,15);
        manual=new Button(this);add(link,manual,"手动输入密钥",15,0xff12584e);
        manual.setOnClickListener(v->{typing=!typing;refresh();});
        scan.setOnClickListener(v->{
            if(checkSelfPermission(Manifest.permission.CAMERA)==PackageManager.PERMISSION_GRANTED)openScan();
            else requestPermissions(new String[]{Manifest.permission.CAMERA},8);
        });
        code=new EditText(this);add(link,code,"",18,0xff153731);
        code.setHint("输入电脑显示的 32 位配对密钥");
        code.setInputType(0x91);code.setSaveEnabled(false);
        code.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        action=new Button(this);add(link,action,"",16,0xffffffff);
        Style.button(this,action,Style.mint,Style.pine,15);
        auto=new Switch(this);add(root,auto,"打开应用自动连接并预览",16,0xff12584e);
        Style.toggle(auto);auto.setPadding(dp(16),dp(12),dp(16),dp(12));
        auto.setBackground(Style.panel(this,Style.white,15,Style.line));
        auto.setMinHeight(dp(62));auto.setVisibility(View.GONE);
        auto.setChecked(getPreferences(0).getBoolean("autoPreview",false));
        auto.setOnCheckedChangeListener((v,on)->{
            getPreferences(0).edit().putBoolean("autoPreview",on).apply();
            action.setVisibility(on || !paired?View.GONE:View.VISIBLE);
            launchPending=on && paired && direct==null;
            previewPending=on && direct!=null && direct.online;
            if(!on && direct!=null)disconnect("自动预览已关闭");
            if(on)autoLaunch();
        });
        connect=new Button(this);add(link,connect,"连接电脑",16,0xff12584e);
        Style.button(this,connect,Style.mint,Style.pine,15);connect.setVisibility(View.GONE);
        connect.setOnClickListener(v->{
            if(direct!=null)disconnect("已断开");else requestLink();
        });
        capture=new Button(this);add(link,capture,"打开相机拍照",16,0xffffffff);
        Style.button(this,capture,Style.pine,Style.white,15);capture.setVisibility(View.GONE);
        capture.setOnClickListener(v->{
            if(pending!=null){
                if(direct==null)requestLink();else if(direct.online)sendPending();
                return;
            }
            if(checkSelfPermission(Manifest.permission.CAMERA)==PackageManager.PERMISSION_GRANTED)openPhoto();
            else requestPermissions(new String[]{Manifest.permission.CAMERA},10);
        });
        forget=new Button(this);
        modes=new Button(this);add(root,modes,"检查相机能力",15,0xff12584e);
        TextView capabilities=new TextView(this);add(root,capabilities,"",14,0xff153731);
        capabilities.setBackground(Style.panel(this,Style.white,15,Style.line));
        capabilities.setPadding(dp(16),dp(16),dp(16),dp(16));
        capabilities.setVisibility(View.GONE);
        TextView info=new TextView(this);add(root,info,"切到后台会关闭取景并保留连接。点断开或划掉拾光即可结束。",13,Style.dim);
        info.setLineSpacing(dp(3),1);info.setPadding(dp(5),dp(4),dp(5),0);
        add(root,forget,"解除配对",14,Style.dim);Style.button(this,forget,Style.base,0xffa04338,14);
        modes.setOnClickListener(v->{
            boolean diagnostic=getIntent().getBooleanExtra("checkModes",false);
            getIntent().removeExtra("checkModes");
            modes.setEnabled(false);capabilities.setVisibility(View.VISIBLE);capabilities.setText("查询中…");
            new Thread(()->{
                java.util.LinkedHashMap<String,Integer> options=new java.util.LinkedHashMap<>();
                String summary=CameraModes.describe(getSystemService(android.hardware.camera2.CameraManager.class),options);
                runOnUiThread(()->{
                    if(isFinishing() || isDestroyed())return;
                    capabilities.setText(summary);modes.setEnabled(true);
                    scroll.post(()->scroll.fullScroll(View.FOCUS_DOWN));
                    if(options.size()>1 && !diagnostic && visible && photo==null && scanner==null)
                        chooseMode(options);
                });
            },"CameraModes").start();
        });
        diagnosticStart=getIntent().getBooleanExtra("checkModes",false);
        if(diagnosticStart)modes.performClick();
        setContentView(scroll);
        try {
            vault=KeyStore.getInstance("AndroidKeyStore");vault.load(null);
            paired=vault.containsAlias(ALIAS);
        } catch(Exception e){status.setText("系统密钥库不可用");action.setEnabled(false);forget.setEnabled(false);scan.setEnabled(false);manual.setEnabled(false);return;}
        action.setOnClickListener(v->{
            if(callback!=null){paused=true;stop();status.setText("广播已停止");return;}
            if(!paired) {
                byte[] raw=Beacon.parse(code.getText().toString());
                if(raw==null){status.setText("请核对密钥，应为 32 个十六进制字符");return;}
                saveKey(raw);return;
            }
            paused=false;refresh();start();
        });
        forget.setOnClickListener(v->new android.app.AlertDialog.Builder(this)
            .setTitle("解除与电脑的配对？").setMessage("再次连接时，需要重新扫描电脑上的配对码。")
            .setNegativeButton("取消",null).setPositiveButton("解除配对",(dlg,id)->{
            clearPending();stop();try {vault.deleteEntry(ALIAS);paired=false;getPreferences(0).edit().remove(Direct.CHANNEL).remove(Direct.DELAY).apply();auto.setChecked(false);typing=false;refresh();}
            catch(Exception e){status.setText("清除失败，请重试");}
        }).show());
        refresh();
    }
    void chooseMode(java.util.LinkedHashMap<String,Integer> options){
        String[] names=options.keySet().toArray(new String[0]);
        new android.app.AlertDialog.Builder(this).setTitle("后置主摄 · 本次拍摄模式")
            .setItems(names,(dialog,index)->{
                photoMode=options.get(names[index]);
                modes.setText("拍摄模式 · "+names[index]);
            }).setNegativeButton("取消",null).show();
    }
    boolean external,restore,restoreShare,reading,queued,retryLink,uncertain;
    long resumeUntil;
    float resumeZoom=1;
    String resumeLens;
    byte[] pending;
    int operation;
    void pendingUi(){
        boolean active=direct!=null && direct.online;
        capture.setVisibility(active?View.VISIBLE:View.GONE);
        capture.setEnabled(!reading && !queued);
        capture.setText(pending==null?"打开相机拍照":queued?"正在发送…":"重新发送照片");
    }
    void clearPending(){
        ++operation;resumeUntil=0;
        if(pending!=null)Arrays.fill(pending,(byte)0);
        pending=null;reading=queued=retryLink=uncertain=false;
        if(external){external=false;OneShot.clear(this);}
        pendingUi();
    }
    void sendPending(){
        if(pending==null || queued || direct==null || !direct.online)return;
        queued=direct.offer(pending);retryLink=false;
        if(queued)android.util.Log.i("LumiLens","system_photo_queued");
        else uncertain=true;
        status.setText(queued?"正在加密发送系统相机原片…":"发送队列已满，点下方按钮重试");
        pendingUi();
    }
    void systemReceipt(byte[] bytes,boolean opened){
        if(bytes!=pending)return;
        if(opened)clearPending();
        else{queued=false;uncertain=true;pendingUi();}
    }
    void linkLost(String note){
        // A transport failure must not revoke the URI of a camera that is still open.
        if(queued){queued=false;uncertain=true;}
        // Android may defer the socket failure until *after* the screen wakes.
        boolean old=direct!=null && direct.online && direct.grace && direct.parked;
        boolean fallback=direct!=null && direct.rejoining && !direct.online && resumed && visible && !external;
        boolean wasRestoring=restore;
        releaseLink(note);
        if(old){
            resumeUntil=SystemClock.elapsedRealtime()+55000;
            restore=wasRestoring;
            android.util.Log.i("LumiLink","sleep_rejoin_pending");
        }else if(fallback){
            restore=wasRestoring;
            android.util.Log.i("LumiLink","rejoin_fallback");
            requestLink();return;
        }
        if(pending!=null)status.setText(uncertain?"照片未确认送达，请重连后点重新发送":"原片暂存在内存中，请重新连接电脑");
    }
    void systemCamera(){
        if(photo==null || photo.busy || direct==null || !direct.online || external)return;
        try{
            android.content.Intent intent=new android.content.Intent(android.provider.MediaStore.ACTION_IMAGE_CAPTURE);
            android.net.Uri uri=OneShot.begin(this);
            intent.putExtra(android.provider.MediaStore.EXTRA_OUTPUT,uri);
            intent.setClipData(android.content.ClipData.newRawUri("LumiSnap",uri));
            intent.addFlags(android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION|android.content.Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            external=true;android.util.Log.i("LumiLens","system_start");
            stopPhoto("请在系统相机中确认照片，确认后发送至电脑");
            startActivityForResult(intent,42);

        }catch(Exception e){
            external=false;OneShot.clear(this);
            status.setText("无法启动系统相机，请使用拾光相机");
        }
    }
    @Override protected void onActivityResult(int request,int result,android.content.Intent data){
        super.onActivityResult(request,result,data);
        if(request!=42)return;
        android.net.Uri returned=data==null?null:data.getData();
        boolean readable=returned!=null && "content".equals(returned.getScheme()) &&
            (data.getFlags()&android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION)!=0;
        android.util.Log.i("LumiLens","system_result ok="+(result==RESULT_OK)+" active="+external+" online="+(direct!=null && direct.online)+" output="+(OneShot.file(this).length()>0)+" grant="+readable);
        if(!external)return;
        external=false;
        if(result!=RESULT_OK){
            OneShot.clear(this);
            status.setText("已取消，没有发送照片");return;
        }
        final int current=++operation;
        reading=true;previewPending=false;
        status.setText("正在读取系统相机原片…");capture.setEnabled(false);
        new Thread(()->{
            byte[] bytes=null;
            String error="系统相机未返回可用的 JPEG 原片";
            java.io.File tmp=OneShot.file(this);
            boolean useUri=tmp.length()<4 && readable;
            try(java.io.InputStream in=useUri?getContentResolver().openInputStream(returned):new java.io.FileInputStream(tmp)){
                java.io.ByteArrayOutputStream out=new java.io.ByteArrayOutputStream();
                byte[] buf=new byte[65536];int n;
                while((n=in.read(buf))>0){
                    if(out.size()+n>32*1024*1024)throw new java.io.EOFException();
                    out.write(buf,0,n);
                }
                byte[] b=out.toByteArray();
                if(b.length>=4 && (b[0]&255)==255 && (b[1]&255)==216)bytes=b;
                else if(b.length==0)error="系统相机没有交回原片，未发送";
                android.util.Log.i("LumiLens","system_read jpeg="+(bytes!=null)+" empty="+(b.length==0)+" alternate="+useUri);
            }catch(java.io.EOFException e){error="原片过大或不完整，未发送";}
            catch(Exception e){android.util.Log.i("LumiLens","system_read_failed "+e.getClass().getSimpleName());}
            final byte[] jpeg=bytes;final String note=error;
            runOnUiThread(()->{
                if(operation!=current || isDestroyed()){
                    if(jpeg!=null)Arrays.fill(jpeg,(byte)0);
                    return;
                }
                OneShot.clear(this);reading=false;
                if(jpeg==null){pendingUi();status.setText(note);return;}
                pending=jpeg;retryLink=direct==null;pendingUi();
                if(retryLink)status.setText("正在恢复连接，照片暂存在内存中");
                autoLaunch();
            });
        },"SystemPhoto").start();
    }
    void openPhoto(){
        if(direct==null || !direct.online || photo!=null || pending!=null || reading || external)return;
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_FULL_SENSOR);
        photo=new Photo(this);photo.startShared=automatic();setContentView(photo);
    }
    void stopPhoto(String note){
        if(photo==null)return;
        Photo old=photo;photo=null;old.close();setContentView(scroll);
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);
        if(note!=null)status.setText(note);
    }
    void openScan(){
        if(scanner!=null||paired)return;
        code.setText("");
        scanner=new Scanner(this);
        setContentView(scanner);
    }
    void stopScan(String why){
        if(scanner==null)return;
        Scanner old=scanner;scanner=null;old.close();
        setContentView(scroll);
        if(why!=null)status.setText(why);
    }
    @Override public void onBackPressed(){
        if(photo!=null)stopPhoto(null);else if(scanner!=null)stopScan(null);else super.onBackPressed();
    }
    @Override public void onPause(){
        resumed=false;
        if(photo!=null && !isFinishing()){
            restore=true;restoreShare=photo.sharing || photo.startShared;
            resumeLens=photo.selected;resumeZoom=photo.zoom;
        }
        stopPhoto(null);stopScan(null);
        if(direct!=null && !isFinishing())direct.background(true);
        super.onPause();
    }
    void saveKey(byte[] raw){
                try {
                    vault.setEntry(ALIAS,new KeyStore.SecretKeyEntry(new SecretKeySpec(raw,"HmacSHA256")),
                        new KeyProtection.Builder(KeyProperties.PURPOSE_SIGN).setDigests(KeyProperties.DIGEST_SHA256).build());
                    paired=true;code.setText("");
                } catch(Exception e){status.setText("无法保存到系统密钥库");return;}
                finally { Arrays.fill(raw,(byte)0); }
        paused=false;refresh();start();
    }
    void refresh(){
        auto.setVisibility(paired && Build.VERSION.SDK_INT>=29?View.VISIBLE:View.GONE);
        connect.setVisibility(paired && Build.VERSION.SDK_INT>=29?View.VISIBLE:View.GONE);
        scan.setVisibility(paired?View.GONE:View.VISIBLE);
        manual.setVisibility(paired?View.GONE:View.VISIBLE);
        manual.setText(typing?"收起手动输入":"手动输入密钥");
        action.setVisibility((paired && !automatic()) || typing?View.VISIBLE:View.GONE);
        code.setVisibility(paired||!typing?View.GONE:View.VISIBLE);forget.setVisibility(paired?View.VISIBLE:View.GONE);
        action.setText(paired?"开始广播":"保存密钥并广播");
        status.setText(paired?"密钥已保存":"在电脑拾光首页点「绑定手机」，生成配对二维码。");
    }
    @Override public void onStart(){
        super.onStart();visible=true;
        if(direct!=null && direct.online){
            LinkService.hold(this);
            android.util.Log.i("LumiLink","session_resumed");
        }
        if(external || direct!=null || pending!=null || reading)return;
        if(diagnosticStart){diagnosticStart=false;return;}
        launchPending=automatic() && direct==null;
        if(launchPending){
            status.setText("正在自动连接…");
            android.util.Log.i("LumiLink","auto_launch");
        }else if(paired && !paused)start();
    }
    @Override public void onStop(){
        visible=false;
        if(isFinishing())disconnect("已退出拾光");
        else if(direct!=null && direct.online){
            direct.background(true);
            android.util.Log.i("LumiLink","session_parked");
        }else if(direct!=null)linkLost("已停止连接");
        else stop();
        super.onStop();
    }
    @Override protected void onDestroy(){
        if(capture!=null){
            disconnect("已退出拾光");
        }
        super.onDestroy();
    }
    void requestLink(){
        if(!paired||!visible||direct!=null||Build.VERSION.SDK_INT<29)return;
        paused=false;
        if(Build.VERSION.SDK_INT>=31 && (checkSelfPermission(Manifest.permission.BLUETOOTH_ADVERTISE)!=0 ||
            checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)!=0)){
            requestPermissions(new String[]{Manifest.permission.BLUETOOTH_ADVERTISE,Manifest.permission.BLUETOOTH_CONNECT},11);return;
        }
        String permission=Build.VERSION.SDK_INT>=33?Manifest.permission.NEARBY_WIFI_DEVICES:Manifest.permission.ACCESS_FINE_LOCATION;
        if(checkSelfPermission(permission)!=PackageManager.PERMISSION_GRANTED){
            requestPermissions(Build.VERSION.SDK_INT>=33?new String[]{permission}:
                new String[]{Manifest.permission.ACCESS_COARSE_LOCATION,permission},9);return;
        }
        try{
            boolean reuse=resumeUntil>SystemClock.elapsedRealtime();
            resumeUntil=0;
            if(reuse){
                direct=new Direct(this,(SecretKey)vault.getKey(ALIAS,null),ticket);
                direct.rejoining=true;
                action.setEnabled(false);forget.setEnabled(false);connect.setText("取消恢复");
                android.util.Log.i("LumiLink","rejoin_previous");
                direct.request();return;
            }
            long now=System.currentTimeMillis()/5000;
            long previous=getPreferences(0).getLong("lastRequest",0);
            if(previous>=now+5 && previous<=now+6){
                status.setText("等待新的连接时段…");
                timer.postDelayed(()->{if(resumed && visible && direct==null)requestLink();},5100-System.currentTimeMillis()%5000);
                return;
            }
            ticket=Beacon.nextTicket(now,previous);
            if(!getPreferences(0).edit().putLong("lastRequest",ticket).commit()){
                status.setText("无法保存连接状态，请检查存储空间");return;
            }
            status.setText("正在寻找已配对的电脑…");
            direct=new Direct(this,(SecretKey)vault.getKey(ALIAS,null),ticket);
            action.setEnabled(false);forget.setEnabled(false);connect.setText("取消连接");
            start();
            if(callback==null)linkLost("连接广播未启动，请检查蓝牙");
        }catch(Exception e){linkLost("无法读取配对信息");}
    }
    void disconnect(String note){
        if(reading)OneShot.clear(this);
        clearPending();releaseLink(note);
    }
    void releaseLink(String note){
        LinkService.release(this);restore=false;
        previewPending=launchPending=false;stopPhoto(null);capture.setVisibility(View.GONE);
        if(direct!=null)direct.close();
        direct=null;stop();paused=true;
        action.setEnabled(true);forget.setEnabled(true);connect.setText(automatic()?"重新连接":"连接电脑");
        status.setText(note);
    }
    void stop(){
        timer.removeCallbacksAndMessages(null);
        AdvertiseCallback old=callback;callback=null;
        try{if(old!=null)radio.stopAdvertising(old);}catch(RuntimeException ignored){}
        if(paired)action.setText("开始广播");
        if(automatic())action.setVisibility(View.GONE);
    }
    @Override public void onRequestPermissionsResult(int req,String[] names,int[] grants){
        super.onRequestPermissionsResult(req,names,grants);
        if(req==11){
            if(grants.length==2 && grants[0]==0 && grants[1]==0)requestLink();
            else status.setText("需要附近设备权限才能连接");
            return;
        }
        if(req==10){
            if(grants.length==1 && grants[0]==0){if(automatic()){previewPending=true;autoLaunch();}else openPhoto();}
            else status.setText("需要相机权限才能拍照");
            return;
        }
        if(req==9){
            if(grants.length>0 && grants[grants.length-1]==0)requestLink();
            else status.setText("需要附近 Wi-Fi 设备权限才能直连");
            return;
        }
        if(req==8){
            if(grants.length==1 && grants[0]==0)openScan();
            else status.setText("没有相机权限，可选择手动输入密钥");
            return;
        }
        if(req!=7)return;
        if(grants.length==2 && grants[0]==0 && grants[1]==0)start();
        else {paused=true;status.setText("需要附近设备权限才能广播");}
    }
    void start(){
        if(!visible||paused||!paired)return;
        stop();
        if(Build.VERSION.SDK_INT>=31 && (checkSelfPermission(Manifest.permission.BLUETOOTH_ADVERTISE)!=PackageManager.PERMISSION_GRANTED ||
           checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)!=PackageManager.PERMISSION_GRANTED)){
            requestPermissions(new String[]{Manifest.permission.BLUETOOTH_ADVERTISE,Manifest.permission.BLUETOOTH_CONNECT},7);return;
        }
        try {
            BluetoothAdapter adapter=getSystemService(BluetoothManager.class).getAdapter();
            if(adapter==null||!adapter.isEnabled()){status.setText("请打开蓝牙后重试");return;}
            radio=adapter.getBluetoothLeAdvertiser();
            if(radio==null){status.setText("此手机不支持 BLE 广播");return;}
            SecretKey key=(SecretKey)vault.getKey(ALIAS,null);
            long now=System.currentTimeMillis();
            AdvertiseData data=new AdvertiseData.Builder().addServiceUuid(new ParcelUuid(Beacon.token(key,direct==null?now/30000:Beacon.requestSlot(ticket,direct.wifi==null)))).build();
            AdvertiseSettings settings=new AdvertiseSettings.Builder().setConnectable(false)
                .setAdvertiseMode(direct!=null?AdvertiseSettings.ADVERTISE_MODE_LOW_LATENCY:AdvertiseSettings.ADVERTISE_MODE_BALANCED).setTimeout(direct==null?31000:50000).build();
            callback=new AdvertiseCallback(){
                @Override public void onStartSuccess(AdvertiseSettings s){
                    if(callback!=this)return;
                    if(direct!=null){
                        direct.report("announcing","正在等待电脑准备无线网络…");
                        direct.discover();
                        return;
                    }
                    status.setText("正在广播 · 请在电脑上确认匹配");action.setText("停止广播");
                }
                @Override public void onStartFailure(int error){
                    if(callback!=this)return;
                    if(direct!=null){linkLost("蓝牙请求失败 "+error);return;}
                    stop();status.setText("蓝牙广播失败，错误码 "+error);
                }
            };
            radio.startAdvertising(settings,data,callback);
            if(direct==null)timer.postDelayed(this::start,30000-now%30000+50);
        } catch(Exception e){stop();status.setText("无法启动广播，请检查权限和蓝牙状态");}
    }
}
