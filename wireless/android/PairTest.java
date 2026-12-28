package io.github.yzyjc.lumisnap;
import java.nio.file.*;
import java.util.Arrays;
public class PairTest {
    // Synthetic 720p preview with an off-centre rotated monitor, contrast
    // loss, a brightness gradient and screen stripes. No phone images used.
    static byte[] scene(byte[] qr,int side,double angle,int contrast,int stripe){
        byte[] out=new byte[1280*720*3/2];
        double c=Math.cos(angle),s=Math.sin(angle);
        for(int y=0;y<720;y++)for(int x=0;x<1280;x++){
            double u=x-698,v=y-348;
            double scale=296.0/side/(1+v*.00023);
            int i=(int)(148+(u*c+v*s)*scale),j=(int)(148+(v*c-u*s)*scale);
            boolean dark=i>=0&&i<296&&j>=0&&j<296&&qr[j*296+i]==16;
            int luma=125+(dark?-contrast:contrast)+(y-360)/10+(x%2==0?stripe:-stripe);
            out[y*1280+x]=(byte)Math.min(255,Math.max(0,luma));
        }
        return out;
    }
    public static void main(String[] args)throws Exception {
        byte[] pixels=Files.readAllBytes(Paths.get(args[0]));
        int count=0;
        for(int side:new int[]{150,270,430})for(double angle:new double[]{0.08,1.68,3.12,4.65})
            for(int contrast:new int[]{75,18}){
                byte[] preview=scene(pixels,side,angle,contrast,20);
                String raw=PairCode.read(preview,1280,720);
                if(Arrays.equals(PairCode.key(raw,1799999900),Beacon.parse("000102030405060708090a0b0c0d0e0f")))count++;
                else System.out.println("miss "+side+" "+angle+" "+contrast);
            }
        System.out.println("Preview samples "+count+"/24");
        if(count!=24)throw new AssertionError("preview regression");
        for(int n=0;n<4;n++){
            String raw=PairCode.read(pixels,296,296);
            if(!Arrays.equals(PairCode.key(raw,1799999900),Beacon.parse("000102030405060708090a0b0c0d0e0f")) ||
                PairCode.key(raw,1800000000)!=null || PairCode.key(raw,1799999700)!=null ||
                PairCode.key("https://example.com",1799999900)!=null)throw new AssertionError();
            byte[] next=new byte[pixels.length];
            for(int y=0;y<296;y++)for(int x=0;x<296;x++)next[(295-x)*296+y]=pixels[y*296+x];
            pixels=next;
        }
        System.out.println("PASS Windows QR -> Android, four rotations, expiration and foreign payload");
    }
}
