package io.github.yzyjc.lumisnap;

import android.graphics.*;
import android.hardware.camera2.*;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.*;
import android.os.*;
import android.util.Size;
import android.view.*;
import android.widget.*;
import java.nio.ByteBuffer;

// Preview sharing requires opt-in each time. Remote capture additionally requires foreground permission.
final class Photo extends FrameLayout implements TextureView.SurfaceTextureListener {
    final Companion owner;
    final TextureView view;
    final Button shutter;
    final Button share;
    boolean sharing,encoding,confirmed;
    int generation;
    long due;
    Bitmap thumbnail;
    Switch remote;
    FrameLayout stage;
    LinearLayout toolbar,controls;
    Button exit;
    TextView title;
    Video video;
    int attempt,frames;
    long since;
    byte flags(){return (byte)(remote.isChecked() && !busy && configured && hasWindowFocus()?1:0);}
    void frameAck(boolean avc){
        if(frames++==0)since=SystemClock.elapsedRealtime();
        if(frames>=91){
            long elapsed=Math.max(1,SystemClock.elapsedRealtime()-since);
            android.util.Log.i("LumiLink",(avc?"avc":"jpeg")+" fps10="+900000/elapsed);
            frames=0;
        }
    }
    void compat(){
        if(closed || video==null)return;
        android.util.Log.i("LumiLink","jpeg_fallback");
        generation++;confirmed=false;
        if(busy){restore=true;return;}
        endVideo();configure();
    }
    boolean restore;
    void endVideo(){
        attempt++;
        if(session!=null){session.close();session=null;}
        if(video!=null){video.close();video=null;}
    }
    void setSharing(boolean enabled){
        if(sharing==enabled)return;
        sharing=enabled;confirmed=false;generation++;
        share.setText(enabled?"停止预览":"电脑预览");
        Style.button(owner,share,enabled?Style.mint:Style.pine,enabled?Style.pine:Style.white,14);
        frames=0;
        remote.setChecked(false);
        remote.setVisibility(enabled?VISIBLE:GONE);
        if(enabled && enhanced==null && Build.VERSION.SDK_INT>=29){
            video=new Video(this);
            try{
                video.start();
                if(session!=null){session.close();session=null;}
                configure();
            }catch(Exception e){compat();}
        }
        if(!enabled){
            if(video!=null){
                endVideo();
                if(!closed)configure();
            }
            if(owner.direct!=null)owner.direct.preview(this,new byte[]{0});
            thumbnail=null;
        }
    }
    void previewResult(boolean ok){
        if(!sharing || closed)return;
        if(!ok){setSharing(false);if(!busy)hint.setText("电脑预览已关闭");}
        else if(!confirmed){
            confirmed=true;
            android.util.Log.i("LumiLink","preview_started");
            if(!busy)hint.setText(notice!=null?notice:rear.name(selected)+" · 电脑正在预览");
        }
    }
    final TextView hint;
    final Handler timeout=new Handler(Looper.getMainLooper());
    final Handler ui=new Handler(Looper.getMainLooper());
    CameraDevice device;
    CameraCaptureSession session;
    ImageReader reader;
    Surface preview;
    Size previewSize,jpeg;
    int sensor;
    CameraCharacteristics characteristics;
    Enhanced enhanced;
    boolean configured,startShared;
    int shot;
    String resultNote="";
    void recordMode(TotalCaptureResult result){
        if(closed || owner.photoMode==CameraModes.STANDARD)return;
        Integer control=result.get(CaptureResult.CONTROL_MODE);
        Integer scene=result.get(CaptureResult.CONTROL_SCENE_MODE);
        Integer noise=result.get(CaptureResult.NOISE_REDUCTION_MODE);
        Integer edge=result.get(CaptureResult.EDGE_MODE);
        android.util.Log.i("LumiModes","still control="+control+" scene="+scene+" noise="+noise+" edge="+edge);
        if(owner.photoMode==CameraModes.SCENE_HDR){
            resultNote=Integer.valueOf(CaptureResult.CONTROL_MODE_USE_SCENE_MODE).equals(control) &&
                Integer.valueOf(CaptureResult.CONTROL_SCENE_MODE_HDR).equals(scene)?"HDR":"未确认 HDR";
        }else{
            boolean n=Integer.valueOf(CaptureResult.NOISE_REDUCTION_MODE_HIGH_QUALITY).equals(noise);
            boolean e=Integer.valueOf(CaptureResult.EDGE_MODE_HIGH_QUALITY).equals(edge);
            resultNote=n&&e?"高质量降噪和锐化":n?"高质量降噪":e?"高质量锐化":"未确认高质量处理";
        }
    }
    void ready(String mode){
        configured=true;
        timeout.removeCallbacksAndMessages(null);
        hint.setText(notice!=null?notice:mode+"  ·  "+jpeg+"  ·  点击快门发送至电脑");
        shutter.setEnabled(true);share.setEnabled(true);
        if(startShared){
            startShared=false;
            if(!closed && owner.photo==this && owner.resumed && owner.direct!=null && owner.direct.online)setSharing(true);
            return;
        }
        if(sharing && video!=null){
            int epoch=attempt;
            ui.postDelayed(()->{if(!closed && attempt==epoch && video!=null && !confirmed)compat();},4500);
        }
    }
    void fallback(){
        if(closed)return;
        owner.photoMode=CameraModes.STANDARD;
        owner.modes.setText("拍摄模式 · 标准拍照");
        fail("增强模式不可用，已切回标准拍照，请重新打开相机");
    }
    void applyMode(CaptureRequest.Builder b,boolean still){
        if(owner.photoMode==CameraModes.SCENE_HDR){
            b.set(CaptureRequest.CONTROL_MODE,CaptureRequest.CONTROL_MODE_USE_SCENE_MODE);
            b.set(CaptureRequest.CONTROL_SCENE_MODE,CaptureRequest.CONTROL_SCENE_MODE_HDR);
        }else if(still && owner.photoMode==CameraModes.HQ){
            if(CameraModes.has(characteristics.get(CameraCharacteristics.NOISE_REDUCTION_AVAILABLE_NOISE_REDUCTION_MODES),CaptureRequest.NOISE_REDUCTION_MODE_HIGH_QUALITY))
                b.set(CaptureRequest.NOISE_REDUCTION_MODE,CaptureRequest.NOISE_REDUCTION_MODE_HIGH_QUALITY);
            if(CameraModes.has(characteristics.get(CameraCharacteristics.EDGE_AVAILABLE_EDGE_MODES),CaptureRequest.EDGE_MODE_HIGH_QUALITY))
                b.set(CaptureRequest.EDGE_MODE,CaptureRequest.EDGE_MODE_HIGH_QUALITY);
        }
    }
    boolean closed,busy;
    Photo(Companion app){
        super(app);owner=app;
        setBackgroundColor(Style.white);setKeepScreenOn(true);setOnApplyWindowInsetsListener((v,i)->{
            int top=i.getSystemWindowInsetTop(), bottom=i.getSystemWindowInsetBottom();
            boolean wide=getResources().getConfiguration().orientation==android.content.res.Configuration.ORIENTATION_LANDSCAPE;
            if(wide && Build.VERSION.SDK_INT>=30 && !owner.isInMultiWindowMode()){
                Insets safe=i.getInsets(WindowInsets.Type.displayCutout()|WindowInsets.Type.captionBar());
                top=safe.top;bottom=safe.bottom;
            }
            setPadding(i.getSystemWindowInsetLeft(),top,i.getSystemWindowInsetRight(),bottom);
            return i;
        });
        stage=new FrameLayout(app);stage.setBackgroundColor(Style.stage);
        view=new TextureView(app);stage.addView(view,new LayoutParams(-1,-1,Gravity.CENTER));
        view.setSurfaceTextureListener(this);addView(stage);
        toolbar=new LinearLayout(app);toolbar.setGravity(Gravity.CENTER_VERTICAL);
        toolbar.setPadding(app.dp(12),0,app.dp(12),0);addView(toolbar);
        exit=new Button(app);exit.setText("‹  返回");exit.setTextSize(15);
        Style.button(app,exit,Style.base,Style.pine,14);
        exit.setOnClickListener(v->owner.stopPhoto(null));
        toolbar.addView(exit,new LinearLayout.LayoutParams(app.dp(80),app.dp(44)));
        title=new TextView(app);title.setText("无线相机");title.setGravity(Gravity.CENTER);
        title.setTextSize(17);title.setTypeface(Typeface.DEFAULT_BOLD);title.setTextColor(Style.ink);
        toolbar.addView(title,new LinearLayout.LayoutParams(0,-1,1));
        hint=new TextView(app);
        share=new Button(app);share.setText("电脑预览");share.setTextSize(14);
        Style.button(app,share,Style.pine,Style.white,14);share.setEnabled(false);
        share.setOnClickListener(v->{
            setSharing(!sharing);
            if(!busy)hint.setText(sharing?"正在发送预览…":"已停止电脑预览");
        });
        toolbar.addView(share,new LinearLayout.LayoutParams(app.dp(96),app.dp(44)));
        hint.setTextColor(Style.dim);hint.setGravity(Gravity.CENTER);
        hint.setTextSize(13);hint.setMaxLines(2);hint.setText("正在打开主摄…");addView(hint);
        controls=new LinearLayout(app);controls.setGravity(Gravity.CENTER);
        remote=new Switch(app);remote.setText("允许电脑拍照");remote.setTextSize(14);
        remote.setTextColor(Style.pine);remote.setSwitchPadding(app.dp(12));Style.toggle(remote);
        remote.setVisibility(GONE);remote.setOnCheckedChangeListener((v,on)->generation++);
        controls.addView(remote,new LinearLayout.LayoutParams(-2,app.dp(46)));addView(controls);
        shutter=new Style.Lens(app,true);shutter.setEnabled(false);
        shutter.setOnClickListener(v->take());addView(shutter);
        system=new Button(app);system.setText("系统相机");system.setTextSize(14);
        Style.button(app,system,Style.base,Style.pine,14);system.setOnClickListener(v->{
            if(!closed && !busy)new android.app.AlertDialog.Builder(app).setTitle("使用系统相机")
                .setMessage("电脑预览将暂停。可选镜头由系统相机决定。确认后将原片发送到电脑。部分系统相机会在手机相册另存一份。")
                .setPositiveButton("打开相机",(dialog,id)->{if(!closed)app.systemCamera();})
                .setNegativeButton("取消",null).show();
        });addView(system);
        zoomBar=new LinearLayout(app);zoomBar.setGravity(Gravity.CENTER);zoomBar.setVisibility(GONE);
        zoomBar.setBackground(Style.panel(app,0xd0101c20,24,0));zoomBar.setPadding(0,0,app.dp(5),0);
        LayoutParams strip=new LayoutParams(-2,app.dp(46),Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL);
        strip.bottomMargin=app.dp(10);stage.addView(zoomBar,strip);
        ScaleGestureDetector pinch=new ScaleGestureDetector(app,new ScaleGestureDetector.SimpleOnScaleGestureListener(){
            @Override public boolean onScale(ScaleGestureDetector detector){
                targetZoom(base*zoom*detector.getScaleFactor());return true;
            }
        });
        view.setOnTouchListener((v,event)->{pinch.onTouchEvent(event);return true;});
        orientation=new OrientationEventListener(owner){
            @Override public void onOrientationChanged(int degrees){
                if(closed || degrees==ORIENTATION_UNKNOWN)return;
                posture=CameraMath.posture(posture,degrees);
                int angle=rotation();
                if(configured && lastAngle!=angle){
                    lastAngle=angle;
                    android.util.Log.i("LumiLens","rotation="+angle);
                }
            }
        };
        if(orientation.canDetectOrientation())orientation.enable();
        arrange(app.getResources().getDisplayMetrics().widthPixels,app.getResources().getDisplayMetrics().heightPixels);
        stage.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,orr,ob)->{
            if(previewSize!=null && (r-l!=orr-ol || b-t!=ob-ot))layoutPreview();
        });
    }
    void arrange(int w,int h){
        boolean wide=w>h;
        if(landscape!=wide)requestApplyInsets();
        landscape=wide;
        if(Build.VERSION.SDK_INT>=30 && !owner.isInMultiWindowMode()){
            WindowInsetsController c=owner.getWindow().getInsetsController();
            if(c!=null){
                if(wide){
                    c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                    c.hide(WindowInsets.Type.systemBars());
                }else c.show(WindowInsets.Type.systemBars());
            }
        }
        owner.getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR |
            View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR | (wide?View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY:0));
        arrangeZoom();
        int side=owner.dp(118),rail=owner.dp(104);
        toolbar.setOrientation(wide?LinearLayout.VERTICAL:LinearLayout.HORIZONTAL);
        toolbar.setGravity(wide?Gravity.CENTER_HORIZONTAL:Gravity.CENTER_VERTICAL);
        toolbar.setPadding(owner.dp(wide?8:12),wide?owner.dp(14):0,owner.dp(wide?8:12),wide?owner.dp(14):0);
        title.setLayoutParams(new LinearLayout.LayoutParams(wide?-1:0,wide?0:-1,1));
        title.setText(wide?"":"无线相机");
        hint.setMaxLines(wide?4:2);
        hint.setTextSize(wide?12:13);
        remote.setText(wide?"电脑快门":"允许电脑拍照");
        remote.setSwitchPadding(owner.dp(wide?4:12));
        remote.setTextSize(wide?12:14);
        if(wide){
            toolbar.setLayoutParams(new LayoutParams(side,-1,Gravity.LEFT));
            LayoutParams image=new LayoutParams(-1,-1);
            image.leftMargin=side;image.rightMargin=rail;
            stage.setLayoutParams(image);
            LayoutParams note=new LayoutParams(side-owner.dp(12),owner.dp(76),Gravity.LEFT|Gravity.TOP);
            note.leftMargin=owner.dp(6);note.topMargin=owner.dp(62);hint.setLayoutParams(note);
            LayoutParams toggle=new LayoutParams(side,owner.dp(48),Gravity.LEFT|Gravity.CENTER_VERTICAL);
            controls.setTranslationY(owner.dp(20));controls.setLayoutParams(toggle);
            LayoutParams shot=new LayoutParams(owner.dp(76),owner.dp(76),Gravity.RIGHT|Gravity.CENTER_VERTICAL);
            shot.rightMargin=owner.dp(14);shutter.setLayoutParams(shot);
            LayoutParams cameraButton=new LayoutParams(owner.dp(92),owner.dp(46),Gravity.RIGHT|Gravity.CENTER_VERTICAL);
            cameraButton.rightMargin=owner.dp(6);system.setLayoutParams(cameraButton);
            system.setTranslationY(owner.dp(82));
            return;
        }
        controls.setTranslationY(0);
        int bar=owner.dp(64),foot=owner.dp(180);
        toolbar.setLayoutParams(new LayoutParams(-1,bar,Gravity.TOP));
        LayoutParams image=new LayoutParams(-1,-1);image.topMargin=bar;image.bottomMargin=foot;
        stage.setLayoutParams(image);
        LayoutParams note=new LayoutParams(-1,owner.dp(42),Gravity.BOTTOM);
        note.bottomMargin=foot-owner.dp(42);hint.setLayoutParams(note);
        LayoutParams lens=new LayoutParams(owner.dp(76),owner.dp(76),Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL);
        lens.bottomMargin=owner.dp(57);shutter.setLayoutParams(lens);
        LayoutParams cameraButton=new LayoutParams(owner.dp(92),owner.dp(46),Gravity.BOTTOM|Gravity.LEFT);
        cameraButton.leftMargin=owner.dp(10);cameraButton.bottomMargin=owner.dp(72);
        system.setTranslationY(0);system.setLayoutParams(cameraButton);
        LayoutParams toggle=new LayoutParams(-1,owner.dp(48),Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL);
        toggle.bottomMargin=owner.dp(5);controls.setLayoutParams(toggle);
    }
    boolean landscape;
    void arrangeZoom(){
        boolean wide=landscape;
        zoomBar.setOrientation(wide?LinearLayout.VERTICAL:LinearLayout.HORIZONTAL);
        zoomBar.setPadding(0,0,wide?0:owner.dp(5),wide?owner.dp(5):0);
        LayoutParams strip=new LayoutParams(wide?owner.dp(50):-2,wide?-2:owner.dp(46),
            wide?Gravity.RIGHT|Gravity.CENTER_VERTICAL:Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL);
        if(wide)strip.rightMargin=owner.dp(5);else strip.bottomMargin=owner.dp(10);
        zoomBar.setLayoutParams(strip);
        for(int i=0;i<zoomBar.getChildCount();i++){
            View child=zoomBar.getChildAt(i);
            child.setLayoutParams(new LinearLayout.LayoutParams(
                owner.dp(i==0?(wide?48:86):43),i==0?(wide?owner.dp(54):-1):owner.dp(36)));
        }
        paintZoom();
    }
    String selected;
    float zoom=1,minZoom=1,maxZoom=1;
    int posture=-1,lastAngle=-1;
    OrientationEventListener orientation;
    Button system;
    LinearLayout zoomBar;
    TextView readout;
    boolean multi;
    int displayAngle(){return (sensor-90*owner.getWindowManager().getDefaultDisplay().getRotation()+360)%360;}
    int rotation(){return posture<0?displayAngle():(sensor+posture)%360;}
    RearLenses rear;
    boolean physicalSteps,firstFrame;
    float base=1f;
    String notice;
    void loadLenses(CameraManager manager)throws CameraAccessException{
        if(owner.rear==null)owner.rear=new RearLenses(manager);
        rear=owner.rear;
        if(selected!=null && !rear.usable(selected)){selected=rear.main;zoom=1;}
    }
    void switchLens(String id,float local,String note){
        if(closed || owner.photo!=this || !owner.resumed)return;
        boolean resume=sharing || startShared;
        close();
        Photo next=new Photo(owner);
        next.selected=id;next.zoom=local;next.startShared=resume;next.posture=posture;
        next.notice=note;next.hint.setText("正在调整倍率…");
        owner.photo=next;owner.setContentView(next);
    }
    void targetZoom(float value){
        if(!physicalSteps){setZoom(value);return;}
        if(!configured || closed || busy)return;
        String id=rear.main;
        if(value<.99f && rear.usable(rear.wide))id=rear.wide;
        if(rear.usable(rear.tele) && value>=rear.teleBase-.001f)id=rear.tele;
        float local=Math.max(1,value/rear.base(id));
        if(selected.equals(id))setZoom(local);else switchLens(id,local,null);
    }
    void setupZoom(){
        if(enhanced!=null)return;
        if(Build.VERSION.SDK_INT>=30){
            android.util.Range<Float> range=characteristics.get(CameraCharacteristics.CONTROL_ZOOM_RATIO_RANGE);
            if(range!=null){minZoom=range.getLower();maxZoom=range.getUpper();useRatio=true;}
        }
        if(!useRatio){
            Float max=characteristics.get(CameraCharacteristics.SCALER_AVAILABLE_MAX_DIGITAL_ZOOM);
            if(max!=null && characteristics.get(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE)!=null)maxZoom=max;
        }
        zoom=Math.max(minZoom,Math.min(maxZoom,zoom));
        multi=minZoom<1 || (Build.VERSION.SDK_INT>=28 && characteristics.getPhysicalCameraIds().size()>1);
        physicalSteps=(selected.equals(rear.main)||selected.equals(rear.tele)||selected.equals(rear.wide))
            && (rear.usable(rear.wide)||rear.usable(rear.tele)) && minZoom>=1;
        if(physicalSteps)base=rear.base(selected);
        if(maxZoom<=minZoom && !physicalSteps)return;
        zoomBar.setVisibility(VISIBLE);
        readout=new TextView(owner);readout.setTextColor(Style.white);readout.setTextSize(13);
        readout.setGravity(Gravity.CENTER);readout.setTypeface(Typeface.DEFAULT_BOLD);
        zoomBar.addView(readout,new LinearLayout.LayoutParams(owner.dp(86),-1));
        if(physicalSteps){
            if(rear.usable(rear.wide))step(rear.wideBase);
            step(1);
            if(!rear.usable(rear.tele) || rear.teleBase>2.1f)step(2);
            if(rear.usable(rear.tele))step(rear.teleBase);
            if(rear.dijun)step(10);
            arrangeZoom();return;
        }
        if(minZoom<.99f)step(minZoom);
        step(1);
        if(maxZoom>=2)step(2);
        if(maxZoom>=5)step(5);
        if(maxZoom>5.01f || (maxZoom>2 && maxZoom<5) || (maxZoom>1 && maxZoom<2))step(maxZoom);
        arrangeZoom();
    }
    boolean useRatio;
    String ratio(float n){return String.format(java.util.Locale.ROOT,"%.1f",n).replace(".0","")+"×";}
    void step(float value){
        TextView b=new TextView(owner);b.setTextSize(13);b.setGravity(Gravity.CENTER);
        b.setText(ratio(value));b.setTag(value);b.setOnClickListener(v->targetZoom(value));
        zoomBar.addView(b,new LinearLayout.LayoutParams(owner.dp(43),owner.dp(36)));
    }
    void paintZoom(){
        if(readout==null)return;
        readout.setText((physicalSteps?rear.name(selected):multi?"变焦":"数码")+(landscape?"\n":" ")+ratio(base*zoom));
        for(int i=1;i<zoomBar.getChildCount();i++){
            TextView b=(TextView)zoomBar.getChildAt(i);
            boolean current=Math.abs(zoom*base-(Float)b.getTag())<.04f;
            b.setTextColor(current?Style.pine:Style.white);
            b.setBackground(current?Style.panel(owner,Style.mint,18,0):null);
        }
    }
    void applyZoom(CaptureRequest.Builder b){
        if(enhanced!=null || minZoom==maxZoom)return;
        if(useRatio && Build.VERSION.SDK_INT>=30)b.set(CaptureRequest.CONTROL_ZOOM_RATIO,zoom);
        else{
            Rect r=characteristics.get(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE);
            int x=Math.round((r.width()-r.width()/zoom)/2),y=Math.round((r.height()-r.height()/zoom)/2);
            b.set(CaptureRequest.SCALER_CROP_REGION,new Rect(r.left+x,r.top+y,r.right-x,r.bottom-y));
        }
    }
    void repeat()throws CameraAccessException{
        CaptureRequest.Builder b=device.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
        b.addTarget(preview);if(video!=null)b.addTarget(video.surface);
        applyMode(b,false);applyZoom(b);
        CaptureRequest request=b.build();
        session.setRepeatingRequest(request,null,ui);
        // Sample one preview result after the lens has settled. No still capture or image read.
        if(useRatio && Build.VERSION.SDK_INT>=30){
            int token=++meter;
            CameraCaptureSession active=session;
            ui.postDelayed(()->{
                if(closed || busy || active!=session || token!=meter || !owner.resumed)return;
                try{active.capture(request,new CameraCaptureSession.CaptureCallback(){
                    @Override public void onCaptureCompleted(CameraCaptureSession s,CaptureRequest r,TotalCaptureResult result){
                        if(!closed && token==meter && s==session)reportLens("preview",r,result);
                    }
                },ui);}catch(CameraAccessException|IllegalStateException|IllegalArgumentException ignored){}
            },550);
        }
    }
    int meter;
    void reportLens(String kind,CaptureRequest r,TotalCaptureResult result){
        if(Build.VERSION.SDK_INT<30)return;
        Float actual=result.get(CaptureResult.CONTROL_ZOOM_RATIO);
        Float focal=result.get(CaptureResult.LENS_FOCAL_LENGTH);
        String physical=result.get(CaptureResult.LOGICAL_MULTI_CAMERA_ACTIVE_PHYSICAL_ID);
        android.util.Log.i("LumiLens",kind+" id="+selected+" requested="+r.get(CaptureRequest.CONTROL_ZOOM_RATIO)+
            " reported="+actual+" focal="+focal+" active="+physical+" max="+maxZoom);
        if(kind.equals("preview") && (zoom>=4.99f || zoom<1) && actual!=null && !busy){
            String mm=focal==null?"":" · "+focal+" mm";
            hint.setText("相机回报 "+ratio(actual*base)+mm);
        }
    }
    void setZoom(float value){
        if(!configured || closed || busy || session==null)return;
        float old=zoom;zoom=Math.max(minZoom,Math.min(maxZoom,value));
        if(Math.abs(old-zoom)<.001f)return;
        try{repeat();paintZoom();hint.setText("变焦 "+ratio(base*zoom));}
        catch(Exception e){zoom=old;hint.setText("此模式无法变焦");}
    }
    @Override protected void onSizeChanged(int w,int h,int oldW,int oldH){
        super.onSizeChanged(w,h,oldW,oldH);
        if(w>0 && h>0)arrange(w,h);
    }
    void layoutPreview(){
        int angle=displayAngle();
        boolean sideways=angle%180!=0;
        int w=sideways?previewSize.getHeight():previewSize.getWidth(),h=sideways?previewSize.getWidth():previewSize.getHeight();
        if(stage.getWidth()<=0 || stage.getHeight()<=0)return;
        float scale=Math.min((float)stage.getWidth()/w,(float)stage.getHeight()/h);
        android.util.Log.i("LumiLens","viewport="+Math.round(w*scale)+"x"+Math.round(h*scale)+" stage="+stage.getWidth()+"x"+stage.getHeight());
        view.setLayoutParams(new LayoutParams(Math.round(w*scale),Math.round(h*scale),Gravity.CENTER));
    }
    void transform(int w,int h){
        int display=owner.getWindowManager().getDefaultDisplay().getRotation();
        Matrix m=new Matrix();
        if(display%2!=0)m.setScale((float)h/w,(float)w/h,w/2f,h/2f);
        m.postRotate(-90*display,w/2f,h/2f);view.setTransform(m);
    }
    @Override public void onSurfaceTextureAvailable(SurfaceTexture texture,int width,int height){
        // TextureView can call this from draw(). Never remove the view from that stack.
        ui.post(()->{
            if(!closed && owner.photo==this && owner.resumed && view.getSurfaceTexture()==texture)
                openPreview(texture,view.getWidth(),view.getHeight());
        });
    }
    void openPreview(SurfaceTexture texture,int width,int height){
        try{
            CameraManager manager=owner.getSystemService(CameraManager.class);
            String id=null;
            loadLenses(manager);
            for(String candidate:rear.all.keySet()){
                if(!rear.usable(candidate) || (selected!=null && !selected.equals(candidate)))continue;
                CameraCharacteristics c=manager.getCameraCharacteristics(candidate);
                if(c.get(CameraCharacteristics.LENS_FACING)!=CameraCharacteristics.LENS_FACING_BACK)continue;
                StreamConfigurationMap map=c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
                if(map==null || map.getOutputSizes(ImageFormat.JPEG)==null)continue;
                for(Size s:map.getOutputSizes(ImageFormat.JPEG)){
                    long pixels=(long)s.getWidth()*s.getHeight();
                    if(pixels<=24000000 && (jpeg==null || pixels>(long)jpeg.getWidth()*jpeg.getHeight()))jpeg=s;
                }
                if(jpeg==null)continue;
                double score=Double.MAX_VALUE;
                for(Size s:map.getOutputSizes(SurfaceTexture.class)){
                    double v=Math.abs(s.getWidth()-1280)+5000*Math.abs((double)s.getWidth()/s.getHeight()-(double)jpeg.getWidth()/jpeg.getHeight());
                    if(v<score){score=v;previewSize=s;}
                }
                characteristics=c;
                sensor=c.get(CameraCharacteristics.SENSOR_ORIENTATION);id=candidate;break;
            }
            if(id==null || previewSize==null)throw new IllegalStateException();
            if(Build.VERSION.SDK_INT>=31 && owner.photoMode>=0){
                try{enhanced=new Enhanced(this,manager,id,owner.photoMode);}
                catch(Exception e){fallback();return;}
            }
            selected=id;
            setupZoom();layoutPreview();transform(width,height);
            texture.setDefaultBufferSize(previewSize.getWidth(),previewSize.getHeight());
            preview=new Surface(texture);
            reader=ImageReader.newInstance(jpeg.getWidth(),jpeg.getHeight(),ImageFormat.JPEG,2);
            reader.setOnImageAvailableListener(this::received,ui);
            ui.postDelayed(()->{
                if(!closed && !firstFrame && !busy && !selected.equals(rear.main))fail("未收到画面");
            },8500);
            manager.openCamera(id,new CameraDevice.StateCallback(){
                public void onOpened(CameraDevice d){if(closed){d.close();return;}
                    android.util.Log.i("LumiLens","opened id="+d.getId()+" jpeg="+jpeg);
                    device=d;configure();}
                public void onError(CameraDevice d,int err){d.close();fail("相机错误 "+err);}
                public void onDisconnected(CameraDevice d){d.close();fail("相机已断开");}
            },ui);
        }catch(Exception e){fail("无法打开后置相机，请检查相机权限和占用");}
    }
    void configure(){
        try{
            if(enhanced!=null){
                timeout.postDelayed(()->{if(!configured)fallback();},10000);
                enhanced.configure();return;
            }
            configured=false;shutter.setEnabled(false);share.setEnabled(false);
            int epoch=++attempt;
            ui.postDelayed(()->{if(!closed && epoch==attempt && !configured && video!=null)compat();},5000);
            java.util.List<Surface> surfaces=new java.util.ArrayList<>();
            surfaces.add(preview);
            surfaces.add(reader.getSurface());
            android.util.Log.i("LumiLens","configure id="+selected+" preview="+previewSize+" jpeg="+(reader!=null));
            if(video!=null)surfaces.add(video.surface);
            device.createCaptureSession(surfaces,new CameraCaptureSession.StateCallback(){
                public void onConfigureFailed(CameraCaptureSession s){if(closed || epoch!=attempt)return;if(video!=null){compat();return;}fail("相机不支持此分辨率组合");}
                public void onConfigured(CameraCaptureSession s){
                    if(closed || epoch!=attempt){s.close();return;}
                    session=s;
                    try{
                        repeat();
                        ready(owner.photoMode==CameraModes.HQ?"高质量":owner.photoMode==CameraModes.SCENE_HDR?"场景 HDR":rear.name(selected));
                    }catch(Exception e){if(video!=null)compat();else if(owner.photoMode!=CameraModes.STANDARD)fallback();else fail("预览启动失败");}
                }
            },ui);
        }catch(Exception e){
            android.util.Log.w("LumiLens","init id="+selected+" "+e.getClass().getSimpleName());
            if(video!=null)compat();else if(enhanced!=null)fallback();else fail("相机初始化失败");
        }
    }
    void take(){
        if(closed||busy||!configured)return;
        int current=++shot;resultNote="";
        busy=true;share.setEnabled(false);shutter.setEnabled(false);hint.setText("正在拍照…");
        try{
            CaptureRequest.Builder b=device.createCaptureRequest(CameraDevice.TEMPLATE_STILL_CAPTURE);
            b.addTarget(reader.getSurface());b.set(CaptureRequest.JPEG_ORIENTATION,rotation());
            b.set(CaptureRequest.JPEG_QUALITY,(byte)96);
            applyMode(b,true);applyZoom(b);
            android.util.Log.i("LumiLens","still angle="+b.get(CaptureRequest.JPEG_ORIENTATION)+" zoom="+zoom);
            if(enhanced!=null)enhanced.take(b.build());
            else session.capture(b.build(),new CameraCaptureSession.CaptureCallback(){
                @Override public void onCaptureCompleted(CameraCaptureSession s,CaptureRequest r,TotalCaptureResult result){
                    if(current==shot){
                        recordMode(result);
                        reportLens("still",r,result);
                    }
                }
                public void onCaptureFailed(CameraCaptureSession s,CaptureRequest r,CaptureFailure f){
                    if(current!=shot)return;
                    if(owner.photoMode!=CameraModes.STANDARD)fallback();else finish("拍摄失败，请重试");
                }
            },ui);
            timeout.postDelayed(()->{if(busy)fail("拍摄或传输超时");},25000);
        }catch(Exception e){if(owner.photoMode!=CameraModes.STANDARD)fallback();else finish("拍摄失败，请重试");}
    }
    void received(ImageReader source){
        if(closed || !busy)return;
        try(Image image=source.acquireNextImage()){
            if(image==null)return;
            ByteBuffer buffer=image.getPlanes()[0].getBuffer();
            if(buffer.remaining()>32*1024*1024){finish("原片大于 32 MB");return;}
            byte[] bytes=new byte[buffer.remaining()];buffer.get(bytes);
            if(owner.direct==null || !owner.direct.offer(bytes)){finish("连接不可用，请重试");return;}
            hint.setText("正在加密发送原片…");
        }catch(Exception e){finish("读取照片失败");}
    }
    void finish(String text){
        if(closed)return;
        timeout.removeCallbacksAndMessages(null);
        busy=false;share.setEnabled(true);shutter.setEnabled(true);if(restore){restore=false;compat();}hint.setText(resultNote.isEmpty()?text:text+" · "+resultNote);
    }
    boolean recovering;
    void fail(String text){
        if(closed || recovering)return;
        recovering=true;configured=false;++attempt;
        shutter.setEnabled(false);share.setEnabled(false);
        hint.setText(text+"，正在恢复…");
        ui.postDelayed(()->recover(text),rear!=null && rear.dijun && selected!=null && !selected.equals(rear.main)?1500:50);
    }
    void recover(String text){
        if(closed || owner.photo!=this)return;
        if(!busy && rear!=null && selected!=null && !selected.equals(rear.main) && owner.resumed){
            android.util.Log.w("LumiLens","fallback id="+selected+" "+text);
            rear.failed(selected);
            switchLens(rear.main,1,"该镜头暂不可用，已切回主摄");
        }else owner.stopPhoto(text);
    }
    void close(){
        owner.getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR|View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
        if(Build.VERSION.SDK_INT>=30){
            WindowInsetsController c=owner.getWindow().getInsetsController();
            if(c!=null){
                c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_DEFAULT);
                c.show(WindowInsets.Type.systemBars());
            }
        }
        closed=true;orientation.disable();setSharing(false);timeout.removeCallbacksAndMessages(null);
        if(enhanced!=null)enhanced.close();
        if(session!=null)session.close();
        if(device!=null)device.close();
        if(reader!=null)reader.close();
        if(preview!=null)preview.release();
    }
    public boolean onSurfaceTextureDestroyed(SurfaceTexture t){
        ui.post(()->{if(!closed && owner.photo==this && !view.isAvailable())owner.stopPhoto(null);});
        return true;
    }
    public void onSurfaceTextureUpdated(SurfaceTexture t){
        if(!firstFrame && !closed && configured && rear!=null){
            firstFrame=true;
            android.util.Log.i("LumiLens","preview_frame id="+selected);
        }
        long now=SystemClock.elapsedRealtime();
        if(video!=null || !configured || !sharing || busy || closed || encoding || now<due || !view.isAvailable())return;
        int w=view.getWidth(),h=view.getHeight();
        if(w<=0 || h<=0)return;
        due=now+100;
        float scale=Math.min(1f,640f/Math.max(w,h));
        w=Math.max(1,Math.round(w*scale));h=Math.max(1,Math.round(h*scale));
        try{
            if(thumbnail==null || thumbnail.getWidth()!=w || thumbnail.getHeight()!=h)
                thumbnail=Bitmap.createBitmap(w,h,Bitmap.Config.ARGB_8888);
            Bitmap frame=view.getBitmap(thumbnail);
            if(frame==null)return;
            int epoch=generation;
            int correction=(rotation()-displayAngle()+360)%360;
            encoding=true;
            java.util.concurrent.ForkJoinPool.commonPool().execute(()->{
                java.io.ByteArrayOutputStream out=new java.io.ByteArrayOutputStream();
                try{
                    Matrix rotate=new Matrix();rotate.setRotate(correction);
                    Bitmap oriented=correction==0?frame:Bitmap.createBitmap(frame,0,0,frame.getWidth(),frame.getHeight(),rotate,true);
                    if(!oriented.compress(Bitmap.CompressFormat.JPEG,70,out))out.reset();
                    if(oriented!=frame)oriented.recycle();
                }catch(RuntimeException e){out.reset();}
                ui.post(()->{
                    encoding=false;
                    if(closed || !sharing || epoch!=generation || busy || owner.direct==null)return;
                    if(out.size()<4){previewResult(false);return;}
                    owner.direct.preview(this,ByteBuffer.allocate(out.size()+2).put((byte)77).put(flags()).put(out.toByteArray()).array());
                });
            });
        }catch(RuntimeException e){encoding=false;previewResult(false);}
    }
    public void onSurfaceTextureSizeChanged(SurfaceTexture t,int w,int h){transform(w,h);}
}
