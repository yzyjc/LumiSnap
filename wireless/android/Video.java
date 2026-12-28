package io.github.yzyjc.lumisnap;

import android.media.*;
import android.os.*;
import android.view.Surface;
import android.util.Size;
import java.nio.ByteBuffer;

final class Video extends MediaCodec.Callback {
    final Photo owner;
    MediaCodec codec;
    Surface surface;
    int w,h;
    byte[] config;
    boolean waiting=true;
    Video(Photo p){owner=p;}
    void start() throws Exception {
        Size[] sizes=owner.characteristics.get(android.hardware.camera2.CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP).getOutputSizes(MediaCodec.class);
        double best=Double.MAX_VALUE;
        for(Size s:sizes){
            int x=s.getWidth(),y=s.getHeight();
            if(x>1920 || y>1080 || x<640 || y<480)continue;
            double cost=1080-y+1800*Math.abs((double)x/y-(double)owner.jpeg.getWidth()/owner.jpeg.getHeight());
            if(cost<best){best=cost;w=x;h=y;}
        }
        if(w==0)throw new IllegalStateException();
        MediaFormat f=MediaFormat.createVideoFormat("video/avc",w,h);
        f.setInteger(MediaFormat.KEY_COLOR_FORMAT,MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);
        f.setInteger(MediaFormat.KEY_FRAME_RATE,30);
        f.setInteger(MediaFormat.KEY_BIT_RATE,Math.min(6500000,w*h*4));
        f.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL,1);
        f.setInteger(MediaFormat.KEY_MAX_B_FRAMES,0);
        f.setInteger(MediaFormat.KEY_PRIORITY,0);
        for(MediaCodecInfo info:new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos()){
            if(!info.isEncoder() || !info.isHardwareAccelerated())continue;
            try{
                if(!info.getCapabilitiesForType("video/avc").getVideoCapabilities().areSizeAndRateSupported(w,h,30))continue;
                codec=MediaCodec.createByCodecName(info.getName());break;
            }catch(IllegalArgumentException ignored){}
        }
        if(codec==null)throw new IllegalStateException();
        codec.setCallback(this,owner.ui);
        codec.configure(f,null,null,MediaCodec.CONFIGURE_FLAG_ENCODE);
        surface=codec.createInputSurface();codec.start();
        android.util.Log.i("LumiLink","avc_encoder "+w+"x"+h);
    }
    void close(){
        if(codec!=null){try{codec.release();}catch(Exception ignored){}codec=null;}
        if(surface!=null){surface.release();surface=null;}
    }
    @Override public void onInputBufferAvailable(MediaCodec c,int index){}
    @Override public void onOutputFormatChanged(MediaCodec c,MediaFormat format){
        if(owner.video!=this)return;
        ByteBuffer a=format.getByteBuffer("csd-0"),b=format.getByteBuffer("csd-1");
        if(a==null)return;
        int n=a.remaining();config=new byte[n+(b==null?0:b.remaining())];
        a.get(config,0,n);if(b!=null)b.get(config,n,b.remaining());
    }
    @Override public void onError(MediaCodec c,MediaCodec.CodecException e){
        if(owner.video==this)owner.compat();
    }
    @Override public void onOutputBufferAvailable(MediaCodec c,int index,MediaCodec.BufferInfo info){
        if(c!=codec)return;
        try{
            if(owner.video!=this || !owner.sharing || info.size<=0 || owner.owner.direct==null)return;
            ByteBuffer src=c.getOutputBuffer(index);
            if((info.flags&MediaCodec.BUFFER_FLAG_CODEC_CONFIG)!=0){
                config=new byte[info.size];src.get(config);return;
            }
            boolean sync=(info.flags&MediaCodec.BUFFER_FLAG_KEY_FRAME)!=0;
            if(waiting && !sync)return;
            int prefix=sync && config!=null?config.length:0;
            if(info.size+prefix+7>2097152)throw new IllegalStateException();
            ByteBuffer packet=ByteBuffer.allocate(7+prefix+info.size);
            packet.put((byte)'H').put(owner.flags()).put((byte)(owner.rotation()/90)).putShort((short)w).putShort((short)h);
            if(prefix>0)packet.put(config);
            packet.put(src);
            if(owner.owner.direct.video(owner,packet.array()))waiting=false;
            else{
                waiting=true;
                Bundle params=new Bundle();params.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME,0);
                c.setParameters(params);
            }
        }catch(Exception e){owner.ui.post(()->{if(owner.video==this)owner.compat();});}
        finally{try{c.releaseOutputBuffer(index,false);}catch(Exception ignored){}}
    }
}
