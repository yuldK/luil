package io.github.yuldk.luil;

import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Intent;
import android.graphics.Matrix;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.system.ErrnoException;
import android.system.Os;
import android.view.MotionEvent;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityManager;
import android.view.inputmethod.CursorAnchorInfo;
import android.view.inputmethod.InputMethodManager;
import android.webkit.MimeTypeMap;

import com.google.androidgamesdk.GameActivity;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicReference;

/** GameActivity의 SurfaceView를 그대로 쓰고 플랫폼 서비스만 Android 메인 thread에서 다룬다. */
public class LuilActivity extends GameActivity {
    private static final String NEXT_PICKER = "io.github.yuldk.luil.nextPicker";
    private static final byte[] signal = ByteBuffer.allocate(8).order(ByteOrder.nativeOrder()).putLong(1).array();
    private final ArrayList<JSONObject> events = new ArrayList<>();
    private final AtomicReference<String> frame = new AtomicReference<>();
    private final AccessibilityManager.AccessibilityStateChangeListener listener = this::accessChanged;
    private ParcelFileDescriptor wake;
    private View surface;
    private LuilAccess access;
    private LuilWebViews web;
    private AccessibilityManager manager;
    private boolean closing;
    private String pendingId;
    private int pickerCode;
    private int nextPicker;

    private static View findSurface(View root) {
        if (root instanceof SurfaceView)
            return root;
        if (root instanceof ViewGroup) {
            ViewGroup group = (ViewGroup)root;
            for (int i = 0; i < group.getChildCount(); ++i) {
                View child = findSurface(group.getChildAt(i));
                if (child != null)
                    return child;
            }
        }
        return null;
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        if (state != null)
            nextPicker = state.getInt(NEXT_PICKER, 0);
        ViewGroup content = findViewById(android.R.id.content);
        surface = findSurface(content);
        if (surface == null)
            return;
        access = new LuilAccess(this, surface);
        web = new LuilWebViews(this, content, surface);
        manager = getSystemService(AccessibilityManager.class);
        manager.addAccessibilityStateChangeListener(listener);
        accessChanged(manager.isEnabled());
    }

    @Override public void onSaveInstanceState(Bundle state) {
        // 다음 번호만 넘긴다. 이전 앱이 띄운 선택기의 늦은 결과를 새 요청에 붙이지 않는다.
        state.putInt(NEXT_PICKER, nextPicker);
        super.onSaveInstanceState(state);
    }

    @Override public void onDestroy() {
        if (manager != null)
            manager.removeAccessibilityStateChangeListener(listener);
        synchronized (events) {
            closing = true;
            if (wake != null) {
                try {
                    wake.close();
                } catch (IOException ignored) {
                }
                wake = null;
            }
            // 아직 읽지 않은 선택 결과는 종료 명령을 처리하는 네이티브 루프가 받는다.
            events.removeIf(event -> !"pick".equals(event.optString("type")));
        }
        if (web != null)
            web.destroy();
        frame.set(null);
        super.onDestroy();
    }

    private void accessChanged(boolean enabled) {
        try {
            if (!enabled && access != null)
                access.publish(new JSONArray());
            send(new JSONObject().put("type", "access").put("enabled", enabled));
        } catch (JSONException impossible) {
            throw new IllegalStateException(impossible);
        }
    }

    // 아래 세 메서드는 네이티브 앱 thread에서 JNI로 호출한다.
    public final boolean luilConnect(int descriptor) {
        synchronized (events) {
            if (closing || wake != null)
                return false;
            try {
                wake = ParcelFileDescriptor.fromFd(descriptor);
                if (!events.isEmpty())
                    wakeNative();
                return true;
            } catch (IOException failed) {
                return false;
            }
        }
    }

    private void wakeNative() {
        if (wake == null)
            return;
        try {
            Os.write(wake.getFileDescriptor(), signal, 0, signal.length);
        } catch (ErrnoException | java.io.InterruptedIOException ignored) {
            // nonblocking eventfd가 가득 차 있어도 이미 looper가 깰 차례다.
        }
    }

    final void send(JSONObject event) {
        synchronized (events) {
            if (closing)
                return;
            if (events.size() >= 512 && event.optString("type").equals("web"))
                return;
            events.add(event);
            wakeNative();
        }
    }

    public final String luilPoll() {
        synchronized (events) {
            if (events.isEmpty())
                return null;
            String answer = new JSONArray(events).toString();
            events.clear();
            return answer;
        }
    }

    public final void luilPresent(String encoded, boolean isFrame) throws JSONException {
        // 선택기 요청은 프레임과 합치지 않는다. 느린 메인 thread에 쌓이는 프레임만 최신 것으로 덮는다.
        if (!isFrame) {
            JSONObject request = new JSONObject(encoded);
            runOnUiThread(() -> pick(request));
            return;
        }
        if (frame.getAndSet(encoded) == null)
            runOnUiThread(this::publish);
    }

    private void publish() {
        String encoded = frame.getAndSet(null);
        if (closing || encoded == null || surface == null)
            return;
        try {
            JSONObject data = new JSONObject(encoded);
            access.publish(data.getJSONArray("nodes"));
            web.publish(data.getJSONArray("views"));
            JSONObject cursor = data.optJSONObject("cursor");
            if (cursor != null && surface.hasFocus()) {
                int[] position = new int[2];
                surface.getLocationOnScreen(position);
                Matrix matrix = new Matrix();
                matrix.setTranslate(position[0], position[1]);
                float top = (float)cursor.getDouble("top");
                float bottom = (float)cursor.getDouble("bottom");
                CursorAnchorInfo info = new CursorAnchorInfo.Builder().setMatrix(matrix)
                    .setSelectionRange(cursor.getInt("start"), cursor.getInt("end"))
                    .setInsertionMarkerLocation((float)cursor.getDouble("x"), top, bottom, bottom,
                        CursorAnchorInfo.FLAG_HAS_VISIBLE_REGION).build();
                getSystemService(InputMethodManager.class).updateCursorAnchorInfo(surface, info);
            }
        } catch (JSONException malformed) {
            android.util.Log.e("luil", "Invalid Android frame", malformed);
        }
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (access != null && manager.isTouchExplorationEnabled() && access.hover(event))
            return true;
        return super.dispatchGenericMotionEvent(event);
    }

    private void pick(JSONObject request) {
        if (closing)
            return;
        String id = request.optString("id");
        if (pendingId != null) {
            picked(id, "failed", new JSONArray(), "Another document picker is active.");
            return;
        }
        boolean folder = request.optBoolean("folder");
        boolean save = request.optBoolean("save");
        Intent intent = new Intent(folder ? Intent.ACTION_OPEN_DOCUMENT_TREE
            : save ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT);
        if (!folder) {
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            JSONArray extensions = request.optJSONArray("extensions");
            LinkedHashSet<String> mime = new LinkedHashSet<>();
            for (int index = 0; extensions != null && index < extensions.length(); ++index) {
                String extension = extensions.optString(index).replaceFirst("^\\*?\\.", "").toLowerCase(Locale.ROOT);
                String type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension);
                if (type == null) {
                    mime.clear();
                    break;
                }
                mime.add(type);
            }
            intent.setType(mime.size() == 1 ? mime.iterator().next() : "*/*");
            if (mime.size() > 1)
                intent.putExtra(Intent.EXTRA_MIME_TYPES, mime.toArray(new String[0]));
            if (save)
                intent.putExtra(Intent.EXTRA_TITLE, request.optString("name", "Untitled"));
            if (request.optBoolean("multiple"))
                intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        }
        String initial = request.optString("initial");
        if (initial.startsWith("content://"))
            intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, Uri.parse(initial));
        pendingId = id;
        pickerCode = 0x4000 | (nextPicker++ & 0x3fff);
        try {
            startActivityForResult(intent, pickerCode);
        } catch (ActivityNotFoundException unavailable) {
            pendingId = null;
            picked(id, "unsupported", new JSONArray(), "No Android document picker is installed.");
        } catch (RuntimeException failed) {
            pendingId = null;
            picked(id, "failed", new JSONArray(), "Cannot open the Android document picker.");
        }
    }

    private void picked(String id, String status, JSONArray uris, String error) {
        try {
            send(new JSONObject().put("type", "pick").put("id", id).put("status", status)
                .put("uris", uris).put("error", error));
        } catch (JSONException impossible) {
            throw new IllegalStateException(impossible);
        }
    }

    @Override public void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (pendingId == null || requestCode != pickerCode) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        String id = pendingId;
        pendingId = null;
        JSONArray values = new JSONArray();
        if (resultCode == RESULT_CANCELED) {
            picked(id, "cancelled", values, "");
            return;
        }
        if (resultCode == RESULT_OK && data != null) {
            LinkedHashSet<Uri> selected = new LinkedHashSet<>();
            if (data.getData() != null)
                selected.add(data.getData());
            ClipData clip = data.getClipData();
            if (clip != null) {
                for (int index = 0; index < clip.getItemCount(); ++index)
                    selected.add(clip.getItemAt(index).getUri());
            }
            for (Uri uri : selected) {
                if (uri != null && "content".equals(uri.getScheme()))
                    values.put(uri.toString());
            }
        }
        if (values.length() > 0)
            picked(id, "chosen", values, "");
        else
            picked(id, "failed", values, "The picker returned no usable document URI.");
    }
}
