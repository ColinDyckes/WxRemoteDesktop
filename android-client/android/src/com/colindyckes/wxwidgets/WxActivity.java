package com.colindyckes.wxwidgets;

import android.os.Build;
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
