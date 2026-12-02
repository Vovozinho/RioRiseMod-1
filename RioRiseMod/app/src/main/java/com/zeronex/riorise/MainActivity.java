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
    private static final int REQ_OVERLAY = 1001;
    private static final int REQ_NOTIF = 1002;
    private static final String KEY = "COALA_2026";
    private boolean started = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);
        TextView info = findViewById(R.id.infoText);
        info.setText("Key: " + KEY + "\nConceda a permissão de overlay quando pedir.\nDepois disso o mod inicia direto.");
        ensureConfig();
        flow();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!started && Settings.canDrawOverlays(this)) {
            started = true;
            startMod();
        }
    }

    private void flow() {
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIF);
            return;
        }
        askOverlayOrStart();
    }

    private void askOverlayOrStart() {
        if (!Settings.canDrawOverlays(this)) {
            Toast.makeText(this, "Conceda: Exibir sobre outros apps", Toast.LENGTH_LONG).show();
            Intent i = new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:" + getPackageName()));
            startActivityForResult(i, REQ_OVERLAY);
        } else if (!started) {
            started = true;
            startMod();
        }
    }

    private void startMod() {
        ensureConfig();
        Intent svc = new Intent(this, OverlayService.class);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) startForegroundService(svc);
        else startService(svc);
        Toast.makeText(this, "RioRiseMod ativo | " + KEY, Toast.LENGTH_SHORT).show();
        launchGame();
        // keep activity minimal; user can close
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQ_NOTIF) {
            askOverlayOrStart();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_OVERLAY) {
            if (Settings.canDrawOverlays(this) && !started) {
                started = true;
                startMod();
            } else if (!Settings.canDrawOverlays(this)) {
                Toast.makeText(this, "Overlay obrigatório para o mod funcionar", Toast.LENGTH_LONG).show();
                askOverlayOrStart();
            }
        }
    }

    private void ensureConfig() {
        try {
            File dir = new File("/sdcard/RioRiseMod");
            if (!dir.exists()) dir.mkdirs();
            File cfg = new File(dir, "config.json");
            // always refresh key/defaults to keep it direct
            copyAsset("config.json", cfg);
        } catch (Throwable t) {
            try {
                File cfg = new File(getExternalFilesDir(null), "config.json");
                copyAsset("config.json", cfg);
            } catch (Throwable ignored) {}
        }
    }

    private void copyAsset(String name, File out) throws Exception {
        try (InputStream in = getAssets().open(name); OutputStream os = new FileOutputStream(out, false)) {
            byte[] buf = new byte[8192];
            int r;
            while ((r = in.read(buf)) != -1) os.write(buf, 0, r);
        }
    }

    private void launchGame() {
        String pkg = "com.rio.rise";
        Intent launch = getPackageManager().getLaunchIntentForPackage(pkg);
        if (launch != null) {
            launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(launch);
        } else {
            Toast.makeText(this, "Rio Rise não encontrado, menu ativo mesmo assim", Toast.LENGTH_SHORT).show();
        }
    }
}
