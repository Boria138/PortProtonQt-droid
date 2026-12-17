package com.droiddeck.launcher;

import android.app.NativeActivity;
import android.graphics.*;
import android.os.Bundle;
import android.view.Surface;

public final class QuestXrActivity extends NativeActivity {
    private native Surface nativeLayerSurface(int id);
    private Surface panel;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private int x = 960, y = 540, hits, drops, ballX = 440, ballY = 730;
    private boolean down, drag, dirty;
    private long lastDraw;

    @Override public void onCreate(Bundle state) {
        getIntent().putExtra("ppqt_screen", true);
        System.loadLibrary("droiddeckxr");
        super.onCreate(state);
    }

    public void onXrActive(boolean active) {
        panel = active ? nativeLayerSurface(0) : null;
        down = drag = false;
        dirty = true;
    }

    public int onXrStatus() { return -1; }
    public void onQuestPointer(int action, int px, int py) {
        x = px; y = py;
        if (action == 0) {
            down = true;
            drag = Math.hypot(x-ballX,y-ballY) < 92;
            if (Math.hypot(x-(hits%2 == 0 ? 440 : 1480),y-380) < 100) ++hits;
        }
        if (drag) { ballX = x; ballY = y; }
        if (action == 2) {
            if (drag && Math.hypot(x-1480,y-730) < 124) ++drops;
            down = drag = false;
            ballX = 440; ballY = 730;
        }
        dirty = true;
    }

    private void label(Canvas c, String text, int cx, int cy, int size, int color) {
        p.setTextAlign(Paint.Align.CENTER);
        p.setColor(color); p.setTextSize(size);
        c.drawText(text,cx,cy,p);
    }

    public void onXrFrame(long time) {
        if (panel == null || !panel.isValid() || !dirty || time-lastDraw < 16000000) return;
        lastDraw = time;
        Canvas c = panel.lockHardwareCanvas();
        try {
            c.scale(c.getWidth()/1920f,c.getHeight()/1080f);
            c.drawColor(0xff101928);
            label(c,"PortProtonQt   /   Проверка управления",960,104,52,Color.WHITE);
            label(c,"Наведите руку и соедините большой и указательный пальцы или нажмите курок Touch",960,175,32,0xffb4cbe0);
            p.setColor(0xff1a2a41);
            c.drawRoundRect(160,230,1760,530,48,48,p);
            c.drawRoundRect(160,570,1760,890,48,48,p);
            p.setColor(0xff63ebc6);
            c.drawCircle(hits%2 == 0 ? 440 : 1480,380,100,p);
            label(c,"Нажмите на зелёный круг",960,365,40,Color.WHITE);
            label(c,"Попаданий   "+hits,960,433,34,0xff63ebc6);
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(7);
            p.setColor(0xffffbd72); c.drawCircle(1480,730,124,p);
            p.setStyle(Paint.Style.FILL);
            label(c,"Перетащите шар в кольцо",960,715,40,Color.WHITE);
            label(c,"Переносов   "+drops,960,783,34,0xffffbd72);
            p.setColor(0xffffbd72); c.drawCircle(ballX,ballY,92,p);
            label(c,"Выход  ·  Зажмите Menu или соедините большой и средний пальцы левой руки на 1,2 с",960,989,31,0xffb4cbe0);
            p.setColor(0xff071422); c.drawCircle(x,y,down ? 26 : 17,p);
            p.setColor(Color.WHITE); c.drawCircle(x,y,down ? 20 : 12,p);
            dirty = false;
        } finally { panel.unlockCanvasAndPost(c); }
    }
}
