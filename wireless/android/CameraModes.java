package io.github.yzyjc.lumisnap;

import android.graphics.ImageFormat;
import android.graphics.SurfaceTexture;
import android.hardware.camera2.*;
import android.os.Build;
import java.util.Arrays;

final class CameraModes {
    static boolean has(int[] values,int mode){
        if(values!=null)for(int value:values)if(value==mode)return true;
        return false;
    }
    static final int STANDARD=-1,HQ=-2,SCENE_HDR=-3;
    static String describe(CameraManager manager,java.util.Map<String,Integer> choices){
        choices.put("标准拍照",STANDARD);
        boolean first=true;
        StringBuilder result=new StringBuilder();
        try{
            for(String id:manager.getCameraIdList()){
                CameraCharacteristics c=manager.getCameraCharacteristics(id);
                if(c.get(CameraCharacteristics.LENS_FACING)!=CameraCharacteristics.LENS_FACING_BACK)continue;
                String line="后摄 "+id+" · ";
                String range=Build.VERSION.SDK_INT>=30?String.valueOf(c.get(CameraCharacteristics.CONTROL_ZOOM_RATIO_RANGE)):"crop";
                String physical=Build.VERSION.SDK_INT>=28?c.getPhysicalCameraIds().toString():"[]";
                android.util.Log.i("LumiLens","back id="+id+" zoom="+range+" physical="+physical+" focal="+
                    Arrays.toString(c.get(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS)));
                result.append("镜头 ").append(id).append(" · 变焦 ").append(range).append("\n");
                if(Build.VERSION.SDK_INT>=31){
                    try{line+=Extensions.list(manager,id,first?choices:null);}
                    catch(Exception e){line+="扩展查询失败 "+e.getClass().getSimpleName();}
                }else line+="系统版本不支持相机扩展";
                int[] scenes=c.get(CameraCharacteristics.CONTROL_AVAILABLE_SCENE_MODES);
                boolean hdr=has(scenes,CaptureRequest.CONTROL_SCENE_MODE_HDR);
                boolean noise=has(c.get(CameraCharacteristics.NOISE_REDUCTION_AVAILABLE_NOISE_REDUCTION_MODES),CaptureRequest.NOISE_REDUCTION_MODE_HIGH_QUALITY);
                boolean edge=has(c.get(CameraCharacteristics.EDGE_AVAILABLE_EDGE_MODES),CaptureRequest.EDGE_MODE_HIGH_QUALITY);
                if(first){
                    if(noise || edge)choices.put("高质量处理",HQ);
                    if(hdr)choices.put("场景 HDR",SCENE_HDR);
                    first=false;
                }
                android.util.Log.i("LumiModes",line+" scenes="+Arrays.toString(scenes)+" noiseHQ="+noise+" edgeHQ="+edge);
                result.append(line).append("\nCamera2 · ").append(hdr?"HDR  ":"").append(noise?"高质量降噪  ":"").append(edge?"高质量锐化":"").append(!hdr&&!noise&&!edge?"标准拍照":"").append("\n\n");
            }
        }catch(Exception e){return "无法查询相机，请检查相机权限";}
        return result.length()>0?result.toString().trim():"未发现后置摄像头";
    }
    static final class Extensions {
        static String name(int mode){
            switch(mode){
                case CameraExtensionCharacteristics.EXTENSION_AUTOMATIC:return "自动";
                case CameraExtensionCharacteristics.EXTENSION_HDR:return "HDR";
                case CameraExtensionCharacteristics.EXTENSION_NIGHT:return "夜景";
                case CameraExtensionCharacteristics.EXTENSION_BOKEH:return "人像";
                case CameraExtensionCharacteristics.EXTENSION_FACE_RETOUCH:return "美颜";
                default:return "模式"+mode;
            }
        }
        static String list(CameraManager manager,String id,java.util.Map<String,Integer> choices)throws CameraAccessException {
            CameraExtensionCharacteristics c=manager.getCameraExtensionCharacteristics(id);
            StringBuilder s=new StringBuilder();
            for(int mode:c.getSupportedExtensions()){
                if(c.getExtensionSupportedSizes(mode,ImageFormat.JPEG).isEmpty() ||
                   c.getExtensionSupportedSizes(mode,SurfaceTexture.class).isEmpty())continue;
                if(s.length()>0)s.append("、");
                s.append(name(mode));
                if(choices!=null)choices.put("系统"+name(mode),mode);
            }
            return s.length()==0?"未开放可拍照的系统扩展":"系统扩展  "+s;
        }
    }
}
