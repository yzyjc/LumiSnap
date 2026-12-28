package io.github.yzyjc.lumisnap;
import javax.crypto.spec.SecretKeySpec;
public class BeaconTest {
    public static void main(String[] args) throws Exception {
        SecretKeySpec k=new SecretKeySpec(Beacon.parse("0001 0203 0405 0607 0809 0a0b 0c0d 0e0f"),"HmacSHA256");
        if(!Beacon.tag(k,"phone",360000000L,"fixture").equals("6013ED1BA6FDE1011775367D8051918B37142948FE5609D374365AF4FB8CA44E"))throw new AssertionError();
        if(Beacon.nextTicket(100,100)!=101 || Beacon.nextTicket(100,101)!=102 ||
            Beacon.nextTicket(100,85)!=100 || Beacon.nextTicket(100,200)!=100)throw new AssertionError();
        System.out.println("Restart ticket tests PASS");
        if(Beacon.prepareMillis(false,2800)!=3650 || Beacon.prepareMillis(true,0)!=3050 ||
           Beacon.nextDelay(3050,2000)!=2800 || Beacon.nextDelay(2800,13000)!=3650 ||
           Beacon.nextDelay(3650,1900)!=3050 || Beacon.nextDelay(2800,4100)!=3050 ||
           Beacon.prepareMillis(true,3650)!=3650 || Beacon.prepareMillis(true,2800)!=2800)
            throw new AssertionError();
        System.out.println("Adaptive Wi-Fi timing PASS");
        if(Beacon.requestSlot(360000000,true)!=-1099871627776L ||
           Beacon.requestSlot(360000000,false)!=-360000000L ||
           Beacon.scanDelay(2800,true)!=1600 || Beacon.scanDelay(3050,true)!=1850 ||
           Beacon.scanDelay(3650,false)!=3650)throw new AssertionError();
        System.out.println("Direct and LAN timing PASS");
        int posture=-1;
        for(int d:new int[]{0,90,180,270,0}){
            posture=CameraMath.posture(posture,d);
            if(posture!=d || CameraMath.posture(posture,-1)!=d || CameraMath.posture(posture,d+43)!=d)throw new AssertionError();
        }
        if(CameraMath.posture(0,314)!=0 || CameraMath.posture(0,281)!=270 || CameraMath.posture(270,359)!=0)throw new AssertionError();
        System.out.println("Camera orientation and hysteresis PASS");
        String v=Beacon.token(k,60000000).toString();
        if(!v.equals("7d6d4aeb-e48c-875d-84d5-e98032d7534c") || v.equals(Beacon.token(k,60000001).toString())
            || Beacon.parse("123456")!=null)throw new AssertionError();
        System.out.println("Android token and input validation PASS");
    }
}
