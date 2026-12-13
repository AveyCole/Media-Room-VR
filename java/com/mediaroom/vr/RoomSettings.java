package com.mediaroom.vr;

import java.io.IOException;
import java.io.Reader;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Properties;

/** Non-secret preferences. Plex credentials only come from account linking. */
final class RoomSettings {
    final String server, tunarr;
    final boolean plex, allowLocalHttp;

    RoomSettings(Properties values) {
        server = values.getProperty("plexServerName", "").trim();
        plex = flag(values, "plexEnabled", true);
        allowLocalHttp = flag(values, "allowLocalPlexHttp", false);
        String url = values.getProperty("tunarrUrl", "").trim().replaceAll("/+$", "");
        if (!url.isEmpty()) {
            URI u = URI.create(url);
            if (!http(u) || u.getUserInfo()!=null || u.getQuery()!=null || u.getFragment()!=null)
                throw new IllegalArgumentException("Invalid tunarrUrl");
        }
        tunarr = url;
    }

    private static boolean flag(Properties p, String name, boolean fallback) {
        String value=p.getProperty(name, Boolean.toString(fallback)).trim();
        if (!value.equalsIgnoreCase("true") && !value.equalsIgnoreCase("false"))
            throw new IllegalArgumentException("Invalid "+name);
        return Boolean.parseBoolean(value);
    }

    private static boolean http(URI u) {
        return u.getHost()!=null && u.getPort()!=0 && u.getPort()<=65535 &&
            ("https".equalsIgnoreCase(u.getScheme()) || "http".equalsIgnoreCase(u.getScheme()));
    }

    // Only use endpoints returned by Plex for this linked account.
    boolean accepts(String name, String endpoint, boolean local) {
        if (!plex || (!server.isEmpty() && !server.equalsIgnoreCase(name))) return false;
        try {
            URI u=URI.create(endpoint);
            return http(u) && u.getUserInfo()==null && u.getQuery()==null && u.getFragment()==null
                && ("https".equalsIgnoreCase(u.getScheme()) || (local && allowLocalHttp));
        } catch (IllegalArgumentException e) { return false; }
    }

    static RoomSettings load(Path file) throws IOException {
        Properties values=new Properties();
        if (Files.exists(file)) {
            try (Reader r=Files.newBufferedReader(file, StandardCharsets.UTF_8)) { values.load(r); }
        }
        return new RoomSettings(values);
    }
}
