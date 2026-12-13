package io.github.yuldk.luil;

import android.graphics.Bitmap;
import android.net.Uri;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.PermissionRequest;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.HashMap;
import java.util.HashSet;
import java.util.Locale;

final class LuilWebViews {
    private final LuilActivity activity;
    private final ViewGroup content;
    private final View surface;
    private final HashMap<String, Page> pages = new HashMap<>();

    LuilWebViews(LuilActivity owner, ViewGroup parent, View view) {
        activity = owner;
        content = parent;
        surface = view;
    }

    private final class Page extends WebViewClient {
        final String id;
        WebView view;
        JSONObject settings;
        String revision = "0";
        final LuilWebPosts posts = new LuilWebPosts();
        String lastUrl = "";
        long window;
        long count;
        boolean overLimit;
        boolean shown;
        boolean focus;
        boolean disposed;

        Page(String key, JSONObject data) {
            id = key;
            settings = data;
            if (data.optBoolean("isolated")) {
                report("create", "", "Android profile isolation is unavailable.");
                return;
            }
            try {
                view = new WebView(activity);
                view.setVisibility(View.INVISIBLE);
                view.setWebViewClient(this);
                view.setWebChromeClient(new WebChromeClient() {
                    @Override public void onPermissionRequest(PermissionRequest request) {
                        request.deny();
                        report("denied", request.getOrigin().toString(), "Permission denied.");
                    }
                });
                view.setDownloadListener((url, userAgent, disposition, mime, size) ->
                    report("download", url, "Downloads are disabled."));
                view.setOnFocusChangeListener((target, active) -> {
                    if (active)
                        report("focus", lastUrl, "");
                });
                WebSettings options = view.getSettings();
                options.setAllowFileAccess(false);
                options.setAllowContentAccess(false);
                options.setJavaScriptCanOpenWindowsAutomatically(false);
                options.setSupportMultipleWindows(true);
                options.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
                options.setDisplayZoomControls(false);
                content.addView(view, new FrameLayout.LayoutParams(1, 1));
            } catch (RuntimeException error) {
                report("create", "", "Android WebView could not start.");
                release();
            }
        }

        private boolean allowed(Uri uri) {
            String scheme = uri.getScheme();
            if (scheme == null || uri.getHost() == null)
                return false;
            scheme = scheme.toLowerCase(Locale.ROOT);
            if (!scheme.equals("https") && !scheme.equals("http"))
                return false;
            JSONArray allowed = settings.optJSONArray("schemes");
            if (allowed == null || allowed.length() == 0)
                return scheme.equals("https");
            for (int i = 0; i < allowed.length(); ++i) {
                if (scheme.equalsIgnoreCase(allowed.optString(i)))
                    return true;
            }
            return false;
        }

        void report(String action, String url, String error) {
            if (disposed)
                return;
            long now = SystemClock.elapsedRealtime();
            if (now - window >= 1000) {
                window = now;
                count = 0;
                overLimit = false;
            }
            if (!action.equals("create") && !action.equals("gone") && !action.equals("display")
                    && !action.equals("focus") && ++count > settings.optLong("limit", 120)) {
                if (overLimit)
                    return;
                overLimit = true;
                action = "dropped";
                url = "";
                error = "Android WebView event limit exceeded.";
            }
            try {
                activity.send(new JSONObject().put("type", "web").put("id", id)
                    .put("action", action).put("url", url == null ? "" : url)
                    .put("visible", shown).put("error", error));
            } catch (JSONException impossible) {
                throw new IllegalStateException(impossible);
            }
        }

        @Override public boolean shouldOverrideUrlLoading(WebView target, WebResourceRequest request) {
            if (allowed(request.getUrl()))
                return false;
            report("block", request.getUrl().toString(), "URL scheme is not allowed.");
            return true;
        }

        @Override public void onPageStarted(WebView target, String url, Bitmap icon) {
            if (disposed)
                return;
            lastUrl = url;
            posts.start(url);
            report("start", url, "");
        }

        @Override public void onPageFinished(WebView target, String url) {
            if (!disposed && posts.finish(url, target.getUrl())) {
                flushPosts();
                report("done", url, "");
            }
        }

        private void flushPosts() {
            String url = view.getUrl();
            if (url == null || !view.getSettings().getJavaScriptEnabled() || !allowed(Uri.parse(url)))
                return;
            String message;
            while ((message = posts.poll(url)) != null) {
                // evaluateJavascript 실행 전에 문서가 바뀌었을 수도 있다.
                view.evaluateJavascript("if(location.href===" + JSONObject.quote(url)
                    + "){window.dispatchEvent(new MessageEvent('message',{data:JSON.parse("
                    + JSONObject.quote(message) + ")}))}", null);
            }
        }

        @Override public void onReceivedError(WebView target, WebResourceRequest request, WebResourceError error) {
            if (!disposed && request.isForMainFrame()) {
                posts.cancel();
                report("error", request.getUrl().toString(), error.getDescription().toString());
            }
        }

        @Override public boolean onRenderProcessGone(WebView target, RenderProcessGoneDetail details) {
            report("gone", lastUrl, "Android WebView renderer stopped.");
            release();
            return true;
        }

        void apply(JSONObject data, int dx, int dy) {
            if (view == null)
                return;
            settings = data;
            WebSettings options = view.getSettings();
            options.setJavaScriptEnabled(data.optBoolean("script"));
            options.setBuiltInZoomControls(data.optBoolean("zoom"));
            view.setOnLongClickListener(data.optBoolean("menus") ? null : v -> true);
            boolean visible = data.optBoolean("visible");
            if (visible) {
                FrameLayout.LayoutParams box = new FrameLayout.LayoutParams(
                    data.optInt("width"), data.optInt("height"), Gravity.LEFT | Gravity.TOP);
                box.leftMargin = data.optInt("x") + dx;
                box.topMargin = data.optInt("y") + dy;
                view.setLayoutParams(box);
            }
            if (visible != shown) {
                shown = visible;
                if (!shown && view.hasFocus())
                    surface.requestFocus();
                view.setVisibility(shown ? View.VISIBLE : View.INVISIBLE);
                if (data.optBoolean("presentation"))
                    report("display", lastUrl, "");
            }
            boolean requestedFocus = shown && data.optBoolean("focus");
            if (requestedFocus && !focus)
                view.requestFocus();
            if (!requestedFocus && focus && view.hasFocus())
                surface.requestFocus();
            focus = requestedFocus;
            String current = data.optString("revision");
            if (!current.equals("0") && !revision.equals(current)) {
                revision = current;
                String url = data.optString("url");
                if (allowed(Uri.parse(url))) {
                    posts.navigate();
                    view.loadUrl(url);
                } else {
                    posts.cancel();
                    report("block", url, "URL scheme is not allowed.");
                }
            }
            posts.offer(data.optString("post"), data.optString("message"), options.getJavaScriptEnabled());
            flushPosts();
        }

        void release() {
            disposed = true;
            posts.cancel();
            if (view != null) {
                if (view.hasFocus())
                    surface.requestFocus();
                content.removeView(view);
                view.destroy();
                view = null;
            }
        }
    }

    void publish(JSONArray entries) throws JSONException {
        int[] base = new int[2];
        int[] origin = new int[2];
        content.getLocationOnScreen(base);
        surface.getLocationOnScreen(origin);
        HashSet<String> obsolete = new HashSet<>(pages.keySet());
        for (int i = 0; i < entries.length(); ++i) {
            JSONObject data = entries.getJSONObject(i);
            String id = data.getString("id");
            obsolete.remove(id);
            Page page = pages.get(id);
            if (page != null && (page.settings.optBoolean("isolated") != data.optBoolean("isolated")
                    || !page.settings.optString("schemes").equals(data.optString("schemes")))) {
                page.release();
                page = null;
            }
            if (page == null) {
                page = new Page(id, data);
                pages.put(id, page);
            }
            page.apply(data, origin[0] - base[0], origin[1] - base[1]);
        }
        for (String id : obsolete)
            pages.remove(id).release();
    }

    void destroy() {
        for (Page page : pages.values())
            page.release();
        pages.clear();
    }
}
