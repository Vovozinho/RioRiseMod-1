package com.zeronex.riorise;

public class NativeBridge {
    static {
        try { System.loadLibrary("riorise"); } catch (Throwable ignored) {}
    }
    public static native boolean init(String pkg, String configPath);
    public static native void start();
    public static native void stop();
    public static native void setFeature(String key, boolean enabled);
    public static native void setInt(String key, int value);
    public static native void setFloat(String key, float value);
    public static native void setMoneyValue(long value);
    public static native String getStatus();
    public static native void reloadConfig(String configPath);
}
