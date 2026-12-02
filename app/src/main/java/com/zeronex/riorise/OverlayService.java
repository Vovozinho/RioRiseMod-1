package com.zeronex.riorise;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Intent;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.Environment;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.view.Gravity;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

public class OverlayService extends Service {
    private WindowManager wm;
    private View panel;
    private final Handler h = new Handler(Looper.getMainLooper());
    private TextView status;
    private String configPath;

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        startAsForeground();
        ensureConfig();
        NativeBridge.initEngine("com.rio.rise", "libil2cpp.so", configPath);
        if (panel == null) showPanel();
        applyDefaults();
        return START_STICKY;
    }

    private void startAsForeground() {
        String ch = "riorise_overlay";
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationChannel c = new NotificationChannel(ch, "RioRiseMod", NotificationManager.IMPORTANCE_LOW);
            NotificationManager nm = getSystemService(NotificationManager.class);
            if (nm != null) nm.createNotificationChannel(c);
        }
        Notification.Builder b = Build.VERSION.SDK_INT >= 26 ? new Notification.Builder(this, ch) : new Notification.Builder(this);
        Notification n = b.setContentTitle("RioRiseMod ativo")
                .setContentText("Overlay rodando")
                .setSmallIcon(android.R.drawable.ic_menu_view)
                .build();
        startForeground(1337, n);
    }

    private void ensureConfig() {
        File dir = new File(Environment.getExternalStorageDirectory(), "RioRiseMod");
        if (!dir.exists()) dir.mkdirs();
        File cfg = new File(dir, "config.json");
        configPath = cfg.getAbsolutePath();
        if (!cfg.exists()) copyAsset("config.json", cfg);
    }

    private void copyAsset(String name, File out) {
        try (InputStream in = getAssets().open(name); OutputStream os = new FileOutputStream(out)) {
            byte[] buf = new byte[8192]; int r;
            while ((r = in.read(buf)) != -1) os.write(buf, 0, r);
        } catch (Exception ignored) {}
    }

    private void applyDefaults() {
        NativeBridge.setFeature("money", true);
        NativeBridge.setFeature("god_mode", false);
        NativeBridge.setFeature("no_recoil", false);
        NativeBridge.setInt("max_money", 999999999);
    }

    private void showPanel() {
        wm = (WindowManager) getSystemService(WINDOW_SERVICE);
        panel = LayoutInflater.from(this).inflate(R.layout.overlay_panel, null);
        status = panel.findViewById(R.id.statusText);
        bindUi();
        int type = Build.VERSION.SDK_INT >= 26 ? WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY : WindowManager.LayoutParams.TYPE_PHONE;
        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.WRAP_CONTENT,
                type,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.TOP | Gravity.START;
        lp.x = 40; lp.y = 120;
        wm.addView(panel, lp);
        startStatusLoop();
    }

    private void bindUi() {
        bindSwitch(R.id.swMoney, "money");
        bindSwitch(R.id.swAimbot, "aimbot");
        bindSwitch(R.id.swEsp, "esp");
        bindSwitch(R.id.swSpeed, "speed");
        bindSwitch(R.id.swGod, "god_mode");
        bindSwitch(R.id.swNoRecoil, "no_recoil");

        SeekBar money = panel.findViewById(R.id.seekMoney);
        money.setMax(9999);
        money.setProgress(9999);
        money.setOnSeekBarChangeListener(new SimpleSeek(p -> {
            long val = (long) p * 100000L; // 0..999,900,000
            if (val < 100000) val = 100000;
            NativeBridge.setInt("max_money", (int)Math.min(val, 2147483647L));
            NativeBridge.captureMoney(val);
        }));

        SeekBar fov = panel.findViewById(R.id.seekFov);
        fov.setProgress(120);
        fov.setOnSeekBarChangeListener(new SimpleSeek(p -> NativeBridge.setFloat("aim_fov", p)));

        SeekBar smooth = panel.findViewById(R.id.seekSmooth);
        smooth.setProgress(60);
        smooth.setOnSeekBarChangeListener(new SimpleSeek(p -> NativeBridge.setFloat("aim_smooth", p / 10f)));

        Button scan = panel.findViewById(R.id.btnScanMoney);
        scan.setOnClickListener(v -> {
            // scan for current displayed money; user should set seekMoney to approximate current value
            SeekBar mb = panel.findViewById(R.id.seekMoney);
            long approx = (long) mb.getProgress() * 100000L;
            NativeBridge.scanMoney(approx);
            if (status != null) status.setText("status: scan solicitado...");
        });

        Button reload = panel.findViewById(R.id.btnReload);
        reload.setOnClickListener(v -> NativeBridge.reloadConfig(configPath));

        Button close = panel.findViewById(R.id.btnClose);
        close.setOnClickListener(v -> stopSelf());

        makeDraggable(panel.findViewById(R.id.header));
    }

    private void bindSwitch(int id, String key) {
        Switch s = panel.findViewById(id);
        if (s == null) return;
        if ("money".equals(key)) s.setChecked(true);
        s.setOnCheckedChangeListener((btn, checked) -> NativeBridge.setFeature(key, checked));
    }

    private void startStatusLoop() {
        h.postDelayed(new Runnable() {
            @Override public void run() {
                if (status != null) {
                    try { status.setText("status: " + NativeBridge.getStatus()); } catch (Throwable ignored) {}
                }
                if (panel != null) h.postDelayed(this, 1000);
            }
        }, 1000);
    }

    private void makeDraggable(View handle) {
        handle.setOnTouchListener(new View.OnTouchListener() {
            float dx, dy; int sx, sy;
            @Override public boolean onTouch(View v, MotionEvent e) {
                WindowManager.LayoutParams lp = (WindowManager.LayoutParams) panel.getLayoutParams();
                if (e.getAction() == MotionEvent.ACTION_DOWN) { dx=e.getRawX(); dy=e.getRawY(); sx=lp.x; sy=lp.y; return true; }
                if (e.getAction() == MotionEvent.ACTION_MOVE) { lp.x = sx + (int)(e.getRawX()-dx); lp.y = sy + (int)(e.getRawY()-dy); wm.updateViewLayout(panel, lp); return true; }
                return false;
            }
        });
    }

    @Override public void onDestroy() {
        try { if (panel != null) wm.removeView(panel); } catch (Exception ignored) {}
        panel = null;
        NativeBridge.shutdown();
        super.onDestroy();
    }

    interface SeekCb { void on(int p); }
    static class SimpleSeek implements SeekBar.OnSeekBarChangeListener {
        private final SeekCb cb;
        SimpleSeek(SeekCb cb) { this.cb = cb; }
        @Override public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) { cb.on(progress); }
        @Override public void onStartTrackingTouch(SeekBar seekBar) {}
        @Override public void onStopTrackingTouch(SeekBar seekBar) {}
    }
}
