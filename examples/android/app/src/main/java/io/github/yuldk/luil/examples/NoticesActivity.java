package io.github.yuldk.luil.examples;

import android.app.Activity;
import android.os.Bundle;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

public final class NoticesActivity extends Activity {
    private String read(String asset) throws IOException {
        StringBuilder text = new StringBuilder();
        try (BufferedReader input = new BufferedReader(new InputStreamReader(
                getAssets().open(asset), StandardCharsets.UTF_8))) {
            String line;
            while ((line = input.readLine()) != null)
                text.append(line).append('\n');
        }
        return text.toString();
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        ScrollView scroll = new ScrollView(this);
        scroll.setFitsSystemWindows(true);
        TextView text = new TextView(this);
        int inset = Math.round(20 * getResources().getDisplayMetrics().density);
        text.setPadding(inset, inset, inset, inset);
        text.setTextIsSelectable(true);
        try {
            String smb = Arrays.asList(getAssets().list("")).contains("libsmb2-notice.txt")
                ? read("libsmb2-notice.txt") + "\n" + read("LICENCE-LGPL-2.1.txt")
                : "SMB is not included in this build.";
            // 뒤의 글은 빌드의 고지 생성기가 만든 것이다 (examples/android/CMakeLists.txt). SMB는 그 목록에 없어 앞에 따로 싣는다.
            text.setText("Open source libraries\n\n" + smb + "\n\n" + read("third_party_notices.txt"));
        } catch (IOException error) {
            text.setText("Could not read the library notices.");
        }
        scroll.addView(text);
        setContentView(scroll);
    }
}
