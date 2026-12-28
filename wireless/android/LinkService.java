package io.github.yzyjc.lumisnap;

import android.app.*;
import android.content.Intent;
import android.os.IBinder;
import java.lang.ref.WeakReference;

// Only the existing device session stays alive. This service never opens a camera.
public final class LinkService extends Service {
    private static WeakReference<Companion> owner=new WeakReference<>(null);
    static void hold(Companion app){
        if(owner.get()==app || !app.visible)return;
        owner=new WeakReference<>(app);
        try{app.startForegroundService(new Intent(app,LinkService.class));}
        catch(RuntimeException denied){owner.clear();android.util.Log.w("LumiLink","hold_unavailable");}
    }
    static void release(Companion app){
        if(owner.get()!=app)return;
        owner.clear();app.stopService(new Intent(app,LinkService.class));
    }
    @Override public int onStartCommand(Intent intent,int flags,int id){
        Companion app=owner.get();
        if(app==null || app.direct==null){stopSelf();return START_NOT_STICKY;}
        if(intent!=null && "disconnect".equals(intent.getAction())){
            app.disconnect("已断开连接");stopSelf();return START_NOT_STICKY;
        }
        try{
            String channel="wireless";
            getSystemService(NotificationManager.class).createNotificationChannel(
                new NotificationChannel(channel,"无线连接",NotificationManager.IMPORTANCE_LOW));
            PendingIntent end=PendingIntent.getService(this,0,new Intent(this,LinkService.class)
                .setAction("disconnect"),PendingIntent.FLAG_IMMUTABLE);
            Notification note=new Notification.Builder(this,channel)
                .setSmallIcon(getResources().getIdentifier("lumi_mark","drawable",getPackageName()))
                .setContentTitle("拾光已连接电脑").setContentText("切到后台后停止取景，保留无线连接")
                .setOngoing(true).setOnlyAlertOnce(true)
                .addAction(new Notification.Action.Builder((android.graphics.drawable.Icon)null,"断开",end).build()).build();
            if(android.os.Build.VERSION.SDK_INT>=29)
                startForeground(23,note,android.content.pm.ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
            else startForeground(23,note);
            android.util.Log.i("LumiLink","hold_active");
        }catch(RuntimeException denied){
            android.util.Log.w("LumiLink","hold_denied");owner.clear();stopSelf();
        }
        return START_NOT_STICKY;
    }
    @Override public void onTaskRemoved(Intent intent){
        Companion app=owner.get();
        if(app!=null)app.disconnect("已退出拾光");
        stopSelf();
    }
    @Override public IBinder onBind(Intent intent){return null;}
}
