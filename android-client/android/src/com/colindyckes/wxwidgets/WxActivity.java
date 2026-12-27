package com.colindyckes.wxwidgets;

import android.os.Build;
import android.view.WindowInsets;
import android.view.WindowManager;

import org.qtproject.qt.android.bindings.QtActivity;

public class WxActivity extends QtActivity {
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
