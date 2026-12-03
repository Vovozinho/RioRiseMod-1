package com.zeronex.riorise;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

public class MainActivity extends Activity {
    private static final int REQ_OVERLAY = 101;
    private static final int REQ_STORAGE = 102;
    private static final int REQ_NOTIF = 103;
    private static final String GAME_PKG = "com.rio.rise";
    private TextView status;
    private boolean nativeOk = false;

    @Override protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);
        status = findViewById(R.id.statusText);
        status.setText("Inicializando...");

        ensureConfig();
        nativeOk = NativeBridge.init(GAME_PKG, new File(getFilesDir(), "config.json").getAbsolutePath());
        NativeBridge.start();

        findViewById(R.id.btnActivate).setOnClickListener(v -> activate());
        TextView badge = findViewById(R.id.statusBadge);
        badge.setText(nativeOk ? "NATIVO OK" : "NATIVO FALHOU");
    }

    private void activate() {
        status.setText("Ativando overlay...");
        if (Build.VERSION.SDK_INT >= 33) {
            if (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
                requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIF);
                return;
            }
        }
        requestStorageThenOverlay();
    }

    private void requestStorageThenOverlay() {
        if (Build.VERSION.SDK_INT < 23 || Build.VERSION.SDK_INT >= 30) { requestOverlayThenStart(); return; }
        if (checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED) {
            copyConfigToSdcard();
            requestOverlayThenStart();
        } else {
            requestPermissions(new String[]{Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE}, REQ_STORAGE);
        }
    }

    private void requestOverlayThenStart() {
        if (Build.VERSION.SDK_INT >= 23 && !Settings.canDrawOverlays(this)) {
            Toast.makeText(this, "Ative 'Sobrepor a outros apps' e volte", Toast.LENGTH_LONG).show();
            startActivityForResult(new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:" + getPackageName())), REQ_OVERLAY);
            return;
        }
        startOverlayFlow();
    }

    @Override public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        if (requestCode == REQ_NOTIF) { requestStorageThenOverlay(); return; }
        if (requestCode == REQ_STORAGE) { copyConfigToSdcard(); requestOverlayThenStart(); }
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_OVERLAY) {
            if (Build.VERSION.SDK_INT < 23 || Settings.canDrawOverlays(this)) startOverlayFlow();
            else Toast.makeText(this, "Permissão de overlay negada", Toast.LENGTH_SHORT).show();
        }
    }

    private void startOverlayFlow() {
        Intent svc = new Intent(this, OverlayService.class);
        if (Build.VERSION.SDK_INT >= 26) startForegroundService(svc); else startService(svc);
        status.setText("Overlay ativo. FAB verde/rosa arrastável. X fecha, robô reabre. Abra o Rio Rise.");
        launchGame();
    }

    private void ensureConfig() {
        File dst = new File(getFilesDir(), "config.json");
        if (dst.exists()) return;
        copyAsset("config.json", dst);
    }

    private void copyConfigToSdcard() {
        try {
            File ext = new File("/sdcard/Android/data/com.zeronex.riorise/files/config.json");
            File parent = ext.getParentFile();
            if (parent != null && !parent.exists()) parent.mkdirs();
            copyFile(new File(getFilesDir(), "config.json"), ext);
        } catch (Throwable ignored) {}
    }

    private void copyAsset(String name, File dst) {
        try (InputStream in = getAssets().open(name); OutputStream out = new FileOutputStream(dst)) { copy(in, out); } catch (Throwable ignored) {}
    }
    private void copyFile(File src, File dst) {
        try (InputStream in = new java.io.FileInputStream(src); OutputStream out = new FileOutputStream(dst)) { copy(in, out); } catch (Throwable ignored) {}
    }
    private void copy(InputStream in, OutputStream out) throws Exception {
        byte[] buf = new byte[8192]; int n; while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
    }

    private void launchGame() {
        Intent launch = getPackageManager().getLaunchIntentForPackage(GAME_PKG);
        if (launch != null) { launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK); startActivity(launch); }
        else Toast.makeText(this, "Rio Rise não encontrado, overlay ativo mesmo assim", Toast.LENGTH_SHORT).show();
    }
}
