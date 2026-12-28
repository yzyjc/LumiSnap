package io.github.yzyjc.lumisnap;

import android.graphics.ImageFormat;
import android.hardware.Camera;
import android.view.*;
import android.widget.*;
import java.util.concurrent.*;

@SuppressWarnings("deprecation")
final class Scanner extends FrameLayout implements SurfaceHolder.Callback {
    final Companion owner;
    final SurfaceView preview;
    final TextView message;
    final ExecutorService worker=Executors.newSingleThreadExecutor();
    Camera camera;
    boolean closed,busy,buffered;
    long lastFrame,nextRead;
    int frames,reads;
    final Runnable watchdog=new Runnable(){
        public void run(){
            if(closed || camera==null)return;
            if(android.os.SystemClock.elapsedRealtime()-lastFrame>2000){
                if(buffered){
                    try{subscribe(false);}catch(RuntimeException e){owner.stopScan("无法接收预览帧，请重试");return;}
                }else message.setText("未收到相机画面，请退出扫码后重试");
            }
            postDelayed(this,1000);
        }
    };
    Scanner(Companion owner){
        super(owner);this.owner=owner;
        setBackgroundColor(0xff101c20);
        preview=new SurfaceView(owner);
        addView(preview,new LayoutParams(-1,-1,Gravity.CENTER));
        preview.getHolder().addCallback(this);
        message=new TextView(owner);message.setText("对准电脑上的拾光配对二维码");
        message.setGravity(Gravity.CENTER);message.setTextSize(16);
        message.setTextColor(Style.ink);message.setBackground(Style.panel(owner,Style.white,16,0));
        LayoutParams top=new LayoutParams(-1,owner.dp(58),Gravity.TOP);
        top.leftMargin=top.rightMargin=owner.dp(18);top.topMargin=owner.dp(48);addView(message,top);
        Button cancel=new Button(owner);cancel.setText("取消扫码");Style.button(owner,cancel,Style.white,Style.pine,20);
        cancel.setOnClickListener(v->owner.stopScan(null));
        LayoutParams bottom=new LayoutParams(owner.dp(180),owner.dp(54),Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL);
        bottom.bottomMargin=owner.dp(60);addView(cancel,bottom);
    }
    @Override public void surfaceCreated(SurfaceHolder holder){}
    @Override public void surfaceChanged(SurfaceHolder holder,int format,int width,int height){
        if(closed || camera!=null || width<=0 || height<=0)return;
        try {
            int id=0;
            Camera.CameraInfo info=new Camera.CameraInfo();
            for(;id<Camera.getNumberOfCameras();id++){
                Camera.getCameraInfo(id,info);
                if(info.facing==Camera.CameraInfo.CAMERA_FACING_BACK)break;
            }
            if(id==Camera.getNumberOfCameras()){owner.stopScan("未找到后置摄像头，请用手动输入");return;}
            camera=Camera.open(id);
            Camera.Parameters params=camera.getParameters();
            Camera.Size best=null;
            for(Camera.Size s:params.getSupportedPreviewSizes())
                if(best==null || Math.abs(s.width-1280)<Math.abs(best.width-1280))best=s;
            params.setPreviewSize(best.width,best.height);
            params.setPreviewFormat(ImageFormat.NV21);
            if(params.getSupportedFocusModes().contains(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE))
                params.setFocusMode(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE);
            camera.setParameters(params);
            int degrees=owner.getWindowManager().getDefaultDisplay().getRotation()*90;
            int angle=(info.orientation-degrees+360)%360;
            camera.setDisplayOrientation(angle);
            int w=angle%180==0?best.width:best.height,h=angle%180==0?best.height:best.width;
            float scale=Math.max((float)getWidth()/w,(float)getHeight()/h);
            preview.setLayoutParams(new LayoutParams(Math.round(w*scale),Math.round(h*scale),Gravity.CENTER));
            camera.setPreviewDisplay(holder);
            camera.startPreview();
            try{subscribe(true);}catch(RuntimeException e){subscribe(false);}
            postDelayed(watchdog,1000);
            preview.setOnClickListener(v->focus());
            if(!params.getSupportedFocusModes().contains(Camera.Parameters.FOCUS_MODE_CONTINUOUS_PICTURE))focus();
        }catch(Exception e){owner.stopScan("无法打开相机，请关闭其他相机应用或手动输入");}
    }
    void focus(){
        if(camera==null || closed)return;
        try{
            camera.cancelAutoFocus();
            camera.autoFocus((ok,c)->{
                if(c==camera && !closed)try{c.cancelAutoFocus();}catch(RuntimeException ignored){}
            });
        }catch(RuntimeException ignored){}
    }
    void subscribe(boolean useBuffers){
        Camera.Size size=camera.getParameters().getPreviewSize();
        int w=size.width,h=size.height;
        lastFrame=android.os.SystemClock.elapsedRealtime();
        buffered=useBuffers;
        Camera.PreviewCallback listener=(data,source)->{
            if(closed || camera!=source || buffered!=useBuffers)return;
            if(data==null || data.length<w*h)return;
            long now=android.os.SystemClock.elapsedRealtime();
            lastFrame=now;
            frames++;
            if(busy || now<nextRead){
                if(buffered)source.addCallbackBuffer(data);
                return;
            }
            busy=true;nextRead=now+125;
            worker.execute(()->{
                String decoded;
                try{decoded=PairCode.read(data,w,h);}
                catch(RuntimeException e){
                    android.util.Log.w("LumiScan","decoder error "+e.getClass().getSimpleName());
                    decoded=null;
                }
                final String result=decoded;
                owner.runOnUiThread(()->{
                    busy=false;
                    if(closed || camera!=source)return;
                    if(buffered && useBuffers)source.addCallbackBuffer(data);
                    ++reads;
                    if(reads==1 || reads%24==0 || result!=null)
                        android.util.Log.i("LumiScan","preview="+w+"x"+h+" frames="+frames+" attempts="+reads+" decoded="+(result!=null));
                    if(result!=null){
                        byte[] key=PairCode.key(result,System.currentTimeMillis()/1000);
                        if(key!=null){owner.stopScan(null);owner.saveKey(key);return;}
                        message.setText(result.startsWith("LUMI1:")?"配对码已失效，请校时并重新生成":"请扫描电脑上的拾光配对码");
                    }else if(reads==1 || reads%8==0){
                        message.setText("扫描中 · "+reads+" 次    轻触画面重新对焦");
                    }
                });
            });
        };
        if(buffered){
            camera.setPreviewCallbackWithBuffer(listener);
            for(int i=0;i<3;i++)camera.addCallbackBuffer(new byte[w*h*3/2]);
        }else{
            camera.setPreviewCallbackWithBuffer(null);
            camera.setPreviewCallback(listener);
        }
    }
    @Override public void surfaceDestroyed(SurfaceHolder holder){
        if(!closed)owner.stopScan("扫码已暂停");
    }
    void close(){
        closed=true;removeCallbacks(watchdog);
        worker.shutdownNow();
        if(camera!=null){
            try{camera.setPreviewCallbackWithBuffer(null);camera.setPreviewCallback(null);camera.stopPreview();}catch(RuntimeException ignored){}
            camera.release();camera=null;
        }
    }
}
