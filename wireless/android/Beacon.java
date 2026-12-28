package io.github.yzyjc.lumisnap;

import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.util.UUID;
import javax.crypto.Mac;
import javax.crypto.SecretKey;

final class Beacon {
    // Allow time for the LAN probe and AP startup. A slow join also includes
    // any user response time, so only back off for one successful cycle.
    static int prepareMillis(boolean known,int previous){
        if(!known || previous>=3650)return 3650;
        return previous==2800?2800:3050;
    }
    static long requestSlot(long ticket,boolean directOnly){
        return -(ticket+(directOnly?(1L<<40):0));
    }
    static int scanDelay(int baseline,boolean directOnly){
        return directOnly ? baseline-1200 : baseline;
    }
    static int nextDelay(int delay,long joinMillis){
        if(joinMillis>=6500)return 3650;
        if(delay==3650)return 3050;
        if(joinMillis<=3000)return 2800;
        return 3050;
    }
    static long nextTicket(long now,long previous){
        return previous>=now && previous<now+5 ? previous+1 : now;
    }
    static String hex(byte[] bytes){
        final String chars="0123456789ABCDEF";
        StringBuilder out=new StringBuilder();
        for(byte b:bytes)out.append(chars.charAt((b&255)>>4)).append(chars.charAt(b&15));
        return out.toString();
    }
    static String tag(SecretKey key,String label,long ticket,String context) throws GeneralSecurityException {
        return hex(macBytes(key,label,ticket,context));
    }
    static byte[] macBytes(SecretKey key,String label,long ticket,String context) throws GeneralSecurityException {
        Mac mac=Mac.getInstance("HmacSHA256");
        mac.init(key);
        return mac.doFinal(("LumiSnap/direct/v1/"+label+"/"+ticket+"/"+context).getBytes(StandardCharsets.US_ASCII));
    }
    static UUID token(SecretKey key, long slot) throws GeneralSecurityException {
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(key);
        ByteBuffer b = ByteBuffer.wrap(mac.doFinal(("LumiSnap/ble/v1/" + slot).getBytes(StandardCharsets.US_ASCII)));
        // The final two UUID bytes appear first in the little-endian BLE field.
        return new UUID(b.getLong(), (b.getLong() & ~0xffffL) | 0x534cL);
    }
    static byte[] parse(String input) {
        String hex=input.replace(" ","").replace("-","");
        if(!hex.matches("[0-9a-fA-F]{32}"))return null;
        byte[] result=new byte[16];
        for(int i=0;i<16;i++)result[i]=(byte)Integer.parseInt(hex.substring(2*i,2*i+2),16);
        return result;
    }
}
