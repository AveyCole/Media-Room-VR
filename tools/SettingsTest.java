package com.mediaroom.vr;

import java.nio.file.Path;
import java.util.Properties;

public class SettingsTest {
    public static void main(String[] args) throws Exception {
        RoomSettings defaults = RoomSettings.load(Path.of("media-room.example.properties"));
        assert defaults.plex && defaults.tunarr.isEmpty();
        assert defaults.accepts("Study","https://example.org:32400",false);
        assert !defaults.accepts("Study","http://example.org:32400",true);
        Properties p=new Properties();
        p.setProperty("plexServerName","Study");
        p.setProperty("allowLocalPlexHttp","true");
        p.setProperty("tunarrUrl","http://tv.local:8000/");
        RoomSettings s=new RoomSettings(p);
        assert !s.accepts("Kitchen","https://example.org",true);
        assert s.accepts("study","http://example.org:32400",true);
        assert !s.accepts("Study","http://example.org:32400",false);
        assert s.tunarr.equals("http://tv.local:8000");
        p.setProperty("plexEnabled","false");
        assert !new RoomSettings(p).accepts("Study","https://example.org",true);
        for(String bad:new String[]{"file:///tmp/test", "http://user:pass@example.org","http://example.org?token=value","missing-scheme"}){
            p.setProperty("tunarrUrl",bad);
            try { new RoomSettings(p); throw new AssertionError(); }
            catch(IllegalArgumentException expected) {}
        }
        System.out.println("Settings tests passed");
    }
}
