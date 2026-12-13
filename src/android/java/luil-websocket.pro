# Applications that shrink Java classes must keep the JNI transport entry points.
-keep class io.github.yuldk.luil.WebSocketTransport { *; }
-keepclassmembers class io.github.yuldk.luil.LuilActivity {
    public boolean luilConnect(int);
    public void luilPresent(java.lang.String,boolean);
    public java.lang.String luilPoll();
}
