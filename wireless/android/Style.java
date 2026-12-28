package io.github.yzyjc.lumisnap;

import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.*;
import android.view.*;
import android.widget.*;

final class Style {
    static final int pine=0xff12584e,ink=0xff153731,dim=0xff57716d,mint=0xffdff4ec,
        white=0xffffffff,base=0xfff3f7f6,line=0xffd9e7e3,stage=0xff101c20;
    static GradientDrawable panel(Companion a,int color,int radius,int border){
        GradientDrawable d=new GradientDrawable();
        d.setColor(color);d.setCornerRadius(a.dp(radius));
        if(border!=0)d.setStroke(a.dp(1),border);
        return d;
    }
    static void button(Companion a,Button b,int bg,int fg,int radius){
        b.setAllCaps(false);b.setGravity(Gravity.CENTER);b.setElevation(0);
        b.setStateListAnimator(null);b.setMinHeight(0);b.setMinimumHeight(0);b.setMinWidth(0);b.setMinimumWidth(0);
        b.setBackgroundTintList(null);
        b.setBackground(new RippleDrawable(ColorStateList.valueOf(bg==pine?0x40ffffff:0x1812584e),
            panel(a,bg,radius,bg==white?line:0),null));
        b.setTextColor(new ColorStateList(new int[][]{{-android.R.attr.state_enabled},{}},new int[]{0xff90a9a3,fg}));
        b.setTypeface(Typeface.create("sans-serif-medium",Typeface.NORMAL));
        b.setPadding(a.dp(10),a.dp(10),a.dp(10),a.dp(10));
    }
    static void toggle(Switch s){
        s.setShowText(false);
        s.setTrackTintList(new ColorStateList(new int[][]{{android.R.attr.state_checked},{}},new int[]{0xff72cabc,0xffcbd8d5}));
        s.setThumbTintList(new ColorStateList(new int[][]{{android.R.attr.state_checked},{}},new int[]{pine,white}));
    }
    static void insets(View v){
        v.setOnApplyWindowInsetsListener((view,i)->{
            view.setPadding(i.getSystemWindowInsetLeft(),i.getSystemWindowInsetTop(),
                i.getSystemWindowInsetRight(),i.getSystemWindowInsetBottom());
            return i;
        });
    }
    static final class Lens extends Button{
        final Paint pen=new Paint(Paint.ANTI_ALIAS_FLAG);
        final boolean shutter;
        Lens(Companion a,boolean shot){
            super(a);shutter=shot;
            setBackground(null);setStateListAnimator(null);
            setContentDescription(shot?"拍照并发送":"拾光");
            if(!shot){setClickable(false);setFocusable(false);}
        }
        @Override protected void onDraw(Canvas c){
            c.save();c.scale(getWidth()/80f,getHeight()/80f);
            pen.setStyle(Paint.Style.FILL);
            pen.setColor(!isEnabled()?0xff9aafab:isPressed()?0xff0a4037:pine);
            if(shutter){
                c.drawCircle(40,40,isPressed()?28:32,pen);
                pen.setStyle(Paint.Style.STROKE);pen.setStrokeWidth(2.6f);c.drawCircle(40,40,38,pen);
            }else{
                c.drawRoundRect(0,0,80,80,23,23,pen);
                pen.setColor(white);pen.setStrokeWidth(6);pen.setStyle(Paint.Style.STROKE);
                pen.setStrokeCap(Paint.Cap.ROUND);
                for(int i=0;i<4;i++){
                    c.drawLine(18,32,18,22,pen);c.drawLine(18,22,22,18,pen);c.drawLine(22,18,32,18,pen);
                    c.rotate(90,40,40);
                }
                pen.setStyle(Paint.Style.FILL);pen.setColor(0xffffcf64);c.drawCircle(40,40,10.3f,pen);
                c.restore();return;
            }
            pen.setColor(white);pen.setStrokeWidth(2.7f);pen.setStyle(Paint.Style.STROKE);
            pen.setStrokeJoin(Paint.Join.ROUND);
            c.drawRoundRect(22,27,58,54,8,8,pen);
            c.drawCircle(40,40.5f,8,pen);
            pen.setStyle(Paint.Style.FILL);pen.setColor(white);c.drawCircle(52,33,2.3f,pen);
            c.restore();
        }
    }
}
