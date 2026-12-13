package io.github.yuldk.luil;

// Android WebView 없이도 호스트 JDK에서 순서를 바꿔 가며 확인한다.
public final class LuilWebPostsTest {
    private static void check(boolean condition) {
        if (!condition)
            throw new AssertionError();
    }

    public static void main(String[] arguments) {
        String first = "https://example.com/a";
        String second = "https://example.com/b";
        LuilWebPosts posts = new LuilWebPosts();
        posts.navigate();
        posts.offer("1", "a", true);
        check(posts.poll(null) == null);
        posts.start(first);
        check(posts.poll(first) == null);
        posts.offer("1", "duplicate", true);
        posts.offer("2", "b", true);
        check(posts.finish(first, first));
        check("a".equals(posts.poll(first)));
        check("b".equals(posts.poll(first)));
        check(posts.poll(first) == null);

        posts.navigate();
        posts.offer("3", "c", true);
        check(posts.poll(first) == null);
        check(!posts.finish(first, first));
        posts.start(second);
        check(!posts.finish(first, second));
        check(!posts.finish(second, first));
        check(posts.finish(second, second));
        check(posts.poll(first) == null);
        check("c".equals(posts.poll(second)));

        posts.navigate();
        posts.offer("4", "d", true);
        posts.start(first);
        posts.cancel();
        check(!posts.finish(first, first));
        posts.navigate();
        posts.offer("5", "e", true);
        posts.offer("5", "e", false);
        posts.start(second);
        check(posts.finish(second, second));
        check(posts.poll(second) == null);
    }
}
