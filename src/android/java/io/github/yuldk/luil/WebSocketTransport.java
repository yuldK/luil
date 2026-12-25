package io.github.yuldk.luil;

import android.security.NetworkSecurityPolicy;
import java.io.ByteArrayOutputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ProtocolException;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.net.URI;
import java.nio.ByteBuffer;
import java.nio.charset.CodingErrorAction;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.Arrays;
import java.util.Base64;
import java.util.HashMap;
import java.util.Locale;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

// Platform socket/TLS only. No Activity, third-party networking library, or UI state.
public final class WebSocketTransport {
    // 이만큼 받는 것이 없으면 ping을 보내고, 다시 이만큼 기다려도 아무것도 없으면 끊긴 연결로 본다.
    private static final long KEEPALIVE = TimeUnit.SECONDS.toNanos(30);
    // 메시지가 한도를 넘었다고 `receive`가 알리는 첫 바이트다. opcode는 4비트라 겹치지 않는다. native도 같은 값을 쓴다.
    private static final byte TOO_LARGE = 16;

    private final Object sendLock = new Object();
    private final SecureRandom random = new SecureRandom();
    private volatile Socket socket;
    // TLS를 얹기 전의 TCP socket이다. `cut`이 이것을 접는다.
    private volatile Socket tcp;
    private volatile boolean stopped;
    private InputStream input;
    private OutputStream output;
    private int limit;
    // `octet`이 쓰는 자리다. 받는 thread만 쓴다.
    private final byte[] single = new byte[1];

    // `guard`가 보는 상태다. 시각은 `System.nanoTime` 값이고, 참·거짓을 시각보다 뒤에 적는다.
    private boolean opened;
    private volatile boolean expired;
    private volatile boolean silent;
    private volatile boolean reading;
    private volatile long heardAt;
    private volatile boolean writing;
    private volatile long wroteAt;
    private volatile boolean pingSent;
    private volatile long pingedAt;
    // 세운 ping이 아직 나가지 않았다. 앞선 송신에 막혀 있는 동안 ping thread를 더 세우지 않는다.
    private volatile boolean pinging;
    private volatile boolean closing;

    // extra is a block of "Name: value\r\n" lines already checked by the native client.
    // Returns the subprotocol the server selected, or an empty string.
    // timeout(ms)은 이름 해석부터 upgrade 답까지를 덮는다. 그 시한을 넘기면 예외 대신 null을 돌려준다.
    public String open(String address, int timeout, int maximum, String extra) throws Exception {
        long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeout);
        URI uri = new URI(address);
        boolean secure = "wss".equals(uri.getScheme());
        String host = uri.getHost();
        if (host == null || uri.getUserInfo() != null || uri.getFragment() != null
                || (!secure && !"ws".equals(uri.getScheme())))
            throw new IOException("Invalid WebSocket URL");
        if (!secure && !NetworkSecurityPolicy.getInstance().isCleartextTrafficPermitted(host))
            throw new IOException("Cleartext WebSocket is denied by the application policy");
        int port = uri.getPort() < 0 ? (secure ? 443 : 80) : uri.getPort();
        String authority = uri.getRawAuthority();
        String target = host;
        // RFC 6874: the zone is written as %25 in the URL, passed to the socket as %, and never sent in Host.
        int zone = host.startsWith("[") ? host.indexOf("%25") : -1;
        if (zone >= 0) {
            target = host.substring(0, zone) + "%" + host.substring(zone + 3);
            host = host.substring(0, zone) + "]";
            int mark = authority.indexOf("%25");
            authority = authority.substring(0, mark) + authority.substring(authority.indexOf(']', mark));
        }
        String path = uri.getRawPath();
        if (path == null || path.isEmpty()) path = "/";
        if (uri.getRawQuery() != null) path += "?" + uri.getRawQuery();
        try {
            Socket raw = connect(target, port, deadline);
            // 뒤의 handshake와 upgrade는 읽고 쓸 때마다 새로 재는 시한으로는 덮이지 않아 `guard`가 함께 잰다.
            spawn("luil-websocket-guard", () -> guard(deadline));
            // frame은 한 write로 나가 Nagle이 모을 것이 없다. 켜 두면 앞 frame의 ACK를 기다리게만 한다.
            raw.setTcpNoDelay(true);
            raw.setSoTimeout(timeout);
            if (secure) {
                SSLSocket tls = (SSLSocket) ((SSLSocketFactory) SSLSocketFactory.getDefault())
                        .createSocket(raw, host, port, true);
                SSLParameters parameters = tls.getSSLParameters();
                parameters.setEndpointIdentificationAlgorithm("HTTPS");
                // 플랫폼의 기본 socket은 TLS 1.0·1.1도 켜 둔다. 플랫폼이 둘을 막는 것은 Android 15부터, 대상 SDK가 35 이상인
                // 앱에서만이다. 켜진 것에서 빼기만 하고 더하지 않는다.
                parameters.setProtocols(Arrays.stream(parameters.getProtocols())
                        .filter(name -> "TLSv1.2".equals(name) || "TLSv1.3".equals(name))
                        .toArray(String[]::new));
                tls.setSSLParameters(parameters);
                synchronized (this) {
                    if (stopped) { tls.close(); throw new IOException("WebSocket stopped"); }
                    socket = tls;
                }
                tls.startHandshake();
            }
            input = socket.getInputStream();
            output = socket.getOutputStream();
            limit = maximum;
            String protocol = upgrade(authority, path, extra);
            socket.setSoTimeout(0);
            synchronized (this) {
                if (expired) return null;
                opened = true;
                notifyAll();
            }
            return protocol;
        } catch (IOException failure) {
            // `SocketTimeoutException`은 연결 시한이다. 남은 시간을 ms로 버려 재므로 시한 바로 앞에서도 난다.
            if (!stopped && (expired || failure instanceof SocketTimeoutException || System.nanoTime() - deadline >= 0))
                return null;
            throw failure;
        }
    }

    private static void spawn(String name, Runnable body) {
        Thread thread = new Thread(body, name);
        thread.setDaemon(true);
        thread.start();
    }

    private static long millisLeft(long deadline) throws SocketTimeoutException {
        long left = TimeUnit.NANOSECONDS.toMillis(deadline - System.nanoTime());
        if (left <= 0) throw new SocketTimeoutException("WebSocket connection timed out");
        return left;
    }

    // 이름 해석은 시한이 없고 끊을 길도 없다. 따로 선 thread에 맡기고 답, 시한, `shutdown` 가운데 먼저 오는 것을 기다린다.
    private InetAddress[] resolve(String host, long deadline) throws IOException, InterruptedException {
        FutureTask<InetAddress[]> lookup = new FutureTask<>(() -> InetAddress.getAllByName(host));
        spawn("luil-websocket-resolve", () -> {
            lookup.run();
            synchronized (this) { notifyAll(); }
        });
        synchronized (this) {
            while (!lookup.isDone()) {
                if (stopped) throw new IOException("WebSocket stopped");
                TimeUnit.MILLISECONDS.timedWait(this, millisLeft(deadline));
            }
        }
        try {
            return lookup.get();
        } catch (ExecutionException failure) {
            throw new IOException("WebSocket host lookup failed", failure.getCause());
        }
    }

    // 해석한 주소를 차례로 시도한다. 남은 시간을 남은 주소 수로 나눠, 답 없는 앞 주소가 뒤 주소의 몫까지 쓰지 않게 한다.
    private Socket connect(String host, int port, long deadline) throws IOException, InterruptedException {
        InetAddress[] addresses = resolve(host, deadline);
        IOException failure = null;
        for (int i = 0; i < addresses.length; ++i) {
            // 0은 시한 없음이라 1 ms는 남긴다.
            int share = (int) Math.max(1, millisLeft(deadline) / (addresses.length - i));
            Socket raw = new Socket();
            synchronized (this) {
                if (stopped) { raw.close(); throw new IOException("WebSocket stopped"); }
                socket = raw;
                tcp = raw;
            }
            try {
                raw.connect(new InetSocketAddress(addresses[i], port), share);
                return raw;
            } catch (IOException error) {
                raw.close();
                failure = error;
            }
        }
        throw failure != null ? failure : new IOException("WebSocket host has no address");
    }

    private String upgrade(String authority, String path, String extra) throws Exception {
        byte[] nonce = new byte[16];
        random.nextBytes(nonce);
        String key = Base64.getEncoder().encodeToString(nonce);
        String request = "GET " + path + " HTTP/1.1\r\nHost: " + authority
                + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13"
                + "\r\nSec-WebSocket-Key: " + key + "\r\n" + extra + "\r\n";
        for (int i = 0; i < request.length(); ++i)
            if (request.charAt(i) > 127) throw new IOException("WebSocket request must be ASCII");
        output.write(request.getBytes(StandardCharsets.US_ASCII));
        output.flush();
        ByteArrayOutputStream header = new ByteArrayOutputStream();
        int tail = 0;
        boolean accepted = false;
        while (tail != 0x0d0a0d0a) {
            int value = input.read();
            if (value < 0) throw new EOFException();
            if (header.size() >= 16384) throw new IOException("WebSocket upgrade headers are too large");
            header.write(value);
            tail = (tail << 8) | value;
            // 첫 줄을 받는 대로 본다. 거절의 머리가 한도를 넘어도 거절로 알린다.
            // native는 이 예외를 101이 아닌 답으로 읽어 `cannot_connect`로 알린다. `open`의 다른 실패에는 쓰지 않는다.
            if (!accepted && (tail & 0xffff) == 0x0d0a) {
                String status = header.toString("US-ASCII");
                accepted = status.startsWith("HTTP/1.1 101 ") || status.equals("HTTP/1.1 101\r\n");
                if (!accepted) throw new ProtocolException("WebSocket upgrade rejected");
            }
        }
        String[] lines = header.toString("US-ASCII").split("\r\n");
        HashMap<String, String> headers = new HashMap<>();
        for (int i = 1; i < lines.length; ++i) {
            int colon = lines[i].indexOf(':');
            if (colon <= 0) throw new IOException("Invalid upgrade header");
            String name = lines[i].substring(0, colon).toLowerCase(Locale.ROOT);
            String value = lines[i].substring(colon + 1).trim();
            headers.merge(name, value, (a, b) -> a + "," + b);
        }
        String expected = Base64.getEncoder().encodeToString(MessageDigest.getInstance("SHA-1")
                .digest((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").getBytes(StandardCharsets.US_ASCII)));
        if (!expected.equals(headers.get("sec-websocket-accept"))
                || !token(headers.get("upgrade"), "websocket") || !token(headers.get("connection"), "upgrade")
                || headers.containsKey("sec-websocket-extensions"))
            throw new IOException("Invalid WebSocket upgrade response");
        // Repeated lines were joined with a comma, so they never match a requested token.
        String protocol = headers.get("sec-websocket-protocol");
        return protocol == null ? "" : protocol;
    }

    // 연결 시한과 keepalive를 재는 thread다. 막힐 수 있는 I/O는 하지 않는다. 그래야 막힌 읽기와 쓰기를 늘 풀 수 있다.
    private synchronized void guard(long deadline) {
        try {
            while (!opened && !stopped) {
                long left = deadline - System.nanoTime();
                if (left <= 0) {
                    expired = true;
                    cut();
                    return;
                }
                TimeUnit.NANOSECONDS.timedWait(this, left);
            }
            keepAlive();
        } catch (InterruptedException ignored) { }
    }

    // 읽기를 기다리는 동안만 침묵으로 센다. 앱이 받은 것을 처리하느라 읽지 않는 동안에는 답이 와 있어도 보지 못한다.
    private synchronized void keepAlive() throws InterruptedException {
        boolean asked = false;
        long askedAfter = 0;
        long askedAt = 0;
        while (!stopped) {
            boolean waiting = reading;
            long quiet = heardAt;
            long now = System.nanoTime();
            long left = KEEPALIVE;
            if (!waiting || now - quiet < KEEPALIVE) {
                asked = false;
                if (waiting) left = KEEPALIVE - (now - quiet);
            } else {
                if (!asked || askedAfter != quiet) {
                    asked = true;
                    askedAfter = quiet;
                    askedAt = now;
                    pingSent = false;
                    // ping의 쓰기는 막힐 수 있어 이 thread에서 하지 않는다. 앞서 세운 것이 아직 나가지 못했으면 그것을 기다린다.
                    if (!pinging) {
                        pinging = true;
                        spawn("luil-websocket-ping", this::ping);
                    }
                }
                // ping을 보냈으면 답을, 아직 못 보냈으면 앞을 막은 쓰기가 나아가기를 기다린다.
                long waited = pingSent ? now - pingedAt : writing ? Math.min(now - askedAt, now - wroteAt) : 0;
                if (waited >= KEEPALIVE) {
                    silent = true;
                    cut();
                    return;
                }
                left = KEEPALIVE - waited;
            }
            TimeUnit.NANOSECONDS.timedWait(this, left);
        }
    }

    private void ping() {
        // 실패는 읽기와 시한이 알린다.
        try { frame(new byte[0], 9); } catch (IOException ignored) { }
    }

    // TCP socket을 접고 닫아 막힌 read와 write를 함께 푼다. 접기만으로는 막힌 read가 깨지 않는 OS가 있어 닫기까지 한다.
    // TLS socket을 닫는 일은 막힌 write를 기다릴 수 있어 여기서 하지 않는다.
    private void cut() {
        try { tcp.shutdownInput(); } catch (IOException ignored) { }
        try { tcp.shutdownOutput(); } catch (IOException ignored) { }
        try { tcp.close(); } catch (IOException ignored) { }
    }

    private static boolean token(String value, String wanted) {
        if (value == null) return false;
        for (String part : value.split(",")) if (wanted.equalsIgnoreCase(part.trim())) return true;
        return false;
    }

    // `guard`에 읽기를 기다리기 시작했다고 알린다.
    private int some(byte[] bytes, int at, int size) throws IOException {
        heardAt = System.nanoTime();
        reading = true;
        try {
            int got = input.read(bytes, at, size);
            if (got < 0) throw new EOFException();
            return got;
        } finally {
            reading = false;
        }
    }

    private int octet() throws IOException {
        some(single, 0, 1);
        return single[0] & 255;
    }

    private byte[] read(int size) throws IOException {
        byte[] bytes = new byte[size];
        for (int at = 0; at < size;) at += some(bytes, at, size - at);
        return bytes;
    }

    // Leading byte is the completed message opcode (1/2/8). Control frames never escape this class.
    // keepalive에 답이 없어 끊었으면 예외 대신 null을, 메시지가 한도를 넘으면 `TOO_LARGE` 한 바이트를 돌려준다. 한도를 넘긴
    // 뒤에는 읽다 만 frame이 남아 다시 부를 수 없다.
    public byte[] receive() throws Exception {
        try {
            return message();
        } catch (IOException failure) {
            if (silent && !stopped) return null;
            throw failure;
        }
    }

    private byte[] message() throws Exception {
        ByteArrayOutputStream message = new ByteArrayOutputStream();
        int kind = 0;
        for (;;) {
            int first = octet(), second = octet();
            int opcode = first & 15;
            boolean fin = (first & 128) != 0;
            if ((first & 112) != 0 || (second & 128) != 0) throw new IOException("Invalid WebSocket frame flags");
            long length = second & 127;
            if (length == 126) {
                length = (octet() << 8) | octet();
                if (length < 126) throw new IOException("Noncanonical frame length");
            } else if (length == 127) {
                length = 0;
                for (int i = 0; i < 8; ++i) {
                    int value = octet();
                    if (i == 0 && value >= 128) throw new IOException("Invalid frame length");
                    length = (length << 8) | value;
                }
                if (length < 65536) throw new IOException("Noncanonical frame length");
            }
            boolean control = opcode >= 8;
            if (control && (opcode > 10 || !fin || length > 125)) throw new IOException("Invalid control frame");
            // 틀을 어긴 frame을 한도 초과로 알리지 않게 길이보다 먼저 본다.
            if (opcode == 1 || opcode == 2) {
                if (kind != 0) throw new IOException("Unexpected new message during fragmentation");
                kind = opcode;
            } else if (!control && (opcode != 0 || kind == 0)) throw new IOException("Invalid continuation frame");
            if (!control && length > limit - message.size()) return new byte[] { TOO_LARGE };
            byte[] payload = read((int) length);
            if (opcode == 9) { frame(payload, 10); continue; }
            if (opcode == 10) continue;
            if (opcode == 8) {
                if (payload.length == 1) throw new IOException("Invalid close payload");
                if (payload.length >= 2) {
                    int code = ((payload[0] & 255) << 8) | (payload[1] & 255);
                    if (!((code >= 1000 && code <= 1014 && code != 1004 && code != 1005 && code != 1006)
                            || (code >= 3000 && code <= 4999))) throw new IOException("Invalid close code");
                    StandardCharsets.UTF_8.newDecoder().onMalformedInput(CodingErrorAction.REPORT)
                            .onUnmappableCharacter(CodingErrorAction.REPORT).decode(ByteBuffer.wrap(payload, 2, payload.length - 2));
                }
                byte[] result = new byte[payload.length + 1];
                result[0] = 8;
                System.arraycopy(payload, 0, result, 1, payload.length);
                return result;
            }
            message.write(payload);
            if (fin) {
                byte[] bytes = message.toByteArray();
                byte[] result = new byte[bytes.length + 1];
                result[0] = (byte) kind;
                System.arraycopy(bytes, 0, result, 1, bytes.length);
                return result;
            }
        }
    }

    private void frame(byte[] bytes, int opcode) throws IOException {
        synchronized (sendLock) {
            // Close를 보낸 뒤에는 ping을 잇지 않는다. 그 뒤의 기다림은 client의 닫기 시한이 잰다.
            if (opcode == 9 && closing) return;
            byte[] mask = new byte[4];
            random.nextBytes(mask);
            int length = bytes.length;
            // 머리와 mask를 payload와 한 번에 쓴다. 나눠 쓰면 wss에서 write마다 TLS record가 갈라진다.
            byte[] chunk = new byte[(int) Math.min(16384, 14L + length)];
            int used = 0;
            chunk[used++] = (byte) (128 | opcode);
            if (length < 126) chunk[used++] = (byte) (128 | length);
            else if (length <= 65535) {
                chunk[used++] = (byte) (128 | 126);
                chunk[used++] = (byte) (length >>> 8);
                chunk[used++] = (byte) length;
            } else {
                chunk[used++] = (byte) (128 | 127);
                for (int shift = 56; shift >= 0; shift -= 8) chunk[used++] = (byte) ((long) length >>> shift);
            }
            for (byte octet : mask) chunk[used++] = octet;
            wroteAt = System.nanoTime();
            writing = true;
            try {
                int at = 0;
                do {
                    int count = Math.min(chunk.length - used, length - at);
                    for (int i = 0; i < count; ++i) chunk[used + i] = (byte) (bytes[at + i] ^ mask[(at + i) & 3]);
                    output.write(chunk, 0, used + count);
                    wroteAt = System.nanoTime();
                    at += count;
                    used = 0;
                } while (at < length);
                output.flush();
            } finally {
                writing = false;
            }
            if (opcode == 8) closing = true;
            if (opcode == 9) {
                pingedAt = System.nanoTime();
                // `keepAlive`는 `pingSent`를 내린 뒤에 `pinging`을 본다. 여기서 먼저 내려야 새 물음의 ping이 빠지지 않는다.
                // 나가지 못한 ping(쓰기 실패, Close 뒤)은 내리지 않는다. 그 뒤의 ping도 나갈 수 없다.
                pinging = false;
                pingSent = true;
            }
        }
    }

    public void send(byte[] bytes, boolean text) throws IOException { frame(bytes, text ? 1 : 2); }
    public void close(int code, byte[] reason) throws IOException {
        byte[] bytes = new byte[reason.length + 2];
        bytes[0] = (byte) (code >>> 8); bytes[1] = (byte) code;
        System.arraycopy(reason, 0, bytes, 2, reason.length);
        frame(bytes, 8);
    }
    public synchronized void shutdown() {
        stopped = true;
        notifyAll();
        if (socket != null) try { socket.close(); } catch (IOException ignored) { }
    }
}
