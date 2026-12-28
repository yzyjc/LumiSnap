-keep class io.github.yzyjc.lumisnap.OneShot { *; }
-keep class io.github.yzyjc.lumisnap.LinkService { *; }
-keep class io.github.yzyjc.lumisnap.Companion { *; }

# Android EnumMap calls values() reflectively after a QR code is decoded.
-keepclassmembers enum com.google.zxing.** {
    public static **[] values();
    public static ** valueOf(java.lang.String);
}
