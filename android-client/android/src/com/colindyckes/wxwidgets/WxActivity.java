package com.colindyckes.wxwidgets;

import android.os.Build;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ContentValues;
import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.os.Environment;
import android.provider.MediaStore;
import java.io.File;
import java.io.FileInputStream;
import java.io.OutputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import android.view.WindowInsets;
import android.view.WindowManager;

import org.qtproject.qt.android.bindings.QtActivity;

public class WxActivity extends QtActivity {
    private static final String PAIRING_KEY = "WxRemoteDesktopPairingV1";
    public static String wxProtectPairing(String text) {
        try {
            java.security.KeyStore ks=java.security.KeyStore.getInstance("AndroidKeyStore");ks.load(null);
            if(!ks.containsAlias(PAIRING_KEY)){
                javax.crypto.KeyGenerator g=javax.crypto.KeyGenerator.getInstance("AES","AndroidKeyStore");
                g.init(new android.security.keystore.KeyGenParameterSpec.Builder(PAIRING_KEY,
                    android.security.keystore.KeyProperties.PURPOSE_ENCRYPT|android.security.keystore.KeyProperties.PURPOSE_DECRYPT)
                    .setBlockModes(android.security.keystore.KeyProperties.BLOCK_MODE_GCM)
                    .setEncryptionPaddings(android.security.keystore.KeyProperties.ENCRYPTION_PADDING_NONE).setKeySize(256).build());
                g.generateKey();
            }
            javax.crypto.Cipher c=javax.crypto.Cipher.getInstance("AES/GCM/NoPadding");
            c.init(javax.crypto.Cipher.ENCRYPT_MODE,ks.getKey(PAIRING_KEY,null));
            byte[] iv=c.getIV(), encrypted=c.doFinal(text.getBytes(java.nio.charset.StandardCharsets.UTF_8));
            byte[] result=new byte[iv.length+encrypted.length];
            System.arraycopy(iv,0,result,0,iv.length);System.arraycopy(encrypted,0,result,iv.length,encrypted.length);
            return iv.length==12 ? android.util.Base64.encodeToString(result,android.util.Base64.NO_WRAP) : "";
        } catch(Exception e){return "";}
    }
    public static String wxUnprotectPairing(String text) {
        try {
            byte[] data=android.util.Base64.decode(text,android.util.Base64.NO_WRAP);
            if(data.length<28)return "";
            java.security.KeyStore ks=java.security.KeyStore.getInstance("AndroidKeyStore");ks.load(null);
            javax.crypto.Cipher c=javax.crypto.Cipher.getInstance("AES/GCM/NoPadding");
            c.init(javax.crypto.Cipher.DECRYPT_MODE,ks.getKey(PAIRING_KEY,null),new javax.crypto.spec.GCMParameterSpec(128,data,0,12));
            return new String(c.doFinal(data,12,data.length-12),java.nio.charset.StandardCharsets.UTF_8);
        }catch(Exception e){return "";}
    }
    private volatile String diagnosticResult = "";
    private boolean diagnosticBusy;
    private synchronized boolean startDiagnostic() {
        if (diagnosticBusy) return false;
        diagnosticBusy = true;
        diagnosticResult = "";
        return true;
    }
    private synchronized void finishDiagnostic(String result) {
        diagnosticResult = result;
        diagnosticBusy = false;
    }
    public String wxDiagnosticResult() { return diagnosticResult; }

    public boolean wxCopyDiagnostics(String text) {
        if (!startDiagnostic()) return false;
        runOnUiThread(() -> {
            try {
                ClipboardManager clipboard = (ClipboardManager)getSystemService(Context.CLIPBOARD_SERVICE);
                if (clipboard == null) throw new IllegalStateException("Clipboard unavailable");
                clipboard.setPrimaryClip(ClipData.newPlainText("Wx Remote Desktop diagnostics", text));
                finishDiagnostic("Diagnostics copied to clipboard");
            } catch (Exception e) {
                finishDiagnostic("Copy failed: " + e.getClass().getSimpleName());
            }
        });
        return true;
    }

    // Scope the export strictly to timestamped diagnostic logs, not settings or tokens.
    // All retained runs, including logs from the previous installed version, are included.
    public boolean wxExportDiagnostics(String directory) {
        if (!startDiagnostic()) return false;
        new Thread(() -> {
            Uri destination = null;
            ContentResolver resolver = getContentResolver();
            try {
                File[] logs = new File(directory).listFiles(f -> f.isFile()
                    && f.getName().matches("WxRemoteDesktop_[0-9]{8}_[0-9]{6}_[0-9]{3}(_watchdog)?\\.log"));
                if (logs == null || logs.length == 0) throw new java.io.IOException("No logs found");
                java.util.Arrays.sort(logs, java.util.Comparator.comparing(File::getName));
                String stamp = new java.text.SimpleDateFormat("yyyyMMdd_HHmmss_SSS", java.util.Locale.ROOT)
                    .format(new java.util.Date());
                String name = "WxRemoteDesktop_Diagnostics_" + stamp + ".zip";
                ContentValues values = new ContentValues();
                values.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
                values.put(MediaStore.MediaColumns.MIME_TYPE, "application/zip");
                values.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/");
                values.put(MediaStore.MediaColumns.IS_PENDING, 1);
                destination = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
                if (destination == null) throw new java.io.IOException("Cannot create download");
                try (OutputStream output = resolver.openOutputStream(destination, "w")) {
                    if (output == null) throw new java.io.IOException("Cannot open download");
                    try (ZipOutputStream zip = new ZipOutputStream(output)) {
                        byte[] buffer = new byte[32768];
                        for (File file : logs) {
                            long remaining = file.length(); // snapshot even while the live log grows
                            zip.putNextEntry(new ZipEntry(file.getName()));
                            try (FileInputStream input = new FileInputStream(file)) {
                                while (remaining > 0) {
                                    int n = input.read(buffer, 0, (int)Math.min(buffer.length, remaining));
                                    if (n < 0) throw new java.io.EOFException("Log changed during export");
                                    zip.write(buffer, 0, n);
                                    remaining -= n;
                                }
                            }
                            zip.closeEntry();
                        }
                    }
                }
                ContentValues published = new ContentValues();
                published.put(MediaStore.MediaColumns.IS_PENDING, 0);
                if (resolver.update(destination, published, null, null) != 1)
                    throw new java.io.IOException("Cannot publish download");
                finishDiagnostic("Saved Downloads/" + name + " (" + logs.length + " logs)");
            } catch (Exception e) {
                if (destination != null) {
                    try { resolver.delete(destination, null, null); } catch (Exception ignored) {}
                }
                finishDiagnostic("Export failed: " + e.getClass().getSimpleName() + " — " + e.getMessage());
            }
        }, "WxDiagnosticExport").start();
        return true;
    }

    // Native EGL renders directly into this Android TextureView, not Qt's GL FBO.
    // The view never consumes input: the Qt canvas underneath remains the owner.
    private android.view.TextureView wxVideoView;
    private volatile android.view.Surface wxVideoOutput;
    private volatile int wxVideoOutputGeneration;
    private int wxVideoGeneration;

    public void wxVideoLayout(int generation, int x, int y, int w, int h) {
        runOnUiThread(() -> {
            if (generation < wxVideoGeneration || w <= 0 || h <= 0) return;
            android.widget.FrameLayout root = findViewById(android.R.id.content);
            if (root == null) return;
            int[] origin = new int[2]; root.getLocationOnScreen(origin);
            android.widget.FrameLayout.LayoutParams lp =
                new android.widget.FrameLayout.LayoutParams(w,h,android.view.Gravity.TOP|android.view.Gravity.LEFT);
            lp.leftMargin=x-origin[0]; lp.topMargin=y-origin[1];
            if (wxVideoView == null || generation != wxVideoGeneration) {
                wxRemoveVideoView();
                wxVideoGeneration=generation;
                android.view.TextureView v = new android.view.TextureView(this) {
                    @Override public boolean dispatchTouchEvent(android.view.MotionEvent e) { return false; }
                    @Override public boolean dispatchGenericMotionEvent(android.view.MotionEvent e) { return false; }
                    @Override public boolean dispatchHoverEvent(android.view.MotionEvent e) { return false; }
                };
                v.setOpaque(true); v.setFocusable(false); v.setClickable(false);
                v.setImportantForAccessibility(android.view.View.IMPORTANT_FOR_ACCESSIBILITY_NO);
                v.setSurfaceTextureListener(new android.view.TextureView.SurfaceTextureListener() {
                    @Override public void onSurfaceTextureAvailable(android.graphics.SurfaceTexture t,int sw,int sh) {
                        if (wxVideoView!=v||wxVideoGeneration!=generation) return;
                        wxVideoOutput=new android.view.Surface(t);
                        wxVideoOutputGeneration=generation;
                    }
                    @Override public void onSurfaceTextureSizeChanged(android.graphics.SurfaceTexture t,int sw,int sh) {}
                    @Override public boolean onSurfaceTextureDestroyed(android.graphics.SurfaceTexture t) {
                        if (wxVideoView==v) {
                            android.view.Surface out=wxVideoOutput;
                            wxVideoOutput=null;wxVideoOutputGeneration=0;
                            if(out!=null)out.release();
                        }
                        return true;
                    }
                    @Override public void onSurfaceTextureUpdated(android.graphics.SurfaceTexture t) {}
                });
                wxVideoView=v;
                root.addView(v,lp);
                if(v.isAvailable()&&wxVideoOutput==null) {
                    wxVideoOutput=new android.view.Surface(v.getSurfaceTexture());
                    wxVideoOutputGeneration=generation;
                }
            } else wxVideoView.setLayoutParams(lp);
        });
    }
    public android.view.Surface wxVideoSurface(int generation) {
        android.view.Surface value=wxVideoOutput;
        return wxVideoOutputGeneration==generation&&value!=null&&value.isValid()?value:null;
    }
    public void wxVideoClose(int generation) {
        runOnUiThread(() -> {
            if (wxVideoGeneration!=generation) return;
            wxRemoveVideoView();
        });
    }
    private void wxRemoveVideoView() {
        android.view.TextureView v=wxVideoView;
        if(v!=null){
            wxVideoView=null;
            android.view.Surface out=wxVideoOutput;
            wxVideoOutput=null;wxVideoOutputGeneration=0;
            if(out!=null)out.release();
            if(v.getParent() instanceof android.view.ViewGroup)
                ((android.view.ViewGroup)v.getParent()).removeView(v);
        }
    }

    private boolean stableKeyboardLayout;
    private int previousSoftInputMode;
    private volatile int keyboardInset;

    public boolean wxSetStableKeyboardLayout(boolean enabled) {
        if (Build.VERSION.SDK_INT < 30)
            return false;
        runOnUiThread(() -> {
            if (stableKeyboardLayout == enabled)
                return;
            stableKeyboardLayout = enabled;
            if (enabled) {
                previousSoftInputMode = getWindow().getAttributes().softInputMode;
                getWindow().setSoftInputMode(stableSoftInputMode(previousSoftInputMode));
            } else {
                getWindow().setSoftInputMode(previousSoftInputMode);
                keyboardInset = 0;
            }
        });
        return true;
    }

    private static int stableSoftInputMode(int mode) {
        return (mode & ~WindowManager.LayoutParams.SOFT_INPUT_MASK_ADJUST)
                | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING;
    }

    @Override
    public void onWindowAttributesChanged(WindowManager.LayoutParams attributes) {
        // Qt reapplies its original soft-input mode every time it shows the keyboard.
        if (stableKeyboardLayout)
            attributes.softInputMode = stableSoftInputMode(attributes.softInputMode);
        super.onWindowAttributesChanged(attributes);
    }

    public int wxKeyboardInset() {
        if (Build.VERSION.SDK_INT >= 30) {
            runOnUiThread(() -> {
                if (!stableKeyboardLayout)
                    return;
                WindowInsets insets = getWindow().getDecorView().getRootWindowInsets();
                if (insets != null) {
                    int ime = insets.getInsets(WindowInsets.Type.ime()).bottom;
                    int system = insets.getInsets(WindowInsets.Type.systemBars()).bottom;
                    keyboardInset = Math.max(0, ime - system);
                }
            });
        }
        return keyboardInset;
    }

}
