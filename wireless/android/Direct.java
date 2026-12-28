package io.github.yzyjc.lumisnap;

import android.net.*;
import android.net.wifi.WifiNetworkSpecifier;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.*;
import java.io.*;
import java.net.*;
import java.security.SecureRandom;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import javax.crypto.SecretKey;

// Android 10+. Only this socket uses the selected local-only network.
final class Direct extends ConnectivityManager.NetworkCallback {
    final Companion app;
    final ConnectivityManager manager;
    final Network wifi;
    final Handler ui=new Handler(Looper.getMainLooper());
    final SecretKey key;
    final long ticket;
    volatile boolean closed,parked,grace;
    boolean rejoining;
    void background(boolean value){
        if(closed || !online || value==parked)return;
        parked=value;
        if(directNetwork!=null)preview(null,new byte[]{(byte)(value?2:0)});
    }
    volatile Socket socket;
    boolean requested,connecting,online;
    static final class Packet {
        final byte[] bytes;
        final boolean live;
        final Photo source;
        final int generation;
        Packet(byte[] bytes,boolean live,Photo source){this.bytes=bytes;this.live=live;this.source=source;generation=source==null?0:source.generation;}
    }
    final java.util.concurrent.LinkedBlockingDeque<Packet> photos=new java.util.concurrent.LinkedBlockingDeque<>(3);
    boolean offer(byte[] jpeg){return !closed && online && photos.offerFirst(new Packet(jpeg,false,app.photo));}
    boolean video(Photo source,byte[] bytes){
        return !closed && online && photos.remainingCapacity()>1 && photos.offerLast(new Packet(bytes,true,source));
    }
    boolean matches(byte[] response,String label,String context,int count)throws Exception{
        return MessageDigest.isEqual(response,Beacon.tag(key,label,ticket,context+count).getBytes(StandardCharsets.US_ASCII));
    }
    void preview(Photo source,byte[] bytes){
        if(closed || !online)return;
        photos.removeIf(p->p.live && p.bytes.length>1);
        if(bytes.length==1)photos.removeIf(p->p.live);
        photos.offerLast(new Packet(bytes,true,source));
    }
    Direct(Companion app,SecretKey key,long ticket){
        this.app=app;this.key=key;this.ticket=ticket;
        manager=app.getSystemService(ConnectivityManager.class);
        Network n=manager.getActiveNetwork();
        NetworkCapabilities caps=n==null?null:manager.getNetworkCapabilities(n);
        wifi=caps!=null && caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) &&
            !caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)?n:null;
    }
    void report(String state,String message){
        if(closed)return;
        android.util.Log.i("LumiLink",state);
        app.status.setText(message);
    }
    volatile DatagramSocket listener;
    static final String CHANNEL="directChannelMHz";
    static final String DELAY="directDelayMs";
    int prepare;
    long requestedAt,joinTime;
    boolean preferred;
    Network directNetwork;
    int frequency;
    void rememberChannel(){
        if(!closed && online && directNetwork!=null && frequency>0 &&
            app.getPreferences(0).getInt(CHANNEL,0)!=frequency){
            app.getPreferences(0).edit().putInt(CHANNEL,frequency).apply();
            android.util.Log.i("LumiLink","channel_saved "+frequency);
        }
    }
    @Override public void onCapabilitiesChanged(Network n,NetworkCapabilities caps){
        if(closed || !requested || !n.equals(directNetwork) || Build.VERSION.SDK_INT<34)return;
        if(caps.getTransportInfo() instanceof WifiInfo){
            frequency=((WifiInfo)caps.getTransportInfo()).getFrequency();
            rememberChannel();
        }
    }
    NetworkRequest networkRequest(String name,String pass,boolean optimize){
        WifiNetworkSpecifier.Builder spec=new WifiNetworkSpecifier.Builder().setSsid(name).setWpa2Passphrase(pass);
        if(optimize && Build.VERSION.SDK_INT>=34){
            int cached=app.getPreferences(0).getInt(CHANNEL,0);
            if(cached>0 && app.getSystemService(WifiManager.class).getMaxNumberOfChannelsPerNetworkSpecifierRequest()>0){
                spec.setPreferredChannelsFrequenciesMhz(new int[]{cached});
                preferred=true;
            }
        }
        return new NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
            .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).setNetworkSpecifier(spec.build()).build();
    }
    void clearHint(){
        preferred=false;
        app.getPreferences(0).edit().remove(CHANNEL).remove(DELAY).apply();
    }
    void discover(){
        // Let Windows finish its short LAN probe and publish the temporary AP
        // before Android's first Wi-Fi scan. A LAN match still connects immediately.
        android.content.SharedPreferences prefs=app.getPreferences(0);
        prepare=Beacon.prepareMillis(prefs.getInt(CHANNEL,0)>0,prefs.getInt(DELAY,0));
        int delay=Beacon.scanDelay(prepare,wifi==null);
        android.util.Log.i("LumiLink",(wifi==null?"direct_ms ":"lan_ms ")+delay);
        ui.postDelayed(this::request,delay);
        if(wifi==null)return;
        new Thread(()->{
            try(DatagramSocket udp=new DatagramSocket(null)){
                listener=udp;
                if(closed)return;
                wifi.bindSocket(udp);
                udp.bind(new InetSocketAddress(47732));
                udp.setSoTimeout(400);
                long end=SystemClock.elapsedRealtime()+prepare;
                byte[] buffer=new byte[65];
                while(!closed && SystemClock.elapsedRealtime()<end){
                    DatagramPacket packet=new DatagramPacket(buffer,buffer.length);
                    try{udp.receive(packet);}catch(SocketTimeoutException e){continue;}
                    InetAddress from=packet.getAddress();
                    if(packet.getLength()!=64 || !(from instanceof Inet4Address) || !from.isSiteLocalAddress())continue;
                    byte[] ip=from.getAddress();
                    String peer=Long.toString(java.nio.ByteBuffer.wrap(ip).getInt()&0xffffffffL);
                    if(!MessageDigest.isEqual(java.util.Arrays.copyOf(buffer,64),
                        Beacon.tag(key,"lan",ticket,peer).getBytes(StandardCharsets.US_ASCII)))continue;
                    ui.post(()->{
                        if(closed || requested || connecting)return;
                        connecting=true;report("lan","已发现局域网内的电脑，正在验证…");
                        new Thread(()->communicate(wifi,ip,true),"LumiLAN").start();
                    });
                    break;
                }
            }catch(Exception ignored){}finally{listener=null;}
        },"LumiDiscovery").start();
    }
    void request(){
        if(closed || connecting || requested)return;
        try{
            requestedAt=SystemClock.elapsedRealtime();
            DatagramSocket udp=listener;
            if(udp!=null)udp.close();
            String name="DIRECT-LS-"+Beacon.tag(key,"ssid",ticket,"").substring(0,12);
            String pass=Beacon.tag(key,"wifi",ticket,"").substring(0,32);
            try{
                NetworkRequest req=networkRequest(name,pass,true);
                report(preferred?"request_preferred":"request","正在直连 · 如系统提示，请选择 "+name);
                manager.requestNetwork(req,this,ui,rejoining?12000:55000);
            }catch(IllegalArgumentException | UnsupportedOperationException e){
                clearHint();
                report("request_full","正在使用全频段搜索…");
                manager.requestNetwork(networkRequest(name,pass,false),this,ui,rejoining?12000:55000);
            }
            requested=true;
        }catch(SecurityException e){fail("permission","需要附近设备权限，请检查系统授权");}
        catch(Exception e){fail("request_failed","无法请求临时网络，请检查 Wi-Fi 状态");}
    }
    void fail(String reason,String text){
        if(closed)return;
        report(reason,text);app.linkLost(text);
    }
    @Override public void onUnavailable(){if(!closed && preferred)clearHint();fail("unavailable","未加入临时网络，请检查 Wi-Fi 后点「重新连接」");}
    @Override public void onLost(Network n){fail("lost","无线连接已断开");}
    @Override public void onAvailable(Network n){
        if(closed)return;
        joinTime=SystemClock.elapsedRealtime()-requestedAt;
        directNetwork=n;
        report("available","已加入临时网络，正在验证电脑身份…");
        ui.postDelayed(()->{if(!connecting)fail("no_address","未取得临时网络地址");},10000);
    }
    @Override public void onLinkPropertiesChanged(Network n,LinkProperties props){
        if(closed||connecting)return;
        for(LinkAddress local:props.getLinkAddresses()){
            if(!(local.getAddress() instanceof Inet4Address) || !local.getAddress().isSiteLocalAddress())continue;
            byte[] address=local.getAddress().getAddress();
            if(address[3]==1)continue;
            address[3]=1;
            connecting=true;
            new Thread(()->communicate(n,address,false),"LumiLink").start();return;
        }
    }
    void communicate(Network network,byte[] ip,boolean lan){
        boolean online=false;
        try{
            for(int retry=0;retry<(lan?1:4) && !closed;retry++){
                try(Socket s=network.getSocketFactory().createSocket()){
                    socket=s;
                    if(closed)return;
                    try{s.connect(new InetSocketAddress(InetAddress.getByAddress(ip),47731),lan?1100:2500);}
                    catch(IOException timeout){Thread.sleep(350);continue;}
                    s.setTcpNoDelay(true);s.setSoTimeout(lan?1700:5000);
                    DataInputStream in=new DataInputStream(s.getInputStream());
                    OutputStream out=s.getOutputStream();
                    byte[] challenge=new byte[32],random=new byte[16],response=new byte[64];
                    in.readFully(challenge);new SecureRandom().nextBytes(random);
                    String nonce=Beacon.hex(random);
                    String context=new String(challenge,StandardCharsets.US_ASCII)+nonce;
                    out.write((nonce+Beacon.tag(key,"phone",ticket,context)).getBytes(StandardCharsets.US_ASCII));
                    in.readFully(response);
                    if(!MessageDigest.isEqual(response,Beacon.tag(key,"pc",ticket,context).getBytes(StandardCharsets.US_ASCII))){
                        ui.post(()->fail("auth_failed","电脑身份验证未通过"));return;
                    }
                    out.write(Beacon.tag(key,"ready",ticket,context).getBytes(StandardCharsets.US_ASCII));
                    out.write('?');
                    if(in.read()!='!')throw new IOException();
                    s.setSoTimeout(5000);online=true;
                    javax.crypto.spec.SecretKeySpec aes=new javax.crypto.spec.SecretKeySpec(
                        Beacon.macBytes(key,"photo",ticket,context),"AES");
                    ui.post(()->{
                        if(closed)return;
                        this.online=true;rememberChannel();
                        if(!lan && !rejoining && joinTime>0){
                            int next=Beacon.nextDelay(prepare,joinTime);
                            app.getPreferences(0).edit().putInt(DELAY,next).apply();
                        }
                        app.capture.setVisibility(android.view.View.VISIBLE);
                        report("authenticated","已连接电脑 · 点击下方按钮开始拍照");
                        app.authenticated();
                    });
                    SecretKey liveKey=new javax.crypto.spec.SecretKeySpec(Beacon.macBytes(key,"preview",ticket,context),"AES");
                    int count=0;
                    DataOutputStream writer=new DataOutputStream(out);
                    while(!closed){
                        Packet item=photos.poll(parked?2800:900,java.util.concurrent.TimeUnit.MILLISECONDS);
                        if(item==null){out.write('?');if(in.read()!='!')break;continue;}
                        byte[] jpg=item.bytes;
                        if(++count<=0)break;
                        byte[] iv=java.nio.ByteBuffer.allocate(12).putLong(0).putInt(count).array();
                        javax.crypto.Cipher cipher=javax.crypto.Cipher.getInstance("AES/GCM/NoPadding");
                        cipher.init(javax.crypto.Cipher.ENCRYPT_MODE,item.live?liveKey:aes,new javax.crypto.spec.GCMParameterSpec(128,iv));
                        boolean avc=item.live && jpg[0]==72;
                        byte[] packet=cipher.doFinal(jpg);
                        if(item.live || item.source!=null)java.util.Arrays.fill(jpg,(byte)0);
                        if(closed)break;
                        writer.writeByte(item.live?'V':'J');writer.writeInt(packet.length);writer.write(packet);
                        s.setSoTimeout(16000);in.readFully(response);s.setSoTimeout(5000);
                        if(item.live){
                            if(jpg.length==1){
                                grace=matches(response,"parked",context,count);
                                if(grace){
                                    android.util.Log.i("LumiLink","resume_supported");
                                    continue;
                                }
                            }
                            boolean snap=matches(response,"shutter",context,count);
                            boolean ok=snap || matches(response,"previewed",context,count);
                            boolean fallback=!ok && matches(response,"fallback",context,count);
                            if(!ok && !fallback && matches(response,"buffering",context,count))continue;
                            if(!ok && !fallback && !matches(response,"dismissed",context,count))break;
                            if(jpg.length>1)ui.post(()->{
                                Photo p=item.source;
                                if(closed || p==null || app.photo!=p || p.generation!=item.generation || !p.sharing)return;
                                if(fallback){if(avc)p.compat();return;}
                                p.previewResult(ok);
                                if(ok)p.frameAck(avc);
                                if(snap && p.remote.isChecked() && !p.busy && p.configured && p.hasWindowFocus()){
                                    android.util.Log.i("LumiLink","remote_shutter");
                                    p.take();
                                }
                            });
                            continue;
                        }
                        boolean opened=MessageDigest.isEqual(response,Beacon.tag(key,"opened",ticket,context+count).getBytes(StandardCharsets.US_ASCII));
                        if(!opened && !MessageDigest.isEqual(response,Beacon.tag(key,"failed",ticket,context+count).getBytes(StandardCharsets.US_ASCII)))break;
                        ui.post(()->{
                            if(closed)return;
                            String note=opened?"已在电脑打开照片":"电脑未能打开照片，请检查预览版";
                            report(opened?"photo_opened":"editor_failed",note);
                            if(item.source==null)app.systemReceipt(jpg,opened);
                            else if(app.photo==item.source)app.photo.finish(note);
                        });
                    }
                    break;
                }
            }
        }catch(Exception ignored){}
        if(!closed){
            if(lan && !online){
                ui.post(()->{if(!closed){connecting=false;request();}});
                return;
            }
            final boolean connected=online;
            ui.post(()->fail(connected?"disconnected":"transport_failed",connected?"电脑已断开":"未完成连接，请检查电脑端网络和防火墙"));
        }
    }
    void close(){
        closed=true;photos.clear();ui.removeCallbacksAndMessages(null);
        DatagramSocket udp=listener;if(udp!=null)udp.close();
        if(requested)try{manager.unregisterNetworkCallback(this);}catch(RuntimeException ignored){}
        if(socket!=null)try{socket.close();}catch(IOException ignored){}
    }
}
