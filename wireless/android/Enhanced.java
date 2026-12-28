package io.github.yzyjc.lumisnap;

import android.graphics.ImageFormat;
import android.graphics.SurfaceTexture;
import android.hardware.camera2.*;
import android.hardware.camera2.params.*;
import android.util.Size;
import java.util.*;
import java.util.concurrent.Executor;

// Loaded only for a supported, explicitly selected Camera2 extension on API 31+.
final class Enhanced {
    final Photo photo;
    final int mode;
    final Executor main;
    CameraExtensionSession session;
    Enhanced(Photo photo,CameraManager manager,String id,int mode)throws CameraAccessException{
        this.photo=photo;this.mode=mode;main=photo.owner.getMainExecutor();
        CameraExtensionCharacteristics caps=manager.getCameraExtensionCharacteristics(id);
        if(!caps.getSupportedExtensions().contains(mode))throw new IllegalArgumentException();
        Size jpeg=null,preview=null;
        for(Size s:caps.getExtensionSupportedSizes(mode,ImageFormat.JPEG)){
            long n=(long)s.getWidth()*s.getHeight();
            if(n<=24000000 && (jpeg==null || n>(long)jpeg.getWidth()*jpeg.getHeight()))jpeg=s;
        }
        if(jpeg==null)throw new IllegalArgumentException();
        double score=Double.MAX_VALUE;
        for(Size s:caps.getExtensionSupportedSizes(mode,SurfaceTexture.class)){
            double v=Math.abs(s.getWidth()-1280)+5000*Math.abs((double)s.getWidth()/s.getHeight()-(double)jpeg.getWidth()/jpeg.getHeight());
            if(v<score){score=v;preview=s;}
        }
        if(preview==null)throw new IllegalArgumentException();
        photo.jpeg=jpeg;photo.previewSize=preview;
    }
    void configure()throws CameraAccessException{
        List<OutputConfiguration> outputs=Arrays.asList(new OutputConfiguration(photo.preview),
            new OutputConfiguration(photo.reader.getSurface()));
        ExtensionSessionConfiguration config=new ExtensionSessionConfiguration(mode,outputs,main,
            new CameraExtensionSession.StateCallback(){
                @Override public void onConfigureFailed(CameraExtensionSession s){photo.fallback();}
                @Override public void onConfigured(CameraExtensionSession s){
                    session=s;
                    if(photo.closed){close();return;}
                    try{
                        CaptureRequest.Builder b=photo.device.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
                        b.addTarget(photo.preview);
                        s.setRepeatingRequest(b.build(),main,new CameraExtensionSession.ExtensionCaptureCallback(){});
                        photo.ready("系统"+CameraModes.Extensions.name(mode));
                    }catch(Exception e){photo.fallback();}
                }
            });
        photo.device.createExtensionSession(config);
    }
    void take(CaptureRequest request)throws CameraAccessException{
        session.capture(request,main,new CameraExtensionSession.ExtensionCaptureCallback(){
            @Override public void onCaptureFailed(CameraExtensionSession s,CaptureRequest r){photo.fallback();}
            @Override public void onCaptureFailed(CameraExtensionSession s,CaptureRequest r,int reason){photo.fallback();}
        });
    }
    void close(){if(session!=null)try{session.close();}catch(Exception ignored){}}
}
