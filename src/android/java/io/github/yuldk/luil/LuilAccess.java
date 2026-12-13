package io.github.yuldk.luil;

import android.graphics.Rect;
import android.os.Bundle;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;

import static android.view.accessibility.AccessibilityNodeInfo.*;

final class LuilAccess extends AccessibilityNodeProvider {
    private static final int NONE = Integer.MIN_VALUE;
    private final LuilActivity activity;
    private final View host;
    private final LinkedHashMap<Integer, JSONObject> nodes = new LinkedHashMap<>();
    private final HashMap<String, Integer> identities = new HashMap<>();
    private int nextId = 1;
    private int focus = NONE;
    private int hover = NONE;
    private String published = "[]";

    LuilAccess(LuilActivity activity, View surface) {
        this.activity = activity;
        host = surface;
        host.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        host.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override public AccessibilityNodeProvider getAccessibilityNodeProvider(View view) {
                return LuilAccess.this;
            }
        });
    }

    private static String key(JSONObject node, String property) {
        String surface = node.optString("surface");
        return surface.length() + ":" + surface + ":" + node.optString(property);
    }

    private int parent(JSONObject node) {
        return identities.getOrDefault(key(node, "parent"), HOST_VIEW_ID);
    }

    void publish(JSONArray snapshot) throws JSONException {
        String encoded = snapshot.toString();
        if (encoded.equals(published))
            return;
        published = encoded;
        Map<String, Integer> previous = new HashMap<>(identities);
        Map<Integer, JSONObject> oldNodes = new HashMap<>(nodes);
        nodes.clear();
        identities.clear();
        for (int index = 0; index < snapshot.length(); ++index) {
            JSONObject node = snapshot.getJSONObject(index);
            String key = key(node, "key");
            int id = previous.containsKey(key) ? previous.get(key) : nextId++;
            identities.put(key, id);
            nodes.put(id, node);
        }
        if (!nodes.containsKey(focus))
            focus = NONE;
        if (!nodes.containsKey(hover))
            hover = NONE;
        for (Map.Entry<Integer, JSONObject> entry : nodes.entrySet()) {
            JSONObject old = oldNodes.get(entry.getKey());
            JSONObject node = entry.getValue();
            if (node.optBoolean("focused") && (old == null || !old.optBoolean("focused")))
                announce(entry.getKey(), AccessibilityEvent.TYPE_VIEW_FOCUSED);
            if (old == null)
                continue;
            if (!old.optBoolean("selected") && node.optBoolean("selected"))
                announce(entry.getKey(), AccessibilityEvent.TYPE_VIEW_SELECTED);
            if (node.optBoolean("edit") && !node.optBoolean("secret")) {
                if (!old.optString("value").equals(node.optString("value")))
                    announce(entry.getKey(), AccessibilityEvent.TYPE_VIEW_TEXT_CHANGED);
                if (old.optInt("start") != node.optInt("start") || old.optInt("end") != node.optInt("end"))
                    announce(entry.getKey(), AccessibilityEvent.TYPE_VIEW_TEXT_SELECTION_CHANGED);
            }
        }
        announce(HOST_VIEW_ID, AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
    }

    private static Rect bounds(JSONObject node) {
        return new Rect(node.optInt("x"), node.optInt("y"), node.optInt("right"), node.optInt("bottom"));
    }

    @Override public AccessibilityNodeInfo createAccessibilityNodeInfo(int id) {
        JSONObject node = nodes.get(id);
        if (id != HOST_VIEW_ID && node == null)
            return null;
        AccessibilityNodeInfo info = AccessibilityNodeInfo.obtain();
        info.setSource(host, id);
        info.setPackageName(activity.getPackageName());
        info.setVisibleToUser(host.isShown());
        int[] offset = new int[2];
        host.getLocationOnScreen(offset);
        Rect box;
        if (id == HOST_VIEW_ID) {
            info.setClassName("android.view.ViewGroup");
            info.setEnabled(true);
            if (host.getParent() instanceof View)
                info.setParent((View)host.getParent());
            box = new Rect(0, 0, host.getWidth(), host.getHeight());
            info.setBoundsInParent(box);
        } else {
            int parent = parent(node);
            info.setParent(host, parent);
            box = bounds(node);
            Rect relative = new Rect(box);
            JSONObject ancestor = nodes.get(parent);
            if (ancestor != null)
                relative.offset(-ancestor.optInt("x"), -ancestor.optInt("y"));
            info.setBoundsInParent(relative);
            info.setClassName(node.optString("class"));
            info.setContentInvalid(node.optBoolean("invalid"));
            if (node.optBoolean("invalid"))
                info.setError(node.optString("error"));
            boolean secret = node.optBoolean("secret");
            boolean enabled = node.optBoolean("enabled");
            info.setPassword(secret);
            if (!secret && node.has("start")) {
                info.setText(node.optString("value"));
                info.setTextSelection(node.optInt("start"), node.optInt("end"));
                info.setHintText(node.optString("name"));
                info.setShowingHintText(node.optString("value").isEmpty());
            } else {
                String value = secret ? "" : node.optString("value");
                if (!value.isEmpty())
                    info.setText(value);
            }
            if (!node.optString("name").isEmpty())
                info.setContentDescription(node.optString("name"));
            info.setEnabled(enabled);
            info.setFocusable(node.optBoolean("focusable"));
            info.setFocused(node.optBoolean("focused"));
            info.setCheckable(node.optBoolean("checkable"));
            info.setChecked(node.optBoolean("checked"));
            info.setSelected(node.optBoolean("selected"));
            info.setClickable(node.optBoolean("click"));
            info.setEditable(node.optBoolean("edit"));
            info.setScrollable(node.optBoolean("scroll"));
            info.setAccessibilityFocused(focus == id);
            info.addAction(focus == id ? ACTION_CLEAR_ACCESSIBILITY_FOCUS : ACTION_ACCESSIBILITY_FOCUS);
            if (enabled) {
                if (info.isFocusable())
                    info.addAction(ACTION_FOCUS);
                if (info.isClickable())
                    info.addAction(ACTION_CLICK);
                if (node.optBoolean("selectable"))
                    info.addAction(info.isSelected() ? ACTION_CLEAR_SELECTION : ACTION_SELECT);
                if (info.isEditable()) {
                    info.addAction(ACTION_SET_TEXT);
                    if (!secret)
                        info.addAction(ACTION_SET_SELECTION);
                }
                if (info.isScrollable()) {
                    info.addAction(ACTION_SCROLL_FORWARD);
                    info.addAction(ACTION_SCROLL_BACKWARD);
                }
            }
        }
        box.offset(offset[0], offset[1]);
        info.setBoundsInScreen(box);
        for (Map.Entry<Integer, JSONObject> child : nodes.entrySet()) {
            if (id == parent(child.getValue()) && id != child.getKey())
                info.addChild(host, child.getKey());
        }
        return info;
    }

    @Override public AccessibilityNodeInfo findFocus(int type) {
        if (type == FOCUS_ACCESSIBILITY)
            return createAccessibilityNodeInfo(focus);
        for (Map.Entry<Integer, JSONObject> entry : nodes.entrySet()) {
            if (entry.getValue().optBoolean("focused"))
                return createAccessibilityNodeInfo(entry.getKey());
        }
        return null;
    }

    @Override public boolean performAction(int id, int action, Bundle args) {
        if (id == HOST_VIEW_ID)
            return host.performAccessibilityAction(action, args);
        JSONObject node = nodes.get(id);
        if (node == null)
            return false;
        if (action == ACTION_ACCESSIBILITY_FOCUS && focus != id) {
            if (focus != NONE)
                announce(focus, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED);
            focus = id;
            announce(id, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED);
            return true;
        }
        if (action == ACTION_CLEAR_ACCESSIBILITY_FOCUS && focus == id) {
            focus = NONE;
            announce(id, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED);
            return true;
        }
        if (!node.optBoolean("enabled"))
            return false;
        try {
            JSONObject event = new JSONObject().put("type", "node").put("surface", node.getString("surface"))
                .put("kind", node.getInt("kind")).put("owner", node.getString("owner"));
            switch (action) {
                case ACTION_CLICK:
                    if (!node.optBoolean("click"))
                        return false;
                    event.put("action", "click");
                    break;
                case ACTION_FOCUS:
                    if (!node.optBoolean("focusable"))
                        return false;
                    event.put("action", "focus");
                    break;
                case ACTION_SELECT:
                case ACTION_CLEAR_SELECTION:
                    if (!node.optBoolean("selectable"))
                        return false;
                    event.put("action", action == ACTION_SELECT ? "select" : "deselect");
                    break;
                case ACTION_SCROLL_FORWARD:
                case ACTION_SCROLL_BACKWARD:
                    if (!node.optBoolean("scroll"))
                        return false;
                    event.put("action", action == ACTION_SCROLL_FORWARD ? "next" : "previous");
                    break;
                case ACTION_SET_TEXT:
                    if (args == null || !node.optBoolean("edit"))
                        return false;
                    CharSequence replacement = args.getCharSequence(ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE);
                    event.put("action", "text").put("text", replacement == null ? "" : replacement.toString());
                    break;
                case ACTION_SET_SELECTION:
                    if (args == null || !node.optBoolean("edit") || node.optBoolean("secret"))
                        return false;
                    int start = args.getInt(ACTION_ARGUMENT_SELECTION_START_INT, -1);
                    int end = args.getInt(ACTION_ARGUMENT_SELECTION_END_INT, -1);
                    if (start < 0 || end < 0 || Math.max(start, end) > node.optString("value").length())
                        return false;
                    event.put("action", "selection").put("start", start).put("end", end);
                    break;
                default:
                    return false;
            }
            activity.send(event);
            return true;
        } catch (JSONException malformed) {
            return false;
        }
    }

    private void announce(int id, int type) {
        if (host.getParent() == null)
            return;
        AccessibilityEvent event = AccessibilityEvent.obtain(type);
        event.setPackageName(activity.getPackageName());
        event.setSource(host, id);
        JSONObject node = nodes.get(id);
        if (node != null) {
            event.setClassName(node.optString("class"));
            event.setContentDescription(node.optString("name"));
            event.setPassword(node.optBoolean("secret"));
            if (node.has("start") && !node.optBoolean("secret")) {
                event.getText().add(node.optString("value"));
                event.setItemCount(node.optString("value").length());
                event.setFromIndex(node.optInt("start"));
                event.setToIndex(node.optInt("end"));
            }
        }
        host.getParent().requestSendAccessibilityEvent(host, event);
    }

    boolean hover(MotionEvent event) {
        int action = event.getActionMasked();
        if (action != MotionEvent.ACTION_HOVER_ENTER && action != MotionEvent.ACTION_HOVER_MOVE
                && action != MotionEvent.ACTION_HOVER_EXIT)
            return false;
        int[] offset = new int[2];
        host.getLocationOnScreen(offset);
        int x = (int)event.getRawX() - offset[0];
        int y = (int)event.getRawY() - offset[1];
        int target = NONE;
        if (action != MotionEvent.ACTION_HOVER_EXIT) {
            for (Map.Entry<Integer, JSONObject> entry : nodes.entrySet()) {
                if (bounds(entry.getValue()).contains(x, y))
                    target = entry.getKey();
            }
        }
        if (target != hover) {
            if (target != NONE)
                announce(target, AccessibilityEvent.TYPE_VIEW_HOVER_ENTER);
            if (hover != NONE)
                announce(hover, AccessibilityEvent.TYPE_VIEW_HOVER_EXIT);
            hover = target;
        }
        return target != NONE;
    }
}
