package com.zeronex.riorise;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.view.Gravity;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;

import androidx.core.app.NotificationCompat;

public class OverlayService extends Service {
    private WindowManager wm;
    private View panelView;
    private ImageView fabView;
    private WindowManager.LayoutParams panelLp;
    private WindowManager.LayoutParams fabLp;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private boolean engineReady = false;
    private long moneyTarget = 999_999_999L;

    private final Runnable statusPoll = new Runnable() {
        @Override public void run() {
            if (panelView != null) {
                TextView st = panelView.findViewById(R.id.statusText);
                if (st != null) {
                    String s = engineReady ? NativeBridge.getStatus() : "engine: aguardando...";
                    st.setText(s);
                }
            }
            handler.postDelayed(this, 1000);
        }
    };

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        startAsForeground();
        ensureConfig();
        if (!engineReady) {
            engineReady = NativeBridge.init("com.rio.rise", getFilesDir().getAbsolutePath() + "/config.json");
            if (engineReady) NativeBridge.start();
        }
        if (wm == null) setupOverlay();
        applyDefaults();
        return START_STICKY;
    }

    private void startAsForeground() {
        String ch = "riorise_overlay";
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            NotificationChannel c = new NotificationChannel(ch, "RioRiseMod", NotificationManager.IMPORTANCE_LOW);
            c.setDescription("Overlay ativo");
            NotificationManager nm = getSystemService(NotificationManager.class);
            if (nm != null) nm.createNotificationChannel(c);
        }
        Notification n = new NotificationCompat.Builder(this, ch)
                .setSmallIcon(R.mipmap.ic_launcher)
                .setContentTitle("RioRiseMod ativo")
                .setContentText("Toque na bolinha para abrir o menu")
                .setOngoing(true)
                .build();
        startForeground(1337, n);
    }

    private void setupOverlay() {
        wm = (WindowManager) getSystemService(WINDOW_SERVICE);
        LayoutInflater inf = LayoutInflater.from(this);

        panelView = inf.inflate(R.layout.overlay_panel, null);
        int panelType = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                ? WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
                : WindowManager.LayoutParams.TYPE_PHONE;
        panelLp = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.WRAP_CONTENT,
                panelType,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT);
        panelLp.gravity = Gravity.TOP | Gravity.START;
        panelLp.x = 40; panelLp.y = 120;

        fabView = new ImageView(this);
        fabView.setImageResource(R.drawable.ic_fab_robot);
        fabView.setBackgroundResource(R.drawable.fab_bg);
        int pad = dp(10);
        fabView.setPadding(pad, pad, pad, pad);
        fabView.setScaleType(ImageView.ScaleType.FIT_CENTER);
        fabView.setVisibility(View.GONE);
        fabLp = new WindowManager.LayoutParams(dp(64), dp(64), panelType,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT);
        fabLp.gravity = Gravity.TOP | Gravity.START;
        fabLp.x = dp(16); fabLp.y = dp(300);

        wm.addView(panelView, panelLp);
        wm.addView(fabView, fabLp);

        bindUi();
        handler.post(statusPoll);
    }

    private void bindUi() {
        View header = panelView.findViewById(R.id.panelHeader);
        View btnClose = panelView.findViewById(R.id.btnClose);
        makeDraggable(panelView, panelLp, header);
        makeDraggable(fabView, fabLp, fabView);

        btnClose.setOnClickListener(v -> hidePanel());
        fabView.setOnClickListener(v -> { if (!fabView.isActivated()) showPanel(); });
        // isActivated used as "was dragged" flag
        fabView.setActivated(false);

        bindSwitch(R.id.swAim, "aim");
        bindSwitch(R.id.swEsp, "esp");
        bindSwitch(R.id.swFly, "fly");
        bindSwitch(R.id.swSpeed, "speed");
        bindSwitch(R.id.swNoclip, "noclip");
        bindSwitch(R.id.swGod, "god");
        bindSwitch(R.id.swMoney, "money");

        SeekBar seek = panelView.findViewById(R.id.seekMoney);
        TextView moneyVal = panelView.findViewById(R.id.moneyValue);
        if (seek != null) {
            seek.setMax(999);
            seek.setProgress(999);
            if (moneyVal != null) moneyVal.setText(formatMoney(moneyTarget));
            seek.setOnSeekBarChangeListener(new SimpleSeek() {
                @Override public void onProgressChanged(SeekBar sb, int progress, boolean fromUser) {
                    moneyTarget = 1_000_000L + (long) progress * 1_000_000L;
                    if (moneyVal != null) moneyVal.setText(formatMoney(moneyTarget));
                    if (engineReady) NativeBridge.setMoneyValue(moneyTarget);
                }
            });
        }
    }

    private void bindSwitch(int id, String key) {
        Switch sw = panelView.findViewById(id);
        if (sw == null) return;
        tintSwitch(sw, false);
        sw.setOnCheckedChangeListener((b, checked) -> {
            tintSwitch(sw, checked);
            if (engineReady) {
                NativeBridge.setFeature(key, checked);
                if ("money".equals(key) && checked) {
                    NativeBridge.setMoneyValue(moneyTarget);
                }
            }
        });
    }

    private void tintSwitch(Switch sw, boolean on) {
        int thumb = on ? Color.parseColor("#34F5A6") : Color.parseColor("#CCB6DA");
        int track = on ? Color.parseColor("#5534F5A6") : Color.parseColor("#55FFFFFF");
        sw.setThumbTintList(ColorStateList.valueOf(thumb));
        sw.setTrackTintList(ColorStateList.valueOf(track));
    }

    private void hidePanel() {
        panelView.animate().alpha(0f).scaleX(0.85f).scaleY(0.85f).setDuration(180)
                .setListener(new AnimatorListenerAdapter() {
                    @Override public void onAnimationEnd(Animator animation) {
                        panelView.setVisibility(View.GONE);
                        panelView.setAlpha(1f); panelView.setScaleX(1f); panelView.setScaleY(1f);
                        showFab();
                    }
                }).start();
    }

    private void showFab() {
        fabView.setVisibility(View.VISIBLE);
        fabView.setAlpha(0f); fabView.setScaleX(0.6f); fabView.setScaleY(0.6f);
        fabView.animate().alpha(1f).scaleX(1f).scaleY(1f).setDuration(180).setListener(null).start();
    }

    private void showPanel() {
        fabView.animate().alpha(0f).scaleX(0.6f).scaleY(0.6f).setDuration(150)
                .setListener(new AnimatorListenerAdapter() {
                    @Override public void onAnimationEnd(Animator animation) {
                        fabView.setVisibility(View.GONE);
                        fabView.setAlpha(1f); fabView.setScaleX(1f); fabView.setScaleY(1f);
                        panelView.setAlpha(0f); panelView.setScaleX(0.85f); panelView.setScaleY(0.85f);
                        panelView.setVisibility(View.VISIBLE);
                        panelView.animate().alpha(1f).scaleX(1f).scaleY(1f).setDuration(180).setListener(null).start();
                    }
                }).start();
    }

    private void makeDraggable(View view, WindowManager.LayoutParams lp, View handle) {
        handle.setOnTouchListener(new View.OnTouchListener() {
            float dx, dy; int sx, sy; boolean moved;
            @Override public boolean onTouch(View v, MotionEvent e) {
                switch (e.getAction()) {
                    case MotionEvent.ACTION_DOWN:
                        dx = e.getRawX(); dy = e.getRawY(); sx = lp.x; sy = lp.y; moved = false;
                        if (view == fabView) fabView.setActivated(false);
                        return true;
                    case MotionEvent.ACTION_MOVE:
                        int nx = sx + (int)(e.getRawX() - dx);
                        int ny = sy + (int)(e.getRawY() - dy);
                        if (Math.abs(nx - sx) > 8 || Math.abs(ny - sy) > 8) moved = true;
                        lp.x = nx; lp.y = ny;
                        if (wm != null) wm.updateViewLayout(view, lp);
                        return true;
                    case MotionEvent.ACTION_UP:
                        if (view == fabView && moved) { fabView.setActivated(true); return true; }
                        if (view == fabView && !moved) { fabView.setActivated(false); v.performClick(); return true; }
                        return moved;
                }
                return false;
            }
        });
    }

    private void applyDefaults() {
        setSwitch(R.id.swAim, false);
        setSwitch(R.id.swEsp, false);
        setSwitch(R.id.swFly, false);
        setSwitch(R.id.swSpeed, false);
        setSwitch(R.id.swNoclip, false);
        setSwitch(R.id.swGod, false);
        setSwitch(R.id.swMoney, false);
        SeekBar seek = panelView.findViewById(R.id.seekMoney);
        TextView moneyVal = panelView.findViewById(R.id.moneyValue);
        moneyTarget = 999_999_999L;
        if (seek != null) seek.setProgress(999);
        if (moneyVal != null) moneyVal.setText(formatMoney(moneyTarget));
        if (engineReady) {
            for (String k : new String[]{"aim","esp","fly","speed","noclip","god","money"}) NativeBridge.setFeature(k, false);
        }
    }

    private void setSwitch(int id, boolean on) {
        Switch sw = panelView.findViewById(id);
        if (sw != null) { sw.setChecked(on); tintSwitch(sw, on); }
    }

    private void ensureConfig() {
        try {
            java.io.File dst = new java.io.File(getFilesDir(), "config.json");
            if (!dst.exists()) copyAsset("config.json", dst);
        } catch (Exception ignored) {}
    }
    private void copyAsset(String name, java.io.File dst) throws Exception {
        try (java.io.InputStream in = getAssets().open(name);
             java.io.FileOutputStream out = new java.io.FileOutputStream(dst)) {
            byte[] buf = new byte[8192]; int r;
            while ((r = in.read(buf)) != -1) out.write(buf, 0, r);
        }
    }

    private String formatMoney(long v) {
        return String.format("R$ %,d", v).replace(',', '.');
    }
    private int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }

    @Override public void onDestroy() {
        handler.removeCallbacks(statusPoll);
        if (engineReady) { NativeBridge.stop(); }
        if (wm != null) {
            try { if (panelView != null) wm.removeView(panelView); } catch (Exception ignored) {}
            try { if (fabView != null) wm.removeView(fabView); } catch (Exception ignored) {}
        }
        super.onDestroy();
    }

    private abstract static class SimpleSeek implements SeekBar.OnSeekBarChangeListener {
        @Override public void onStartTrackingTouch(SeekBar seekBar) {}
        @Override public void onStopTrackingTouch(SeekBar seekBar) {}
    }
}
