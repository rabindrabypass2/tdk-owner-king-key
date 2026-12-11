package com.tdkowner.kingkey;

final class NativeGate {
    static {
        System.loadLibrary("tdkgate");
    }

    private NativeGate() {}

    static native void nReset();

    static native boolean nOk();

    static native void nShow(MainActivity activity);

    static native void nAct(MainActivity activity, int actionCode);

    static native void nBack(MainActivity activity);

    static native String nJs(MainActivity activity);
}
