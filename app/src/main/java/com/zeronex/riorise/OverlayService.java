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
import android.widget.ImageView;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

public class OverlayService extends Service {
    private WindowManager wm;
    private View root;
    private View panelRoot;
    private ImageView fabIcon;
    private TextView tvStatus, tvMoneyVal, tvFov, tvFly, tvRun;
    private final Handler h = new Handler(Looper.getMainLooper());
    private String configPath;
    private final Runnable statusLoop = new Runnable() {
        @Override public void run() {
            if (tvStatus != null) {
                try { tvStatus.setText("status: " + NativeBridge.getStatus()); }
                catch (Throwable t) { tvStatus.setText("status: nativo off"); }
            }
            if (root != null) h.postDelayed(this, 1000);
        }
    };

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        startAsForeground();
        ensureConfig();
        try { NativeBridge.initEngine("com.rio.rise", "libil2cpp.so", configPath); } catch (Throwable ignored) {}
        if (root == null) showPanel();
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
                .setSmallIcon(R.mipmap.ic_launcher)
                .build();
        startForeground(1337, n);
    }

    private void ensureConfig() {
        File dir = new File(getExternalFilesDir(null), "RioRiseMod");
        if (!dir.exists()) dir.mkdirs();
        File cfg = new File(dir, "config.json");
        configPath = cfg.getAbsolutePath();
        // always refresh asset to ship latest defaults
        copyAsset("config.json", cfg);
    }

    private void copyAsset(String name, File out) {
        try (InputStream in = getAssets().open(name); OutputStream os = new FileOutputStream(out)) {
            byte[] buf = new byte[8192]; int r;
            while ((r = in.read(buf)) != -1) os.write(buf, 0, r);
        } catch (Exception ignored) {}
    }

    private void applyDefaults() {
        // tudo desativado ao abrir
        String[] keys = {"aimbot","aim_assist","no_recoil","god_mode","teleport","float","speed","fly","noclip","high_jump","fps90","freeze","esp","money"};
        for (String k : keys) safeSetFeature(k, false);
        safeSetInt("max_money", 999999999);
        safeSetFloat("aim_fov", 120f);
        safeSetFloat("fly_speed", 1.5f);
        safeSetFloat("run_speed", 6.0f);
        // sync UI
        setSwitch(R.id.swAim, false); setSwitch(R.id.swRecoil, false); setSwitch(R.id.swGodMode, false);
        setSwitch(R.id.swTeleport, false); setSwitch(R.id.swFloat, false); setSwitch(R.id.swRun, false);
        setSwitch(R.id.swFly, false); setSwitch(R.id.swNoClip, false); setSwitch(R.id.swHighJump, false);
        setSwitch(R.id.swFPS, false); setSwitch(R.id.swFreeze, false); setSwitch(R.id.swEsp, false);
        setSwitch(R.id.swMoney, false);
    }

    private void showPanel() {
        wm = (WindowManager) getSystemService(WINDOW_SERVICE);
        root = LayoutInflater.from(this).inflate(R.layout.overlay_panel, null);
        panelRoot = root.findViewById(R.id.panelRoot);
        fabIcon = root.findViewById(R.id.fabIcon);
        tvStatus = root.findViewById(R.id.tvStatus);
        tvMoneyVal = root.findViewById(R.id.tvMoneyVal);
        tvFov = root.findViewById(R.id.tvFov);
        tvFly = root.findViewById(R.id.tvFly);
        tvRun = root.findViewById(R.id.tvRun);

        bindUi();

        int type = Build.VERSION.SDK_INT >= 26 ? WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY : WindowManager.LayoutParams.TYPE_PHONE;
        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.WRAP_CONTENT,
                type,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.TOP | Gravity.START;
        lp.x = 30; lp.y = 120;
        wm.addView(root, lp);
        h.post(statusLoop);
    }

    private void bindUi() {
        bindSwitch(R.id.swAim, "aim_assist");
        bindSwitch(R.id.swRecoil, "no_recoil");
        bindSwitch(R.id.swGodMode, "god_mode");
        bindSwitch(R.id.swTeleport, "teleport");
        bindSwitch(R.id.swFloat, "float");
        bindSwitch(R.id.swRun, "speed");
        bindSwitch(R.id.swFly, "fly");
        bindSwitch(R.id.swNoClip, "noclip");
        bindSwitch(R.id.swHighJump, "high_jump");
        bindSwitch(R.id.swFPS, "fps90");
        bindSwitch(R.id.swFreeze, "freeze");
        bindSwitch(R.id.swEsp, "esp");
        bindSwitch(R.id.swMoney, "money");

        bindSeek(R.id.sbMoney, 9999, 9999, (p, fromUser) -> {
            long val = (long) p * 100000L;
            if (val < 100000) val = 100000;
            safeSetInt("max_money", (int)Math.min(val, Integer.MAX_VALUE));
            if (tvMoneyVal != null) tvMoneyVal.setText("Valor: " + val);
            if (fromUser) safeCaptureMoney(val);
        });
        bindSeek(R.id.sbFov, 360, 120, (p, fromUser) -> { safeSetFloat("aim_fov", p); if (tvFov != null) tvFov.setText("FOV: " + p); });
        bindSeek(R.id.sbFly, 200, 15, (p, fromUser) -> { float v = p / 10f; safeSetFloat("fly_speed", v); if (tvFly != null) tvFly.setText("FlySpeed: " + v); });
        bindSeek(R.id.sbRun, 200, 60, (p, fromUser) -> { float v = p / 10f; safeSetFloat("run_speed", v); if (tvRun != null) tvRun.setText("RunSpeed: " + v); });

        Button scan = root.findViewById(R.id.btnScanMoney);
        if (scan != null) scan.setOnClickListener(v -> {
            long approx = (long) ((SeekBar)root.findViewById(R.id.sbMoney)).getProgress() * 100000L;
            safeScanMoney(approx);
            if (tvStatus != null) tvStatus.setText("status: scan solicitado...");
        });
        Button freeze = root.findViewById(R.id.btnFreezeMoney);
        if (freeze != null) freeze.setOnClickListener(v -> {
            long val = (long) ((SeekBar)root.findViewById(R.id.sbMoney)).getProgress() * 100000L;
            safeSetFeature("money", true);
            setSwitch(R.id.swMoney, true);
            safeCaptureMoney(val);
            if (tvStatus != null) tvStatus.setText("status: freeze ativo");
        });
        Button reload = root.findViewById(R.id.btnReload);
        if (reload != null) reload.setOnClickListener(v -> { safeReload(); if (tvStatus != null) tvStatus.setText("status: config recarregada"); });

        View close = root.findViewById(R.id.btnClose);
        if (close != null) close.setOnClickListener(v -> minimize());

        if (fabIcon != null) fabIcon.setOnClickListener(v -> restore());

        makeDraggable(panelRoot);
        makeDraggable(fabIcon);
    }

    private void minimize() {
        if (panelRoot != null) panelRoot.setVisibility(View.GONE);
        if (fabIcon != null) fabIcon.setVisibility(View.VISIBLE);
    }
    private void restore() {
        if (fabIcon != null) fabIcon.setVisibility(View.GONE);
        if (panelRoot != null) panelRoot.setVisibility(View.VISIBLE);
    }

    private void bindSwitch(int id, String key) {
        Switch s = root.findViewById(id);
        if (s == null) return;
        s.setChecked(false);
        s.setOnCheckedChangeListener((btn, checked) -> safeSetFeature(key, checked));
    }
    private void setSwitch(int id, boolean val) {
        Switch s = root.findViewById(id);
        if (s != null) s.setChecked(val);
    }

    interface SeekCb { void on(int p, boolean fromUser); }
    private void bindSeek(int id, int max, int progress, SeekCb cb) {
        SeekBar sb = root.findViewById(id);
        if (sb == null) return;
        sb.setMax(max);
        sb.setProgress(progress);
        cb.on(progress, false);
        sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar seekBar, int p, boolean fromUser) { cb.on(p, fromUser); }
            @Override public void onStartTrackingTouch(SeekBar seekBar) {}
            @Override public void onStopTrackingTouch(SeekBar seekBar) {}
        });
    }

    private void makeDraggable(View handle) {
        if (handle == null) return;
        handle.setOnTouchListener(new View.OnTouchListener() {
            float dx, dy; int sx, sy; long downAt;
            @Override public boolean onTouch(View v, MotionEvent e) {
                WindowManager.LayoutParams lp = (WindowManager.LayoutParams) root.getLayoutParams();
                if (e.getAction() == MotionEvent.ACTION_DOWN) { dx=e.getRawX(); dy=e.getRawY(); sx=lp.x; sy=lp.y; downAt=System.currentTimeMillis(); return false; }
                if (e.getAction() == MotionEvent.ACTION_MOVE) {
                    int nx = sx + (int)(e.getRawX()-dx); int ny = sy + (int)(e.getRawY()-dy);
                    if (Math.abs(nx-sx) > 8 || Math.abs(ny-sy) > 8) { lp.x=nx; lp.y=ny; wm.updateViewLayout(root, lp); return true; }
                }
                return false;
            }
        });
    }

    private void safeSetFeature(String k, boolean v){ try{ NativeBridge.setFeature(k,v);}catch(Throwable ignored){} }
    private void safeSetInt(String k, int v){ try{ NativeBridge.setInt(k,v);}catch(Throwable ignored){} }
    private void safeSetFloat(String k, float v){ try{ NativeBridge.setFloat(k,v);}catch(Throwable ignored){} }
    private void safeScanMoney(long v){ try{ NativeBridge.scanMoney(v);}catch(Throwable ignored){} }
    private void safeCaptureMoney(long v){ try{ NativeBridge.captureMoney(v);}catch(Throwable ignored){} }
    private void safeReload(){ try{ NativeBridge.reloadConfig(configPath);}catch(Throwable ignored){} }

    @Override public void onDestroy() {
        h.removeCallbacks(statusLoop);
        try { if (root != null && wm != null) wm.removeView(root); } catch (Exception ignored) {}
        root = null;
        try { NativeBridge.shutdown(); } catch (Throwable ignored) {}
        super.onDestroy();
    }
}
