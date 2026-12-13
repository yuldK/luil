package io.github.yuldk.luil;

import java.util.ArrayDeque;

// loadUrl은 비동기다. 새 주 문서가 열릴 때까지 앱이 보낸 메시지를 이전 문서에 넘기지 않는다.
final class LuilWebPosts {
    private final ArrayDeque<String> waiting = new ArrayDeque<>();
    private String revision = "0";
    private String started;
    private boolean active;
    private boolean ready;

    void navigate() {
        cancel();
        active = true;
    }

    void cancel() {
        waiting.clear();
        started = null;
        active = false;
        ready = false;
    }

    void start(String url) {
        // 이미 열린 문서에서 다른 링크를 따라갈 때는 이전 문서의 대기열을 버린다.
        if (ready)
            waiting.clear();
        started = url;
        active = true;
        ready = false;
    }

    boolean finish(String url, String current) {
        if (started == null || !started.equals(url) || !started.equals(current))
            return false;
        ready = true;
        return true;
    }

    void offer(String next, String message, boolean script) {
        if (!script)
            waiting.clear();
        if (next.equals("0") || next.equals(revision))
            return;
        revision = next;
        if (active && script)
            waiting.addLast(message);
    }

    String poll(String current) {
        return ready && started.equals(current) ? waiting.pollFirst() : null;
    }
}
