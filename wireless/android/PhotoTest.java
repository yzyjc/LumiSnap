package io.github.yzyjc.lumisnap;

import java.awt.image.BufferedImage;
import java.io.ByteArrayOutputStream;
import java.nio.file.*;
import javax.imageio.ImageIO;
import javax.crypto.Cipher;
import javax.crypto.spec.*;

public class PhotoTest {
    public static void main(String[] args) throws Exception {
        BufferedImage image=new BufferedImage(640,480,BufferedImage.TYPE_INT_RGB);
        for(int y=0;y<480;y++)for(int x=0;x<640;x++)
            image.setRGB(x,y,y<240?0xffff0000:0xff0000ff);
        ByteArrayOutputStream data=new ByteArrayOutputStream();
        ImageIO.write(image,"jpeg",data);
        byte[] jpg=data.toByteArray();
        byte[] exif={-1,-31,0,34,69,120,105,102,0,0,73,73,42,0,8,0,0,0,1,0,18,1,3,0,1,0,0,0,6,0,0,0,0,0,0,0};
        data.reset();data.write(jpg,0,2);data.write(exif);data.write(jpg,2,jpg.length-2);
        Cipher cipher=Cipher.getInstance("AES/GCM/NoPadding");
        byte[] iv=new byte[12];iv[11]=1;
        SecretKeySpec k=new SecretKeySpec(Beacon.parse("000102030405060708090a0b0c0d0e0f"),"HmacSHA256");
        cipher.init(Cipher.ENCRYPT_MODE,new SecretKeySpec(Beacon.macBytes(k,"photo",123,"fixture"),"AES"),new GCMParameterSpec(128,iv));
        Files.write(Paths.get(args[0]),cipher.doFinal(data.toByteArray()));
        iv[11]=2;
        cipher.init(Cipher.ENCRYPT_MODE,new SecretKeySpec(Beacon.macBytes(k,"preview",123,"fixture"),"AES"),new GCMParameterSpec(128,iv));
        Files.write(Paths.get("preview.test"),cipher.doFinal(jpg));
    }
}
