package com.colindyckes.wxwidgets;

import android.graphics.SurfaceTexture;
import android.os.Handler;
import android.os.HandlerThread;

/** Detached decoder consumer; callback dispatch never runs on the Qt or UI thread. */
public final class WxLiveInput {
    private final SurfaceTexture input;
    private final HandlerThread callbacks = new HandlerThread("Wx live frame signals");
    private static native void nativeFrame(long id);
    public WxLiveInput(long id, int w, int h) {
        input = new SurfaceTexture(false);
        input.setDefaultBufferSize(w, h);
        callbacks.start();
        input.setOnFrameAvailableListener(t -> nativeFrame(id), new Handler(callbacks.getLooper()));
    }
    public SurfaceTexture texture() { return input; }
    public void close() {
        input.setOnFrameAvailableListener(null);
        input.release();
        callbacks.quitSafely();
    }
}
