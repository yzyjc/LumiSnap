package io.github.yzyjc.lumisnap;

import android.graphics.ImageFormat;
import android.graphics.SurfaceTexture;
import android.hardware.camera2.*;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.os.Build;
import android.util.SizeF;
import java.util.*;

// Per-activity metadata. A readable characteristic does not imply a usable camera.
final class RearLenses {
    static final class Lens {
        final String id;
        final float focal,eq;
        final Set<String> children;
        boolean blocked;
        Lens(String id,CameraCharacteristics c){
            this.id=id;
            float[] f=c.get(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS);
            SizeF size=c.get(CameraCharacteristics.SENSOR_INFO_PHYSICAL_SIZE);
            focal=f==null || f.length==0?0:f[0];
            eq=size==null || size.getWidth()<=0?0:(float)(43.27*focal/Math.hypot(size.getWidth(),size.getHeight()));
            children=Build.VERSION.SDK_INT>=28?c.getPhysicalCameraIds():Collections.emptySet();
        }
    }
    final LinkedHashMap<String,Lens> all=new LinkedHashMap<>();
    String main,wide,tele;
    float wideBase,teleBase;
    boolean dijun;
    RearLenses(CameraManager manager)throws CameraAccessException{
        LinkedHashSet<String> queue=new LinkedHashSet<>(Arrays.asList(manager.getCameraIdList()));
        // Some ROMs omit ordinary rear cameras from the public enumeration.
        for(int i=0;i<=9;i++)queue.add(Integer.toString(i));
        boolean is15S="dijun".equals(Build.DEVICE)||"25042PN24C".equals(Build.MODEL);
        HashSet<String> tried=new HashSet<>();
        while(!queue.isEmpty() && tried.size()<32){
            String id=queue.iterator().next();queue.remove(id);
            if(!tried.add(id))continue;
            // These composite IDs open but fail stream configuration on the 15S Pro.
            if(is15S && ("4".equals(id)||"8".equals(id)))continue;
            try{
                CameraCharacteristics c=manager.getCameraCharacteristics(id);
                if(!Integer.valueOf(CameraCharacteristics.LENS_FACING_BACK).equals(c.get(CameraCharacteristics.LENS_FACING)))continue;
                Lens lens=new Lens(id,c);
                queue.addAll(lens.children);
                StreamConfigurationMap map=c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
                if(map==null || map.getOutputSizes(ImageFormat.JPEG)==null || map.getOutputSizes(SurfaceTexture.class)==null)continue;
                if(lens.focal<=0 && tried.size()>1 && lens.children.isEmpty())continue;
                all.put(id,lens);
                if(main==null)main=id;
                android.util.Log.i("LumiLens","candidate id="+id+" focal="+lens.focal+" eq="+lens.eq+" children="+lens.children);
            }catch(Exception unavailable){/* optional or inaccessible ID */}
        }
        if(main==null)throw new IllegalStateException();
        Lens m=all.get(main);
        dijun=is15S &&
            "0".equals(main) && near("0",6.68f) && near("2",2.16f) && near("3",19.4f);
        if(dijun){wide="2";tele="3";wideBase=.6f;teleBase=5;return;}
        // Prefer an OEM's native continuous zoom if its default camera already supports it.
        if(!m.children.isEmpty() || m.eq<=0)return;
        for(Lens lens:all.values()){
            if(!lens.children.isEmpty() || lens.eq<=0)continue;
            float base=Math.round(10*lens.eq/m.eq)/10f;
            if(base>=.4f && base<=.85f && (wide==null || base<wideBase)){wide=lens.id;wideBase=base;}
            if(base>=1.5f && base<=10 && (tele==null || base<teleBase)){tele=lens.id;teleBase=base;}
        }
    }
    boolean near(String id,float f){return all.containsKey(id)&&Math.abs(all.get(id).focal-f)<.06f;}
    boolean usable(String id){return id!=null && (id.equals(main)||id.equals(wide)||id.equals(tele)) && !all.get(id).blocked;}
    float base(String id){return id.equals(wide)?wideBase:id.equals(tele)?teleBase:1f;}
    String name(String id){
        if(id.equals(wide))return "超广角";
        if(id.equals(tele))return "长焦";
        if(id.equals(main))return "主摄";
        return all.get(id).children.isEmpty()?"后摄":"逻辑多摄";
    }
    void failed(String id){
        Lens lens=all.get(id);
        if(lens!=null && !id.equals(main))lens.blocked=true;
    }
}
