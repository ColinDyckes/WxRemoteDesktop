package com.colindyckes.wxwidgets;

// All values are physical pixels. The canvas is local to the Qt window;
// FrameLayout margins are local to the Android parent's padded content.
final class CanvasPlacement {
    private CanvasPlacement() {}
    static int[] margins(int canvasX, int canvasY, int anchorScreenX, int anchorScreenY,
                         int parentScreenX, int parentScreenY, int paddingLeft, int paddingTop) {
        return new int[] {canvasX + anchorScreenX - parentScreenX - paddingLeft,
                          canvasY + anchorScreenY - parentScreenY - paddingTop};
    }
    static boolean matches(int width, int height, int expectedWidth, int expectedHeight) {
        return width > 0 && height > 0 && Math.abs(width - expectedWidth) <= 3
            && Math.abs(height - expectedHeight) <= 3;
    }
    static int qtViewRank(String className) {
        if (!className.startsWith("org.qtproject.qt.")) return 0;
        if (className.endsWith(".QtWindow")) return 3;
        if (className.endsWith(".QtSurface")) return 2;
        if (className.endsWith(".QtLayout")) return 1;
        return 0;
    }
}
