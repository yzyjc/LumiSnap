package io.github.yzyjc.lumisnap;

import com.google.zxing.*;
import com.google.zxing.common.HybridBinarizer;
import com.google.zxing.common.GlobalHistogramBinarizer;
import com.google.zxing.qrcode.QRCodeReader;

final class PairCode {
    private static final java.util.Map<DecodeHintType,Object> HINTS=
        java.util.Collections.singletonMap(DecodeHintType.TRY_HARDER,Boolean.TRUE);
    private static String decode(LuminanceSource image,boolean global) {
        try {
            Binarizer bin=global?new GlobalHistogramBinarizer(image):new HybridBinarizer(image);
            return new QRCodeReader().decode(new BinaryBitmap(bin),HINTS).getText();
        } catch(ReaderException miss){return null;}
    }
    static String read(byte[] data,int width,int height) {
        if(width<64 || height<64 || data==null || data.length<width*height)return null;
        int side=Math.min(width,height);
        int left=(width-side)/2,top=(height-side)/2;
        LuminanceSource square=new PlanarYUVLuminanceSource(data,width,height,left,top,side,side,false);
        String result=decode(square,false);
        if(result!=null && result.startsWith("LUMI1:"))return result;
        // Average neighbouring monitor subpixels before thresholding. Keep
        // native resolution for small codes and retry the full field last.
        int half=side/2;
        String retry=filtered(data,width,left,top,half,2);
        if(retry==null)retry=filtered(data,width,left+half/2,top+half/2,half,1);
        if(retry==null)retry=decode(square,true);
        if(retry==null && width!=height)
            retry=decode(new PlanarYUVLuminanceSource(data,width,height,0,0,width,height,false),false);
        return retry!=null?retry:result;
    }
    private static String filtered(byte[] data,int width,int left,int top,int half,int step){
        byte[] smooth=new byte[half*half];
        for(int y=0;y<half;y++){
            int offset=(top+step*y)*width+left;
            for(int x=0;x<half;x++,offset+=step){
                int sum=(data[offset]&255)+(data[offset+1]&255)+
                    (data[offset+width]&255)+(data[offset+width+1]&255);
                smooth[y*half+x]=(byte)((sum+2)/4);
            }
        }
        // Remove slow changes in screen brightness using a local mean.
        int stride=half+1;
        int[] sumArea=new int[stride*stride];
        for(int y=0;y<half;y++){
            int row=0;
            for(int x=0;x<half;x++){
                row+=smooth[y*half+x]&255;
                sumArea[(y+1)*stride+x+1]=row+sumArea[y*stride+x+1];
            }
        }
        int radius=Math.max(12,half/16);
        for(int y=0;y<half;y++){
            int a=Math.max(0,y-radius),b=Math.min(half,y+radius+1);
            for(int x=0;x<half;x++){
                int l=Math.max(0,x-radius),r=Math.min(half,x+radius+1);
                int total=sumArea[b*stride+r]-sumArea[b*stride+l]-sumArea[a*stride+r]+sumArea[a*stride+l];
                int delta=(smooth[y*half+x]&255)-total/((b-a)*(r-l));
                smooth[y*half+x]=(byte)Math.max(0,Math.min(255,168+delta*7));
            }
        }
        LuminanceSource small=new PlanarYUVLuminanceSource(smooth,half,half,0,0,half,half,false);
        String retry=decode(small,true);
        if(retry==null)retry=decode(small,false);
        return retry;
    }
    static byte[] key(String text,long now){
        if(text==null || !text.matches("LUMI1:[0-9]{10}:[0-9A-F]{32}"))return null;
        long expires=Long.parseLong(text.substring(6,16));
        if(expires<=now || expires>now+210)return null;
        return Beacon.parse(text.substring(17));
    }
}
