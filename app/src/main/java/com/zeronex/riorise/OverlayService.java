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
    private final Handler handler = new Handler(Looper.getMainLooper());
    private String cfgPath;

    private final Runnable ticker = new Runnable() {
        @Override public void run() {
            try { NativeBridge.tick(); } catch (Throwable ignored) {}
            try {
                TextView st = panel.findViewById(R.id.statusText);
                if (st != null) st.setText(NativeBridge.getStatus());
            } catch (Throwable ignored) {}
            handler.postDelayed(this, 500);
        }
    };

    @Override
    public IBinder onBind(Intent intent) { return null; }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        startAsForeground();
        ensureConfig();
        try { NativeBridge.initEngine("com.rio.rise", "libil2cpp.so", cfgPath); } catch (Throwable ignored) {}

        if (panel == null) {
            wm = (WindowManager) getSystemService(WINDOW_SERVICE);
            LayoutInflater li = LayoutInflater.from(this);
            panel = li.inflate(R.layout.overlay_panel, null);

            int type = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                    ? WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
                    : WindowManager.LayoutParams.TYPE_PHONE;
            WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                    WindowManager.LayoutParams.WRAP_CONTENT,
                    WindowManager.LayoutParams.WRAP_CONTENT,
                    type,
                    WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                    PixelFormat.TRANSLUCENT);
            lp.gravity = Gravity.TOP | Gravity.START;
            lp.x = 40; lp.y = 180;
            wm.addView(panel, lp);
            bindUi(lp);
            applyDefaults();
        }
        handler.removeCallbacks(ticker);
        handler.post(ticker);
        return START_STICKY;
    }

    private void startAsForeground() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            NotificationChannel ch = new NotificationChannel("riorise_mod", "RioRiseMod", NotificationManager.IMPORTANCE_LOW);
            NotificationManager nm = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
            if (nm != null) nm.createNotificationChannel(ch);
            Notification n = new Notification.Builder(this, "riorise_mod")
                    .setContentTitle("RioRiseMod ativo")
                    .setContentText("COALA_2026 - overlay rodando")
                    .setSmallIcon(android.R.drawable.ic_menu_manage)
                    .build();
            startForeground(1337, n);
        }
    }

    private void ensureConfig() {
        File appDir = new File(getExternalFilesDir(null), "RioRiseMod");
        if (!appDir.exists()) appDir.mkdirs();
        File appCfg = new File(appDir, "config.json");
        if (!appCfg.exists()) copyAsset("config.json", appCfg);

        File sdCfg = new File(Environment.getExternalStorageDirectory(), "RioRiseMod/config.json");
        if (sdCfg.exists()) {
            cfgPath = sdCfg.getAbsolutePath();
        } else {
            // tenta copiar pro sdcard também
            try {
                File sdDir = new File(Environment.getExternalStorageDirectory(), "RioRiseMod");
                if (!sdDir.exists()) sdDir.mkdirs();
                if (!sdCfg.exists()) copyAsset("config.json", sdCfg);
                if (sdCfg.exists()) cfgPath = sdCfg.getAbsolutePath();
                else cfgPath = appCfg.getAbsolutePath();
            } catch (Throwable t) {
                cfgPath = appCfg.getAbsolutePath();
            }
        }
    }

    private void copyAsset(String name, File out) {
        try (InputStream in = getAssets().open(name);
             OutputStream os = new FileOutputStream(out)) {
            byte[] buf = new byte[8192];
            int r;
            while ((r = in.read(buf)) != -1) os.write(buf, 0, r);
        } catch (Throwable ignored) {}
    }

    private void applyDefaults() {
        setSwitch(R.id.swMoney, "money", true);
        setSwitch(R.id.swAimbot, "aimbot", true);
        setSwitch(R.id.swEsp, "esp", true);
        setSwitch(R.id.swSpeed, "speed", true);

        int fovDef = 120;
        float smoothDef = 6.0f;
        try { NativeBridge.setFloat("aim_fov", (float) fovDef); } catch (Throwable ignored) {}
        try { NativeBridge.setFloat("aim_smooth", smoothDef); } catch (Throwable ignored) {}

        SeekBar fov = panel.findViewById(R.id.seekAimFov);
        SeekBar smooth = panel.findViewById(R.id.seekAimSmooth);
        TextView fovVal = panel.findViewById(R.id.aimFovVal);
        TextView smoothVal = panel.findViewById(R.id.aimSmoothVal);
        if (fov != null) fov.setProgress(fovDef);
        if (smooth != null) smooth.setProgress((int) (smoothDef * 10));
        if (fovVal != null) fovVal.setText("Aimbot FOV: " + fovDef);
        if (smoothVal != null) smoothVal.setText(String.format("Aimbot Smooth: %.1f", smoothDef));
    }

    private void setSwitch(int id, String key, boolean val) {
        Switch s = panel.findViewById(id);
        if (s == null) return;
        s.setChecked(val);
        try { NativeBridge.setFeature(key, val); } catch (Throwable ignored) {}
    }

    private void bindUi(WindowManager.LayoutParams lp) {
        bindSwitch(R.id.swMoney, "money");
        bindSwitch(R.id.swAimbot, "aimbot");
        bindSwitch(R.id.swEsp, "esp");
        bindSwitch(R.id.swSpeed, "speed");

        SeekBar fov = panel.findViewById(R.id.seekAimFov);
        SeekBar smooth = panel.findViewById(R.id.seekAimSmooth);
        TextView fovVal = panel.findViewById(R.id.aimFovVal);
        TextView smoothVal = panel.findViewById(R.id.aimSmoothVal);
        if (fov != null) fov.setOnSeekBarChangeListener(new SimpleSeek(v -> {
            try { NativeBridge.setFloat("aim_fov", (float) v); } catch (Throwable ignored) {}
            if (fovVal != null) fovVal.setText("Aimbot FOV: " + v);
        }));
        if (smooth != null) smooth.setOnSeekBarChangeListener(new SimpleSeek(v -> {
            float sv = v / 10f;
            try { NativeBridge.setFloat("aim_smooth", sv); } catch (Throwable ignored) {}
            if (smoothVal != null) smoothVal.setText(String.format("Aimbot Smooth: %.1f", sv));
        }));

        Button reload = panel.findViewById(R.id.btnReload);
        Button close = panel.findViewById(R.id.btnClose);
        if (reload != null) reload.setOnClickListener(v -> {
            ensureConfig();
            try { NativeBridge.reloadConfig(cfgPath); } catch (Throwable ignored) {}
        });
        if (close != null) close.setOnClickListener(v -> stopSelf());

        View header = panel.findViewById(R.id.header);
        if (header != null) makeDraggable(header, lp);
    }

    private void bindSwitch(int id, String key) {
        Switch s = panel.findViewById(id);
        if (s == null) return;
        s.setOnCheckedChangeListener((b, checked) -> {
            try { NativeBridge.setFeature(key, checked); } catch (Throwable ignored) {}
        });
    }

    private void makeDraggable(View handle, WindowManager.LayoutParams lp) {
        handle.setOnTouchListener(new View.OnTouchListener() {
            int ox, oy; float sx, sy;
            @Override public boolean onTouch(View v, MotionEvent e) {
                if (e.getAction() == MotionEvent.ACTION_DOWN) {
                    ox = lp.x; oy = lp.y; sx = e.getRawX(); sy = e.getRawY(); return true;
                }
                if (e.getAction() == MotionEvent.ACTION_MOVE) {
                    lp.x = ox + (int) (e.getRawX() - sx);
                    lp.y = oy + (int) (e.getRawY() - sy);
                    try { wm.updateViewLayout(panel, lp); } catch (Throwable ignored) {}
                    return true;
                }
                return false;
            }
        });
    }

    @Override
    public void onDestroy() {
        handler.removeCallbacks(ticker);
        try { NativeBridge.shutdown(); } catch (Throwable ignored) {}
        if (panel != null) {
            try { wm.removeView(panel); } catch (Throwable ignored) {}
        }
        panel = null;
        super.onDestroy();
    }

    interface SeekCb { void on(int v); }
    static class SimpleSeek implements SeekBar.OnSeekBarChangeListener {
        private final SeekCb cb;
        SimpleSeek(SeekCb cb) { this.cb = cb; }
        @Override public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) { cb.on(progress); }
        @Override public void onStartTrackingTouch(SeekBar seekBar) {}
        @Override public void onStopTrackingTouch(SeekBar seekBar) {}
    }
}
