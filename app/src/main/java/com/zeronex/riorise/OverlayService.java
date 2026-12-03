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
import android.widget.CompoundButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

public class OverlayService extends Service {
    private static final String CH = "riorise_overlay";
    private WindowManager wm;
    private View root;
    private LinearLayout panel;
    private ImageView fab;
    private TextView status;
    private TextView moneyVal;
    private SeekBar moneySeek;
    private WindowManager.LayoutParams lp;
    private final Handler h = new Handler(Looper.getMainLooper());
    private long moneyValue = 999999999L;
    private boolean panelOpen = true;

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public void onCreate() {
        super.onCreate();
        startAsForeground();
        ensureConfig();
        NativeBridge.startEngine(getApplicationContext());
        wm = (WindowManager) getSystemService(WINDOW_SERVICE);
        root = LayoutInflater.from(this).inflate(R.layout.overlay_panel, null);
        panel = root.findViewById(R.id.panelRoot);
        fab = root.findViewById(R.id.fab);
        status = root.findViewById(R.id.tv_status);
        moneyVal = root.findViewById(R.id.tv_money_val);
        moneySeek = root.findViewById(R.id.seek_money);

        int type = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                ? WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
                : WindowManager.LayoutParams.TYPE_PHONE;
        lp = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.WRAP_CONTENT,
                type,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.TOP | Gravity.START;
        lp.x = 24; lp.y = 120;
        wm.addView(root, lp);

        bindUi();
        applyDefaults();
        NativeBridge.setMoneyValue(moneyValue);
        status.setText("status: pronto • tudo desativado");
    }

    private void startAsForeground() {
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            NotificationChannel c = new NotificationChannel(CH, "RioRiseMod", NotificationManager.IMPORTANCE_LOW);
            c.setDescription("Overlay do mod");
            nm.createNotificationChannel(c);
        }
        Notification.Builder b = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                ? new Notification.Builder(this, CH)
                : new Notification.Builder(this);
        Notification n = b.setContentTitle("RioRiseMod ativo")
                .setContentText("Overlay rodando • X fecha no FAB")
                .setSmallIcon(android.R.drawable.ic_menu_manage)
                .build();
        startForeground(77, n);
    }

    private void bindUi() {
        bindSwitch(R.id.sw_aim_assist, "aim_assist");
        bindSwitch(R.id.sw_aim_fov, "aim_fov");
        bindSwitch(R.id.sw_silent_aim, "silent_aim");
        bindSwitch(R.id.sw_no_recoil, "no_recoil");
        bindSwitch(R.id.sw_rapid_fire, "rapid_fire");
        bindSwitch(R.id.sw_magic_bullet, "magic_bullet");
        bindSwitch(R.id.sw_esp_box, "esp_box");
        bindSwitch(R.id.sw_esp_line, "esp_line");
        bindSwitch(R.id.sw_esp_health, "esp_health");
        bindSwitch(R.id.sw_esp_name, "esp_name");
        bindSwitch(R.id.sw_esp_distance, "esp_distance");
        bindSwitch(R.id.sw_chams, "chams");
        bindSwitch(R.id.sw_fly, "fly");
        bindSwitch(R.id.sw_speed, "speed");
        bindSwitch(R.id.sw_noclip, "noclip");
        bindSwitch(R.id.sw_god, "god");
        bindSwitch(R.id.sw_infinite_ammo, "infinite_ammo");
        bindSwitch(R.id.sw_car_fly, "car_fly");
        bindSwitch(R.id.sw_money, "money");

        moneySeek.setMax(999);
        moneySeek.setProgress(999);
        moneySeek.setOnSeekBarChangeListener(new SimpleSeek() {
            @Override public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                moneyValue = 1_000_000L + (long) progress * 1_000_000L;
                moneyVal.setText("R$ " + String.format("%,d", moneyValue).replace(',', '.'));
                NativeBridge.setMoneyValue(moneyValue);
            }
        });

        View close = root.findViewById(R.id.btnClose);
        close.setOnClickListener(v -> togglePanel(false));
        fab.setOnClickListener(v -> togglePanel(true));

        makeDraggable(root.findViewById(R.id.headerDrag), false);
        makeDraggable(fab, true);
    }

    private void bindSwitch(int id, String key) {
        Switch s = root.findViewById(id);
        if (s == null) return;
        tintSwitch(s, false);
        s.setChecked(false);
        s.setOnCheckedChangeListener((buttonView, isChecked) -> {
            tintSwitch(s, isChecked);
            NativeBridge.setFeature(key, isChecked);
            status.setText("status: " + key + (isChecked ? " ON" : " OFF"));
        });
    }

    private void tintSwitch(Switch s, boolean on) {
        int thumb = on ? Color.parseColor("#34F5A6") : Color.parseColor("#777777");
        int track = on ? Color.parseColor("#66FF4FD8") : Color.parseColor("#444444");
        try {
            s.setThumbTintList(ColorStateList.valueOf(thumb));
            s.setTrackTintList(ColorStateList.valueOf(track));
        } catch (Throwable ignored) {}
    }

    private void togglePanel(boolean open) {
        panelOpen = open;
        if (open) {
            fab.setVisibility(View.GONE);
            panel.setAlpha(0f);
            panel.setScaleX(0.92f);
            panel.setScaleY(0.92f);
            panel.setVisibility(View.VISIBLE);
            panel.animate().alpha(1f).scaleX(1f).scaleY(1f).setDuration(160).setListener(null).start();
        } else {
            panel.animate().alpha(0f).scaleX(0.92f).scaleY(0.92f).setDuration(140)
                .setListener(new AnimatorListenerAdapter() {
                    @Override public void onAnimationEnd(Animator animation) {
                        panel.setVisibility(View.GONE);
                        panel.setAlpha(1f); panel.setScaleX(1f); panel.setScaleY(1f);
                        fab.setAlpha(0f);
                        fab.setScaleX(0.6f); fab.setScaleY(0.6f);
                        fab.setVisibility(View.VISIBLE);
                        fab.animate().alpha(1f).scaleX(1f).scaleY(1f).setDuration(150).setListener(null).start();
                    }
                }).start();
        }
    }

    private void applyDefaults() {
        int[] ids = {R.id.sw_aim_assist,R.id.sw_aim_fov,R.id.sw_silent_aim,R.id.sw_no_recoil,R.id.sw_rapid_fire,R.id.sw_magic_bullet,
                R.id.sw_esp_box,R.id.sw_esp_line,R.id.sw_esp_health,R.id.sw_esp_name,R.id.sw_esp_distance,R.id.sw_chams,
                R.id.sw_fly,R.id.sw_speed,R.id.sw_noclip,R.id.sw_god,R.id.sw_infinite_ammo,R.id.sw_car_fly,R.id.sw_money};
        String[] keys = {"aim_assist","aim_fov","silent_aim","no_recoil","rapid_fire","magic_bullet",
                "esp_box","esp_line","esp_health","esp_name","esp_distance","chams",
                "fly","speed","noclip","god","infinite_ammo","car_fly","money"};
        for (int i = 0; i < ids.length; i++) {
            Switch s = root.findViewById(ids[i]);
            if (s != null) { s.setChecked(false); tintSwitch(s, false); }
            NativeBridge.setFeature(keys[i], false);
        }
        moneyValue = 999999999L;
        moneySeek.setProgress(999);
        moneyVal.setText("R$ 999.999.999");
        NativeBridge.setMoneyValue(moneyValue);
    }

    private void makeDraggable(View handle, boolean isFab) {
        handle.setOnTouchListener(new View.OnTouchListener() {
            float dx, dy; int sx, sy; long downAt;
            @Override public boolean onTouch(View v, MotionEvent e) {
                switch (e.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN:
                        dx = e.getRawX(); dy = e.getRawY(); sx = lp.x; sy = lp.y; downAt = System.currentTimeMillis();
                        return true;
                    case MotionEvent.ACTION_MOVE:
                        lp.x = sx + (int)(e.getRawX() - dx);
                        lp.y = sy + (int)(e.getRawY() - dy);
                        try { wm.updateViewLayout(root, lp); } catch (Throwable ignored) {}
                        return true;
                    case MotionEvent.ACTION_UP:
                        float moved = Math.abs(e.getRawX()-dx) + Math.abs(e.getRawY()-dy);
                        if (isFab && moved < 10 && (System.currentTimeMillis()-downAt) < 250) v.performClick();
                        return true;
                }
                return false;
            }
        });
    }

    private void ensureConfig() {
        try {
            File dir = new File("/sdcard/RioRiseMod");
            if (!dir.exists()) dir.mkdirs();
            File cfg = new File(dir, "config.json");
            if (!cfg.exists()) copyAsset("config.json", cfg);
            File ext = new File(getExternalFilesDir(null), "config.json");
            copyAsset("config.json", ext);
        } catch (Throwable ignored) {}
    }

    private void copyAsset(String name, File out) throws Exception {
        try (InputStream in = getAssets().open(name); OutputStream os = new FileOutputStream(out, false)) {
            byte[] buf = new byte[8192]; int r;
            while ((r = in.read(buf)) != -1) os.write(buf, 0, r);
        }
    }

    @Override public void onDestroy() {
        try { if (root != null) wm.removeView(root); } catch (Throwable ignored) {}
        try { NativeBridge.stopEngine(); } catch (Throwable ignored) {}
        super.onDestroy();
    }

    private abstract static class SimpleSeek implements SeekBar.OnSeekBarChangeListener {
        @Override public void onStartTrackingTouch(SeekBar seekBar) {}
        @Override public void onStopTrackingTouch(SeekBar seekBar) {}
    }
}
