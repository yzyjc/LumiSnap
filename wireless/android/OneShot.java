package io.github.yzyjc.lumisnap;

import android.content.*;
import android.database.*;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.*;

// Only the single URI granted to the system camera resolves. No directory access.
public final class OneShot extends ContentProvider {
    static volatile Uri active;
    static File file(Context c){return new File(c.getCacheDir(),"system-shot.jpg");}
    static Uri begin(Context c)throws IOException{
        clear(c);
        if(!file(c).createNewFile())throw new IOException();
        active=Uri.parse("content://"+c.getPackageName()+".shot/"+java.util.UUID.randomUUID()+".jpg");
        return active;
    }
    static void clear(Context c){
        Uri old=active;active=null;
        if(old!=null)c.revokeUriPermission(old,Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        file(c).delete();
    }
    @Override public boolean onCreate(){file(getContext()).delete();return true;}
    @Override public String getType(Uri u){return u.equals(active)?"image/jpeg":null;}
    @Override public ParcelFileDescriptor openFile(Uri u,String mode)throws FileNotFoundException{
        if(!u.equals(active))throw new FileNotFoundException();
        return ParcelFileDescriptor.open(file(getContext()),ParcelFileDescriptor.parseMode(mode));
    }
    @Override public Cursor query(Uri u,String[] cols,String selection,String[] args,String sort){
        if(!u.equals(active))return null;
        if(cols==null)cols=new String[]{OpenableColumns.DISPLAY_NAME,OpenableColumns.SIZE};
        MatrixCursor c=new MatrixCursor(cols);
        MatrixCursor.RowBuilder row=c.newRow();
        for(String k:cols){
            if(OpenableColumns.DISPLAY_NAME.equals(k))row.add("LumiSnap.jpg");
            else if(OpenableColumns.SIZE.equals(k))row.add(file(getContext()).length());
            else row.add(null);
        }
        return c;
    }
    @Override public Uri insert(Uri u,ContentValues v){throw new UnsupportedOperationException();}
    @Override public int update(Uri u,ContentValues v,String s,String[] args){return 0;}
    @Override public int delete(Uri u,String s,String[] args){return 0;}
}