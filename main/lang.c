#include "lang.h"
#include <string.h>
#include "lvgl.h"

static const lang_t k_texts = {
    .connecting = "connecting to Wi-Fi...",
    .setup_wifi = "tap %s to set up Wi-Fi",
    .locating = "locating...",
    .geo_retry = "geolocation failed, retrying...",
    .no_data = "no data - check connection",
    .status_fmt = "%.24s | %d ac | %d km",
    .waiting_aircraft = "Waiting for aircraft...",
    .route_unknown = "Route unknown",
    .km_to_go_fmt = "%d%%  -  %.0f km to go%s%s",
    .ground = "ground",
    .map_btn = "Map",
    .ring_fmt = "N up  -  ring %d km",
    .st_alt = "ALTITUDE", .st_speed = "SPEED", .st_vrate = "V/RATE",
    .st_dist = "DISTANCE", .st_track = "TRACK", .st_reg = "REG",
    .settings_title = "Settings",
    .wifi_ssid = "Wi-Fi SSID", .password = "Password",
    .auto_location = "Auto location (IP)", .hide_ground = "Hide ground",
    .airline_only = "Airline only",
    .city_search = "City search", .latitude = "Latitude", .longitude = "Longitude",
    .search_radius = "Search radius", .theme_lbl = "Theme",
    .save = "Save",
    .ota_unlock = "Allow OTA updates (until restart)",
    .ota_hint = "Applies immediately, the web panel unlocks within seconds.\n"
                "Do not tap Save: a restart locks OTA again. Just close this screen.",
    .dd_networks = "networks", .dd_results = "results",
    .scanning = "(scanning...)", .no_networks = "(no networks)",
    .not_found = "(not found)", .searching = "(searching...)",
    .saved_restarting = "Saved - restarting...",
    .loading_photo = "Loading photo...", .no_photo = "No photo available",
    .look_fmt = LV_SYMBOL_EYE_OPEN " Look %s, %d\xC2\xB0 above horizon",
    .look_short_fmt = LV_SYMBOL_EYE_OPEN " %s %d\xC2\xB0",
    .cpa_fmt = "flyover in ~%d min (%.1f km)",
    .tab_net = "Network", .tab_place = "Location", .tab_filters = "Filters",
    .tab_integr = "Integrations", .tab_system = "System",
    .cpa_lbl = "Flyover alerts (CPA)",
    .amb_idle_lbl = "Idle screen after (min, 0=off)",
    .night_lbl = "Night mode", .night_from = "From (HH:MM)", .night_to = "To (HH:MM)",
    .lbl_ntfy = "ntfy.sh topic", .lbl_mqtt = "MQTT broker (Home Assistant)",
    .lbl_fa = "FlightAware API key", .lbl_watch = "Watchlist (e.g. SP-LR,RCH,A388)",
    .lbl_webhook = "Webhook URL", .lbl_ladsb = "Local receiver aircraft.json URL",
    .ladsb_use_lbl = "Use local receiver",
    .hint_ntfy = "Push to your phone: install the ntfy app and subscribe to this topic",
    .hint_mqtt = "mqtt://user:pass@host:1883, sensors auto-appear in Home Assistant",
    .hint_fa = "Billed per call: flight numbers for the selected/nearest airliner",
    .hint_webhook = "POSTs alert JSON to this URL (Node-RED, n8n, Discord bridge)",
    .lbl_webpass = "Web panel password (empty = open)",
    .cat_word = "Cat.",
    .sec_classes = "AIRCRAFT CLASSES",
    .cls_names = { "Airliner", "Light", "Helicopter", "Military", "Other" },
    .sec_layers = "LAYERS AND EXTRA OBJECTS",
    .rain_lbl = "Rain radar (RainViewer)",
    .route_lbl = "Route on list and radar",
    .bright_lbl = "Brightness", .clk12_lbl = "12-hour clock (AM/PM)",
    .brightctl_lbl = "Brightness control (experimental)",
    .map_light_lbl = "Brighter map tiles",
    .retro_map_lbl = "Map on retro radar",
    .smooth_motion_lbl = "Smooth motion (~8s delay)",
    .trails_lbl = "Aircraft trails",
    .wide_traffic_lbl = "Traffic on the whole map",
    .map_airports_lbl = "Airport tags on maps",
    .sat_lbl = "Satellites you can see",
    .asp_web_lbl = "Airspace on web panel map",
    .asp_amb_lbl = "Airspace on screensaver",
    .aurora_lbl = "Aurora alerts (Kp)",
    .sat_more = "more",
    .sat_prefix = "Satellite", .rocket_stage = "rocket stage",
    .wind_aloft_fmt = "Wind FL340 %03d\xC2\xB0/%d kt",
    .lbl_apl = "airplanes.live API key",
    .hint_apl = "For feeders; adds a third aircraft source",
    .wake_display_lbl = "Wake-up display",
    .wake_radius_lbl = "Wake radius",
    .airspace_lbl = "Airspace zones (openAIP)",
    .iss_lbl = "ISS on the radar",
    .sonde_lbl = "Weather balloons (SondeHub)",
    .taf_lbl = "TAF airport forecast",
    .lbl_oaip = "openAIP API key",
    .hint_oaip = "Free key at openaip.net, needed for airspace zones",
    .sec_maptiles = "MAP TILES",
    .lbl_carto = "CARTO basemaps key",
    .hint_carto = "Optional, free at carto.com/basemaps/apikey; blank = OpenStreetMap with the built-in dark style",
    .lbl_tileurl = "Custom tile URL template",
    .hint_tileurl = "Any {z}/{x}/{y} PNG tile server, overrides both",
    .sec_notify = "NOTIFICATIONS", .sec_datasrc = "DATA SOURCES", .sec_smart = "SMART HOME",
    .sec_family = "FAMILY MESSAGES (ISOMS AIRLINE)",
    .lbl_tgtoken = "Telegram bot token", .lbl_tgsenders = "Approved senders",
    .lbl_isoms_from = "Isoms International (lat, lon)",
    .hint_tgtoken = "From @BotFather in Telegram. Empty = no messages",
    .hint_tgsenders = "ID=Name, separated by commas. The bot tells everyone their ID",
    .hint_isoms_from = "Where the flights start. Empty = a made-up place to the east",
    .units_lbl = "Units", .units_opts = "Aviation (ft, kt, \u00b0C)\nAviation (ft, kt, \u00b0F)\nMetric (m, km/h, \u00b0C)",
    .metar_lbl = "METAR", .metar_opts = "Raw\nDecoded",
    .follow_lbl = "Auto-cycle through flights",
    .mtr_wind = "wind", .mtr_gust = "gusts", .mtr_calm = "calm",
    .mtr_vis = "vis", .mtr_cavok = "vis >10 km, no clouds",
    .wifi_no_ap = "network not found - 2.4 GHz? in range?",
    .wifi_badpass = "check the password",
    .night_auto_lbl = "Auto (sunset to sunrise)",
    .amb_style_lbl = "Screensaver style",
    .amb_style_opts = "Sky map\nRetro radar",
    .idle_mode_lbl = "Family photos on the idle screen",
    .idle_mode_opts = "Off, map only\nPhotos only\nPhotos left, map right\nIn turns",
    .amb_loading = "loading map...",
    .apr_fmt = "landing %s ~%d min",
    .lbl_fltapt = "Airport only (ICAO/IATA)",
    .lbl_altmin = "Alt from (ft)", .lbl_altmax = "Alt to (ft)",
    .sec_traffic = "TRAFFIC", .sec_watch = "WATCHLIST", .sec_alerts = "FLYOVER ALERTS",
    .sec_look = "APPEARANCE", .sec_screen = "SCREEN",
    .sec_webpanel = "WEB PANEL", .sec_updates = "UPDATES",
    .cpa_scope_opts = "Interesting only\nAll aircraft",
    .apt_mode_opts = "Show only\nHide",
    .arr_fmt = "arrival ~%s local time",
    .hint_ladsb = "Your own dump1090/readsb receiver instead of the internet APIs",
    .avg_word = "avg", .best_word = "best",
    .stats_title = "Session statistics",
    .st_hourly = "NEW AIRCRAFT PER HOUR",
    .st_top_airlines = "TOP AIRLINES",
    .st_unique = "AIRCRAFT",
    .st_fastest = "FASTEST", .st_farthest = "FARTHEST", .st_highest = "HIGHEST",
    .wx_clear = "Clear", .wx_partly = "Partly cloudy", .wx_overcast = "Overcast",
    .wx_fog = "Fog", .wx_drizzle = "Drizzle", .wx_rain = "Rain",
    .wx_snow = "Snow", .wx_showers = "Showers", .wx_thunder = "Thunderstorm",
    .pin_near_lbl = "Always show nearest",
    .amb_sched_lbl = "Screensaver only between",
    .lmerge_lbl = "Plus internet sources",
    .track_fmt = LV_SYMBOL_GPS " Tracking %.11s | %d km away",
    .track_wait_fmt = "%.11s not in the air yet | %d ac",
    .track_lbl = "Track a flight (callsign/reg)",
    .track_on_lbl = "Track mode",
    .view_lbl = "Window view only",
    .view_from_lbl = "From (\u00b0)", .view_to_lbl = "To (\u00b0)", .view_elev_lbl = "Min. elev.",
    .amb_lbl_lbl = "Labels on the sky screensaver",
    .fa_limit_lbl = "Calls/month",
    .views_lbl = "Views in the header button cycle",
    .view_names = { "Details", "Route map", "Radar", "Stats", "Retro" },
};

const lang_t *L(void)
{
    return &k_texts;
}

const char *lang_weather_desc(int code)
{
    const lang_t *l = L();
    if (code == 0) return l->wx_clear;
    if (code <= 2) return l->wx_partly;
    if (code == 3) return l->wx_overcast;
    if (code == 45 || code == 48) return l->wx_fog;
    if (code >= 51 && code <= 57) return l->wx_drizzle;
    if (code >= 61 && code <= 67) return l->wx_rain;
    if (code >= 71 && code <= 77) return l->wx_snow;
    if (code >= 80 && code <= 82) return l->wx_showers;
    if (code == 85 || code == 86) return l->wx_snow;
    if (code >= 95) return l->wx_thunder;
    return l->wx_overcast;
}

const char *lang_compass(int deg)
{
    static const char *dirs[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    return dirs[((deg % 360) + 382) / 45 % 8];
}

/* METAR weather-group tokens. Order matters: prefixes first. */
const char *lang_metar_wx(const char *code)
{
    static const struct { const char *c, *word; } k[] = {
        { "TS", "thunderstorm" },
        { "SH", "showers" },
        { "FZ", "freezing" },
        { "RA", "rain" },
        { "DZ", "drizzle" },
        { "SN", "snow" },
        { "GR", "hail" },
        { "GS", "small hail" },
        { "FG", "fog" },
        { "BR", "mist" },
        { "HZ", "haze" },
        { "FU", "smoke" },
        { "VC", "nearby" },
    };
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        if (strncmp(code, k[i].c, 2) == 0) {
            return k[i].word;
        }
    }
    return NULL;
}
