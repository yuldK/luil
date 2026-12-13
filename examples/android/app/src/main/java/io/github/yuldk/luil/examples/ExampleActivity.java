package io.github.yuldk.luil.examples;

import android.content.Intent;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.os.Bundle;
import com.google.androidgamesdk.GameActivity;
import java.util.Collections;

public final class ExampleActivity extends GameActivity {
    @Override public void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        ShortcutManager shortcuts = getSystemService(ShortcutManager.class);
        if (shortcuts != null) {
            Intent intent = new Intent(this, NoticesActivity.class).setAction(Intent.ACTION_VIEW);
            ShortcutInfo notice = new ShortcutInfo.Builder(this, "libraries")
                .setShortLabel("Open source libraries").setIntent(intent).build();
            try {
                shortcuts.addDynamicShortcuts(Collections.singletonList(notice));
            } catch (IllegalStateException | SecurityException unavailable) {
                // 잠긴 기기에서는 앱 설정으로만 연다.
            }
        }
    }
}
