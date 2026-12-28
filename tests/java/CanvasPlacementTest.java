package com.colindyckes.wxwidgets;
import java.util.Arrays;

public final class CanvasPlacementTest {
    private static void eq(int[] actual,int... expected){
        if(!Arrays.equals(actual,expected))throw new AssertionError(Arrays.toString(actual)+" != "+Arrays.toString(expected));
    }
    public static void main(String[] args) {
        // Window/content root starts below an OS bar: do not subtract that inset twice.
        eq(CanvasPlacement.margins(12,50,0,24,0,24,0,0),12,50);
        // Native Qt window is inset within the Android root (split-screen or letterboxed).
        eq(CanvasPlacement.margins(10,70,100,64,80,40,0,0),30,94);
        // FrameLayout margins are relative to its padded content origin.
        eq(CanvasPlacement.margins(12,50,4,36,0,24,4,12),12,50);
        // Window may extend outside root; clipping belongs to the compositor, not input coordinates.
        eq(CanvasPlacement.margins(0,50,-20,5,0,24,0,0),-20,31);
        if(!CanvasPlacement.matches(2561,1600,2560,1602)||CanvasPlacement.matches(2560,1530,2560,1600))
            throw new AssertionError("size match");
        if(CanvasPlacement.qtViewRank("org.qtproject.qt.android.QtWindow")<=CanvasPlacement.qtViewRank("org.qtproject.qt.android.QtLayout")
            ||CanvasPlacement.qtViewRank("android.widget.FrameLayout")!=0)
            throw new AssertionError("anchor preference");
        System.out.println("Canvas placement: root inset, Qt anchor, padding, clipping and anchor selection passed");
    }
}
