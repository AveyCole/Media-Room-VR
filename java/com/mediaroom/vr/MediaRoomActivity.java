package com.mediaroom.vr;

import android.app.NativeActivity;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.SurfaceTexture;
import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.view.Surface;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

public class MediaRoomActivity extends NativeActivity {
    private static final String TAG = "MediaRoom";
    private static final String PREFS = "mediaroom_plex";

    // Native callbacks implemented in src/bridge.c
    private static native void nativeOnAuthStatus(int state, String code, String message);
    private static native void nativeOnLibraryReset();
    private static native void nativeAddMediaItem(int index, boolean isSeason, String title, String subtitle, String summary, int year, int episodeCount);
    private static native void nativeOnLibraryReady(int movieCount, int seasonCount);
    private static native void nativeOnThumbReady(int index, int width, int height, byte[] rgba);
    private static native void nativeOnPlaybackState(int state, boolean isPlaying, int posMs, int durMs, int epIndex, int epCount, String epTitle, float aspect);

    static {
        try {
            System.loadLibrary("mediaroom");
        } catch (Throwable t) {
            Log.e(TAG, "System.loadLibrary failed (NativeActivity will load it): " + t);
        }
    }

    private static class MediaItem {
        int index;
        boolean isSeason;
        String ratingKey;
        String title;
        String subtitle;
        String summary;
        int year;
        int episodeCount;
        String partKey;
        String thumbPath;
        int seasonNum;
    }

    private static class EpisodeItem {
        String ratingKey;
        String title;
        int epNumber;
        String partKey;
        int durationMs;
    }

    private volatile RoomSettings settings;
    private String clientId;
    private volatile String plexToken = "";
    private volatile String serverUrl = "";
    private volatile String serverName = "";

    private final List<MediaItem> mediaItems = Collections.synchronizedList(new ArrayList<>());
    private final List<EpisodeItem> currentEpisodes = Collections.synchronizedList(new ArrayList<>());
    private volatile int currentItemIndex = -1;
    private volatile int currentEpIdx = 0;

    private ExecutorService netPool;
    private ExecutorService thumbPool;
    private volatile boolean destroyed = false;
    private volatile boolean authLoopRunning = false;

    // Video playback
    private final Object playerLock = new Object();
    private SurfaceTexture videoSurfaceTexture;
    private Surface videoSurface;
    private MediaPlayer mediaPlayer;
    private final AtomicBoolean frameAvailable = new AtomicBoolean(false);
    private volatile float videoAspect = 16.0f / 9.0f;
    private volatile int playState = 0; // 0=idle, 1=loading, 2=playing, 3=paused, 4=error
    private volatile boolean triedTranscode = false;
    private volatile String activeRatingKey = "";
    private volatile String activePartKey = "";
    private volatile String activeEpTitle = "";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Initialize pools & prefs BEFORE super.onCreate(), which spawns android_main!
        netPool = Executors.newSingleThreadExecutor();
        thumbPool = Executors.newFixedThreadPool(4);
        super.onCreate(savedInstanceState);
    }

    @Override
    protected void onDestroy() {
        destroyed = true;
        guidePool.shutdownNow();
        stopPlayback();
        synchronized (playerLock) {
            if (videoSurface != null) { videoSurface.release(); videoSurface = null; }
            if (videoSurfaceTexture != null) { videoSurfaceTexture.release(); videoSurfaceTexture = null; }
        }
        if (netPool != null) netPool.shutdownNow();
        if (thumbPool != null) thumbPool.shutdownNow();
        super.onDestroy();
    }

    // Called from C after native bridge is ready
    public void startPlex() {
        if (netPool == null || netPool.isShutdown()) return;
        netPool.submit(() -> {
            if (clientId == null || clientId.isEmpty()) {
                SharedPreferences sp = getSharedPreferences(PREFS, MODE_PRIVATE);
                clientId = sp.getString("client_id", null);
                if (clientId == null) {
                    clientId = "mediaroom-" + UUID.randomUUID().toString();
                    sp.edit().putString("client_id", clientId).apply();
                }
                plexToken = sp.getString("token", "");
                serverUrl = sp.getString("server_url", "");
                serverName = sp.getString("server_name", "");
            }
            try {
                File base=getExternalFilesDir(null);
                if(base==null) throw new java.io.IOException();
                settings=RoomSettings.load(new File(base,"media-room.properties").toPath());
            } catch(Exception e) {
                nativeOnAuthStatus(2,"","CHECK MEDIA-ROOM.PROPERTIES");
                return;
            }
            if(!settings.plex) {
                nativeOnAuthStatus(2,"","LEFT STICK UP FOR VRTUNARR");
                return;
            }
            if(!plexToken.isEmpty() && discoverServer() && fetchLibrary())return;
            startPinAuthFlow();
        });
    }

    public void relinkPlex() {
        plexToken = "";
        serverUrl = "";
        serverName = "";
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().clear().putString("client_id", clientId).apply();
        File cfg = new File(getFilesDir(), "plex_config.json");
        if (cfg.exists()) cfg.delete();
        startPlex();
    }

    private void saveConfig() {
        getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                .putString("token", plexToken)
                .putString("server_url", serverUrl)
                .putString("server_name", serverName)
                .apply();
    }

    private Map<String, String> plexHeaders(boolean withToken) {
        Map<String, String> h = new HashMap<>();
        h.put("Accept", "application/json");
        h.put("X-Plex-Product", "Media Room VR");
        h.put("X-Plex-Version", "1.0");
        h.put("X-Plex-Client-Identifier", clientId);
        h.put("X-Plex-Device", "Meta Quest 2");
        h.put("X-Plex-Platform", "Android");
        if (withToken && !plexToken.isEmpty()) {
            h.put("X-Plex-Token", plexToken);
        }
        return h;
    }

    private void startPinAuthFlow() {
        if (authLoopRunning) return;
        authLoopRunning = true;
        try {
            while (!destroyed) {
                nativeOnAuthStatus(1, "----", "REQUESTING PLEX LINK CODE...");
                String resp = httpRequest("POST", "https://plex.tv/api/v2/pins?strong=false", plexHeaders(false), 10000);
                if (resp == null) {
                    nativeOnAuthStatus(1, "----", "NO INTERNET - RETRYING...");
                    Thread.sleep(4000);
                    continue;
                }
                JSONObject pin = new JSONObject(resp);
                long pinId = pin.getLong("id");
                String code = pin.getString("code");
                nativeOnAuthStatus(1, code, "GO TO PLEX.TV/LINK");

                boolean linked = false;
                for (int tries = 0; tries < 180 && !destroyed; tries++) {
                    Thread.sleep(2500);
                    String poll = httpRequest("GET", "https://plex.tv/api/v2/pins/" + pinId, plexHeaders(false), 8000);
                    if (poll == null) continue;
                    JSONObject pj = new JSONObject(poll);
                    String tok = pj.optString("authToken", "");
                    if (tok != null && !tok.isEmpty() && !tok.equals("null")) {
                        plexToken = tok;
                        linked = true;
                        break;
                    }
                }
                if (linked) {
                    nativeOnAuthStatus(2, "", "LINKED! FINDING PLEX SERVER...");
                    if (discoverServer()) {
                        saveConfig();
                        if (fetchLibrary()) break;
                    } else {
                        nativeOnAuthStatus(1, "ERR", "NO REACHABLE PLEX SERVER");
                        Thread.sleep(5000);
                    }
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "PIN auth error: " + e);
            nativeOnAuthStatus(1, "ERR", "PLEX AUTH ERROR");
        } finally {
            authLoopRunning = false;
        }
    }

    private boolean discoverServer() {
        try {
            String resp = httpRequest("GET",
                    "https://plex.tv/api/v2/resources?includeHttps=1&includeRelay=1",
                    plexHeaders(true), 12000);
            if (resp == null) return false;
            JSONArray arr = new JSONArray(resp);

            List<String[]> candidates = new ArrayList<>(); // [uri, name, priority]
            for (int i = 0; i < arr.length(); i++) {
                JSONObject res = arr.getJSONObject(i);
                String provides = res.optString("provides", "");
                if (!provides.contains("server")) continue;
                String name = res.optString("name", "Plex Server");
                boolean owned = res.optBoolean("owned", false);
                JSONArray conns = res.optJSONArray("connections");
                if (conns == null) continue;
                for (int c = 0; c < conns.length(); c++) {
                    JSONObject co = conns.getJSONObject(c);
                    String uri = co.optString("uri", "");
                    if (uri.isEmpty()) continue;
                    boolean local = co.optBoolean("local", false);
                    boolean relay = co.optBoolean("relay", false);
                    if(!settings.accepts(name,uri,local))continue;
                    int prio = (owned ? 0 : 10) + (local ? 0 : (relay ? 4 : 2));
                    candidates.add(new String[]{uri, name, String.valueOf(prio)});
                }
            }
            Collections.sort(candidates, Comparator.comparingInt(a -> Integer.parseInt(a[2])));

            for (String[] cand : candidates) {
                if (destroyed) return false;
                String uri = cand[0];
                if (uri.endsWith("/")) uri = uri.substring(0, uri.length() - 1);
                String probe = httpRequest("GET", uri + "/library/sections", plexHeaders(true), 4000);
                if (probe != null && probe.contains("MediaContainer")) {
                    serverUrl = uri;
                    serverName = cand[1];
                    saveConfig();
                    return true;
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "discoverServer error: " + e);
        }
        return false;
    }

    private boolean fetchLibrary() {
        try {
            nativeOnAuthStatus(2, "", "LOADING LIBRARY...");
            String secResp = httpRequest("GET", serverUrl + "/library/sections", plexHeaders(true), 12000);
            if (secResp == null) return false;
            JSONObject secRoot = new JSONObject(secResp);
            JSONObject mc = secRoot.optJSONObject("MediaContainer");
            if (mc == null) return false;
            JSONArray dirs = mc.optJSONArray("Directory");
            if (dirs == null) return false;

            List<MediaItem> movies = new ArrayList<>();
            List<MediaItem> seasons = new ArrayList<>();

            for (int i = 0; i < dirs.length(); i++) {
                JSONObject dir = dirs.getJSONObject(i);
                String type = dir.optString("type", "");
                String key = dir.optString("key", "");
                if ("movie".equals(type)) {
                    String mResp = httpRequest("GET", serverUrl + "/library/sections/" + key + "/all", plexHeaders(true), 20000);
                    if (mResp == null) continue;
                    JSONArray meta = new JSONObject(mResp).optJSONObject("MediaContainer").optJSONArray("Metadata");
                    if (meta == null) continue;
                    for (int m = 0; m < meta.length(); m++) {
                        JSONObject o = meta.getJSONObject(m);
                        MediaItem it = new MediaItem();
                        it.isSeason = false;
                        it.ratingKey = o.optString("ratingKey", "");
                        it.title = o.optString("title", "Untitled");
                        it.year = o.optInt("year", 0);
                        int durMin = o.optInt("duration", 0) / 60000;
                        it.subtitle = (it.year > 0 ? it.year + "  " : "") + (durMin > 0 ? durMin + " MIN" : "MOVIE");
                        it.summary = o.optString("summary", "");
                        it.episodeCount = 1;
                        it.thumbPath = o.optString("thumb", "");
                        JSONArray media = o.optJSONArray("Media");
                        if (media != null && media.length() > 0) {
                            JSONArray parts = media.getJSONObject(0).optJSONArray("Part");
                            if (parts != null && parts.length() > 0) {
                                it.partKey = parts.getJSONObject(0).optString("key", "");
                            }
                        }
                        if (!it.ratingKey.isEmpty()) movies.add(it);
                    }
                } else if ("show".equals(type)) {
                    // type=3 fetches every Complete Season across the show library in one call!
                    String sResp = httpRequest("GET", serverUrl + "/library/sections/" + key + "/all?type=3", plexHeaders(true), 20000);
                    if (sResp == null) continue;
                    JSONArray meta = new JSONObject(sResp).optJSONObject("MediaContainer").optJSONArray("Metadata");
                    if (meta == null) continue;
                    for (int s = 0; s < meta.length(); s++) {
                        JSONObject o = meta.getJSONObject(s);
                        MediaItem it = new MediaItem();
                        it.isSeason = true;
                        it.ratingKey = o.optString("ratingKey", "");
                        String showTitle = o.optString("parentTitle", "");
                        String seasonTitle = o.optString("title", "Season");
                        it.title = showTitle.isEmpty() ? seasonTitle : showTitle;
                        it.seasonNum = o.optInt("index", 1);
                        it.episodeCount = o.optInt("leafCount", 1);
                        it.year = o.optInt("year", o.optInt("parentYear", 0));
                        it.subtitle = seasonTitle.toUpperCase() + " (" + it.episodeCount + " EPS)";
                        it.summary = o.optString("summary", o.optString("parentSummary", ""));
                        it.thumbPath = o.optString("thumb", "");
                        if (it.thumbPath.isEmpty()) it.thumbPath = o.optString("parentThumb", "");
                        if (!it.ratingKey.isEmpty() && it.episodeCount > 0) seasons.add(it);
                    }
                }
            }

            Collections.sort(movies, (a, b) -> a.title.compareToIgnoreCase(b.title));
            Collections.sort(seasons, (a, b) -> {
                int c = a.title.compareToIgnoreCase(b.title);
                return c != 0 ? c : Integer.compare(a.seasonNum, b.seasonNum);
            });

            mediaItems.clear();
            nativeOnLibraryReset();
            int idx = 0;
            for (MediaItem it : movies) {
                it.index = idx++;
                mediaItems.add(it);
                nativeAddMediaItem(it.index, false, it.title, it.subtitle, it.summary, it.year, 1);
            }
            for (MediaItem it : seasons) {
                it.index = idx++;
                mediaItems.add(it);
                nativeAddMediaItem(it.index, true, it.title, it.subtitle, it.summary, it.year, it.episodeCount);
            }

            Log.i(TAG, "Loaded Plex library: " + movies.size() + " movies, " + seasons.size() + " complete seasons");
            nativeOnAuthStatus(3, "", serverName.toUpperCase() + " READY");
            nativeOnLibraryReady(movies.size(), seasons.size());

            // Queue poster thumbnail downloads in background
            File thumbDir = new File(getFilesDir(), "thumbs/"+UUID.nameUUIDFromBytes(serverUrl.getBytes(StandardCharsets.UTF_8)));
            if (!thumbDir.exists()) thumbDir.mkdirs();
            for (final MediaItem it : new ArrayList<>(mediaItems)) {
                if (it.thumbPath == null || it.thumbPath.isEmpty()) continue;
                thumbPool.submit(() -> loadPosterThumb(it, thumbDir));
            }
            return true;
        } catch (Exception e) {
            Log.e(TAG, "fetchLibrary error: " + e);
            return false;
        }
    }

    private void loadPosterThumb(MediaItem it, File thumbDir) {
        if (destroyed) return;
        try {
            File cacheFile = new File(thumbDir, it.ratingKey + ".jpg");
            byte[] jpeg = null;
            if (cacheFile.exists() && cacheFile.length() > 500) {
                jpeg = readAllBytes(new FileInputStream(cacheFile));
            } else {
                String encoded = URLEncoder.encode(it.thumbPath, "UTF-8");
                String url = serverUrl + "/photo/:/transcode?width=256&height=384&minSize=1&upscale=1&url=" + encoded + "&X-Plex-Token=" + plexToken;
                jpeg = httpGetBytes(url, plexHeaders(true), 10000);
                if (jpeg != null && jpeg.length > 500) {
                    try (FileOutputStream fos = new FileOutputStream(cacheFile)) {
                        fos.write(jpeg);
                    }
                }
            }
            if (jpeg == null || destroyed) return;
            BitmapFactory.Options opts = new BitmapFactory.Options();
            opts.inPreferredConfig = Bitmap.Config.ARGB_8888;
            Bitmap bmp = BitmapFactory.decodeByteArray(jpeg, 0, jpeg.length, opts);
            if (bmp == null) return;
            Bitmap scaled = Bitmap.createScaledBitmap(bmp, 256, 384, true);
            if (scaled != bmp) bmp.recycle();
            ByteBuffer bb = ByteBuffer.allocate(256 * 384 * 4);
            scaled.copyPixelsToBuffer(bb);
            scaled.recycle();
            if (!destroyed) {
                nativeOnThumbReady(it.index, 256, 384, bb.array());
            }
        } catch (Exception e) {
            Log.w(TAG, "thumb error for " + it.title + ": " + e.getMessage());
        }
    }

    // ---------------------------------------------------------------- Video Playback (SurfaceTexture -> OES)
    public void initVideoSurface(int oesTexId) {
        synchronized (playerLock) {
            if (videoSurface != null) { videoSurface.release(); videoSurface = null; }
            if (videoSurfaceTexture != null) { videoSurfaceTexture.release(); videoSurfaceTexture = null; }
            videoSurfaceTexture = new SurfaceTexture(oesTexId);
            videoSurfaceTexture.setOnFrameAvailableListener(st -> frameAvailable.set(true));
            videoSurface = new Surface(videoSurfaceTexture);

        }
    }

    public boolean updateVideoTexture() {
        if (frameAvailable.compareAndSet(true, false)) {
            synchronized (playerLock) {
                if (videoSurfaceTexture != null) {
                    try {
                        videoSurfaceTexture.updateTexImage();
                        return true;
                    } catch (Exception e) {
                        Log.w(TAG, "updateTexImage: " + e);
                    }
                }
            }
        }
        return false;
    }

    // VRTunarr uses the same LAN API and HLS endpoint as RokuTunarr.
    private final ExecutorService guidePool = Executors.newSingleThreadExecutor();
    private volatile List<JSONObject> channels = Collections.emptyList();
    private final AtomicBoolean fetching = new AtomicBoolean();
    private volatile String guideMessage = "Connecting to Tunarr...";
    private volatile long fetchedAt;
    private volatile boolean live;
    private int selected;
    private String tunarrBase() {
        return settings==null ? "" : settings.tunarr;
    }
    private void fetchGuide() {
        if(tunarrBase().isEmpty()){
            guideMessage="Set tunarrUrl in media-room.properties";
            return;
        }
        if (destroyed || !fetching.compareAndSet(false,true)) return;
        guideMessage = "Connecting to Tunarr...";
        guidePool.execute(() -> {
            HttpURLConnection con = null;
            try {
                java.time.Instant now = java.time.Instant.now();
                String path = "/api/guide/channels?dateFrom="+now.minusSeconds(60)+"&dateTo="+now.plusSeconds(10800);
                con = (HttpURLConnection)new URL(tunarrBase()+path).openConnection();
                con.setConnectTimeout(4000);
                con.setReadTimeout(15000);
                JSONObject data;
                try (InputStream in = con.getInputStream(); ByteArrayOutputStream buf = new ByteArrayOutputStream()) {
                    byte[] b = new byte[16384];
                    for(int n; (n=in.read(b))!=-1;) buf.write(b,0,n);
                    data = new JSONObject(buf.toString("UTF-8"));
                }
                ArrayList<JSONObject> list = new ArrayList<>();
                for(java.util.Iterator<String> it=data.keys();it.hasNext();) {
                    JSONObject ch=data.getJSONObject(it.next());
                    if(!ch.optString("id").isEmpty()) list.add(ch);
                }
                list.sort(Comparator.comparingInt(ch -> ch.optInt("number")));
                channels=list;
                fetchedAt=System.currentTimeMillis();
                guideMessage="No channels. Press A to retry.";
                Log.i("VRTunarr","Guide ready: "+list.size());
            } catch(Exception e) {
                guideMessage="Tunarr offline. Check Wi-Fi and press A to retry.";
                Log.w("VRTunarr","Guide failed: "+e.getClass().getSimpleName());
            } finally {
                if(con!=null) con.disconnect();
                fetching.set(false);
            }
        });
    }
    private String titleOf(JSONObject slot) {
        JSONObject p=slot.optJSONObject("program");
        if(p==null) return "Station break";
        JSONObject show=p.optJSONObject("show");
        return show!=null ? show.optString("title","Series") : p.optString("title","On air");
    }
    private String field(String s,int n) {
        s=s.replaceAll("[^ -~]"," ").replace('|',' ').trim();
        return s.length()>n ? s.substring(0,n-2)+".." : s;
    }
    public String guide(int cmd) {
        List<JSONObject> list=channels;
        int count=list.size();
        long now=System.currentTimeMillis();
        if(cmd==100 || (cmd==101 && count==0) || (count>0 && now-fetchedAt>600000 && now-lastAttempt>30000)) {
            lastAttempt=now;
            fetchGuide();
        }
        if(count==0) return guideMessage;
        selected=Math.min(selected,count-1);
        if(Math.abs(cmd)==1 || Math.abs(cmd)==6) selected=Math.floorMod(selected+cmd,count);
        if(cmd==101) {
            tune(list.get(selected));
            return "";
        }
        java.text.SimpleDateFormat fmt=new java.text.SimpleDateFormat("h:mm a",java.util.Locale.US);
        StringBuilder rows=new StringBuilder(fmt.format(new java.util.Date(now))+"   "+(selected+1)+" / "+count);
        for(int i=selected/6*6;i<Math.min(count,selected/6*6+6);i++) {
            JSONObject ch=list.get(i);
            JSONArray slots=ch.optJSONArray("programs");
            String playing="No listings", next="--";
            int pct=0;
            if(slots!=null) for(int j=0;j<slots.length();j++) {
                JSONObject slot=slots.optJSONObject(j);
                if(slot==null || slot.optLong("stop")<=now) continue;
                long start=slot.optLong("start");
                if(start>now) { next=fmt.format(new java.util.Date(start))+" "+titleOf(slot); break; }
                playing=titleOf(slot);
                pct=(int)(100*(now-start)/Math.max(1,slot.optLong("stop")-start));
            }
            rows.append('|').append(i==selected?'*':'-').append(pct).append('|')
                .append(field(ch.optString("number")+" "+ch.optString("name"),17))
                .append('|').append(field(playing,18)).append('|').append(field(next,23));
        }
        return rows.toString();
    }
    private long lastAttempt;
    private void tune(JSONObject ch) {
        synchronized(playerLock) {
            live=true;
            releasePlayerLocked();
            activeEpTitle=ch.optString("name");
            playState=1;
            reportPlaybackState();
            MediaPlayer mp=new MediaPlayer();
            mediaPlayer=mp;
            try {
                mp.setSurface(videoSurface);
                mp.setOnPreparedListener(p -> {
                    synchronized(playerLock) {
                        if(p!=mediaPlayer) return;
                        p.start();
                        playState=2;
                        reportPlaybackState();
                    }
                });
                mp.setOnInfoListener((p,what,extra)->{
                    if(what==MediaPlayer.MEDIA_INFO_VIDEO_RENDERING_START) Log.i("VRTunarr","Live video rendering");
                    return false;
                });
                mp.setOnVideoSizeChangedListener((p,w,h)->{
                    if(p==mediaPlayer && h>0 && w>0) videoAspect=(float)w/h;
                });
                mp.setOnCompletionListener(this::liveFailed);
                mp.setOnErrorListener((p,w,e)->{Log.w("VRTunarr","Stream error "+w+" "+e);liveFailed(p);return true;});
                mp.setDataSource(tunarrBase()+"/stream/channels/"+Uri.encode(ch.optString("id"))+".m3u8");
                mp.prepareAsync();
            } catch(Exception e) { liveFailed(mp); }
        }
    }
    private void liveFailed(MediaPlayer p) {
        synchronized(playerLock) {
            if(mediaPlayer!=p) return;
            playState=4;
            reportPlaybackState();
        }
    }

    public void playMediaItem(final int index) {
        if (index < 0 || index >= mediaItems.size()) return;
        live=false;
        final MediaItem it = mediaItems.get(index);
        currentItemIndex = index;
        currentEpisodes.clear();
        currentEpIdx = 0;
        playState = 1;
        reportPlaybackState();

        netPool.submit(() -> {
            if (!it.isSeason) {
                activeEpTitle = it.title;
                startStream(it.ratingKey, it.partKey, false);
            } else {
                // Fetch all episodes for this Complete Season
                try {
                    String resp = httpRequest("GET", serverUrl + "/library/metadata/" + it.ratingKey + "/children", plexHeaders(true), 12000);
                    if (resp == null) {
                        playState = 4;
                        reportPlaybackState();
                        return;
                    }
                    JSONArray meta = new JSONObject(resp).optJSONObject("MediaContainer").optJSONArray("Metadata");
                    if (meta == null || meta.length() == 0) {
                        playState = 4;
                        reportPlaybackState();
                        return;
                    }
                    for (int i = 0; i < meta.length(); i++) {
                        JSONObject o = meta.getJSONObject(i);
                        EpisodeItem ep = new EpisodeItem();
                        ep.ratingKey = o.optString("ratingKey", "");
                        ep.title = o.optString("title", "Episode " + (i + 1));
                        ep.epNumber = o.optInt("index", i + 1);
                        ep.durationMs = o.optInt("duration", 0);
                        JSONArray media = o.optJSONArray("Media");
                        if (media != null && media.length() > 0) {
                            JSONArray parts = media.getJSONObject(0).optJSONArray("Part");
                            if (parts != null && parts.length() > 0) {
                                ep.partKey = parts.getJSONObject(0).optString("key", "");
                            }
                        }
                        if (!ep.ratingKey.isEmpty()) currentEpisodes.add(ep);
                    }
                    if (!currentEpisodes.isEmpty()) {
                        playEpisodeAt(0);
                    }
                } catch (Exception e) {
                    Log.e(TAG, "Season episodes fetch error: " + e);
                    playState = 4;
                    reportPlaybackState();
                }
            }
        });
    }

    private void playEpisodeAt(int epIdx) {
        if (epIdx < 0 || epIdx >= currentEpisodes.size()) return;
        currentEpIdx = epIdx;
        EpisodeItem ep = currentEpisodes.get(epIdx);
        activeEpTitle = "E" + ep.epNumber + " " + ep.title;
        startStream(ep.ratingKey, ep.partKey, false);
    }

    private void startStream(String ratingKey, String partKey, boolean useTranscode) {
        if(live || destroyed) return;
        activeRatingKey = ratingKey;
        activePartKey = partKey;
        triedTranscode = useTranscode;
        playState = 1;
        reportPlaybackState();

        String streamUrl;
        if (!useTranscode && partKey != null && !partKey.isEmpty()) {
            streamUrl = serverUrl + partKey + (partKey.contains("?") ? "&" : "?") + "X-Plex-Token=" + plexToken;
        } else {
            streamUrl = serverUrl + "/video/:/transcode/universal/start.m3u8"
                    + "?path=" + Uri.encode("/library/metadata/" + ratingKey)
                    + "&mediaIndex=0&partIndex=0&protocol=hls&directPlay=0&directStream=1"
                    + "&videoCodec=h264&audioCodec=aac&maxVideoBitrate=12000&videoResolution=1920x1080"
                    + "&X-Plex-Client-Identifier=" + Uri.encode(clientId)
                    + "&X-Plex-Product=MediaRoomVR&X-Plex-Platform=Android"
                    + "&X-Plex-Token=" + plexToken;
        }
        Log.i(TAG, "Starting Plex stream (transcode=" + useTranscode + "): " + ratingKey);

        synchronized (playerLock) {
            if(live || destroyed) return;
            releasePlayerLocked();
            try {
                MediaPlayer mp = new MediaPlayer();
                mp.setAudioAttributes(new AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
                        .build());
                if (videoSurface != null) {
                    mp.setSurface(videoSurface);
                }
                mp.setOnVideoSizeChangedListener((p, w, h) -> {
                    if (w > 0 && h > 0) {
                        videoAspect = (float) w / (float) h;
                        reportPlaybackState();
                    }
                });
                mp.setOnPreparedListener(p -> {
                    synchronized (playerLock) {
                        if (mediaPlayer != p) return;
                        p.start();
                        playState = 2;
                        reportPlaybackState();
                    }
                });
                mp.setOnCompletionListener(p -> {
                    // Auto-advance to next episode on a Complete Season VHS!
                    if (!currentEpisodes.isEmpty() && currentEpIdx + 1 < currentEpisodes.size()) {
                        netPool.submit(() -> playEpisodeAt(currentEpIdx + 1));
                    } else {
                        playState = 3;
                        reportPlaybackState();
                    }
                });
                mp.setOnErrorListener((p, what, extra) -> {
                    Log.w(TAG, "MediaPlayer error what=" + what + " extra=" + extra + " transcode=" + triedTranscode);
                    if (!triedTranscode) {
                        netPool.submit(() -> startStream(activeRatingKey, activePartKey, true));
                    } else {
                        playState = 4;
                        reportPlaybackState();
                    }
                    return true;
                });
                mp.setDataSource(this, Uri.parse(streamUrl), plexHeaders(true));
                mp.prepareAsync();
                mediaPlayer = mp;
            } catch (Exception e) {
                Log.e(TAG, "MediaPlayer start failed: " + e);
                if (!triedTranscode) {
                    netPool.submit(() -> startStream(activeRatingKey, activePartKey, true));
                } else {
                    playState = 4;
                    reportPlaybackState();
                }
            }
        }
    }

    private void releasePlayerLocked() {
        if (mediaPlayer != null) {
            try { mediaPlayer.stop(); } catch (Exception ignored) {}
            try { mediaPlayer.reset(); } catch (Exception ignored) {}
            try { mediaPlayer.release(); } catch (Exception ignored) {}
            mediaPlayer = null;
        }
    }

    public void stopPlayback() {
        live=false;
        synchronized (playerLock) {
            releasePlayerLocked();
            playState = 0;
            currentItemIndex = -1;
            currentEpisodes.clear();
            currentEpIdx = 0;
            activeEpTitle = "";
        }
        reportPlaybackState();
    }

    public void togglePlayPause() {
        synchronized (playerLock) {
            if (mediaPlayer == null) return;
            try {
                if (mediaPlayer.isPlaying()) {
                    mediaPlayer.pause();
                    playState = 3;
                } else if (playState == 3) {
                    mediaPlayer.start();
                    playState = 2;
                }
            } catch (Exception ignored) {}
        }
        reportPlaybackState();
    }

    public void seekRelative(int deltaMs) {
        synchronized (playerLock) {
            if (mediaPlayer == null || (playState != 2 && playState != 3)) return;
            try {
                int pos = mediaPlayer.getCurrentPosition() + deltaMs;
                int dur = mediaPlayer.getDuration();
                if (pos < 0) pos = 0;
                if (dur > 0 && pos > dur - 1000) pos = Math.max(0, dur - 1000);
                mediaPlayer.seekTo(pos);
            } catch (Exception ignored) {}
        }
        reportPlaybackState();
    }

    public void nextEpisode() {
        if (!currentEpisodes.isEmpty() && currentEpIdx + 1 < currentEpisodes.size()) {
            netPool.submit(() -> playEpisodeAt(currentEpIdx + 1));
        }
    }

    public void prevEpisode() {
        if (!currentEpisodes.isEmpty() && currentEpIdx > 0) {
            netPool.submit(() -> playEpisodeAt(currentEpIdx - 1));
        }
    }

    public void pollPlaybackState() {
        reportPlaybackState();
    }

    private void reportPlaybackState() {
        int pos = 0, dur = 0;
        boolean playing = false;
        synchronized (playerLock) {
            if (mediaPlayer != null && (playState == 2 || playState == 3)) {
                try {
                    pos = mediaPlayer.getCurrentPosition();
                    dur = mediaPlayer.getDuration();
                    playing = mediaPlayer.isPlaying();
                } catch (Exception ignored) {}
            }
        }
        int epCount = currentEpisodes.isEmpty() ? 1 : currentEpisodes.size();
        int epNum = currentEpisodes.isEmpty() ? 1 : (currentEpIdx + 1);
        nativeOnPlaybackState(playState, playing, pos, dur, epNum, epCount, activeEpTitle, videoAspect);
    }

    private HttpURLConnection openConn(String method, String urlStr, Map<String, String> headers, int timeoutMs) throws Exception {
        URL u = new URL(urlStr);
        HttpURLConnection conn = (HttpURLConnection) u.openConnection();
        conn.setRequestMethod(method);
        conn.setConnectTimeout(timeoutMs);
        conn.setReadTimeout(timeoutMs);
        if (headers != null) {
            for (Map.Entry<String, String> e : headers.entrySet()) {
                conn.setRequestProperty(e.getKey(), e.getValue());
            }
        }
        return conn;
    }

    private String httpRequest(String method, String urlStr, Map<String, String> headers, int timeoutMs) {
        HttpURLConnection conn = null;
        try {
            conn = openConn(method, urlStr, headers, timeoutMs);
            int code = conn.getResponseCode();
            if (code < 200 || code >= 300) return null;
            return readAllText(conn.getInputStream());
        } catch (Exception e) {
            return null;
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    private byte[] httpGetBytes(String urlStr, Map<String, String> headers, int timeoutMs) {
        HttpURLConnection conn = null;
        try {
            conn = openConn("GET", urlStr, headers, timeoutMs);
            int code = conn.getResponseCode();
            if (code < 200 || code >= 300) return null;
            return readAllBytes(conn.getInputStream());
        } catch (Exception e) {
            return null;
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    private static String readAllText(InputStream is) throws Exception {
        return new String(readAllBytes(is), StandardCharsets.UTF_8);
    }

    private static byte[] readAllBytes(InputStream is) throws Exception {
        try (BufferedInputStream bis = new BufferedInputStream(is);
             ByteArrayOutputStream bos = new ByteArrayOutputStream()) {
            byte[] buf = new byte[8192];
            int n;
            while ((n = bis.read(buf)) > 0) bos.write(buf, 0, n);
            return bos.toByteArray();
        }
    }
}

