// Simple video player (GStreamer playbin)
// ----------------------------------------
// A GStreamer "pipeline" is a chain of elements. Data flows through it:
//   source -> demuxer -> decoder -> sink (screen / speakers)
// playbin is a ready-made pipeline that picks those elements for you based
// on the media type, which is why this player is short. The same playbin
// plays a local MP4 file and an HLS (.m3u8) or DASH (.mpd) stream; for a
// stream it internally uses a demuxer element (hlsdemux / dashdemux) that
// downloads segments listed in the playlist/manifest and feeds them to the
// decoders, adapting quality to network speed.
//
// Controls (type a command, press Enter):
//   play | resume     start or resume playback
//   pause             pause playback
//   seek <seconds>    jump to a position, e.g. "seek 5"
//   pos               print current position and duration
//   quit              stop and exit
//
// Options:
//   --headless        use fakesink for video and audio (no window/sound),
//                     useful for testing on a machine without a display
//   --scripted        run an automatic sequence: play, pause, seek,
//                     resume, report position, quit (used for testing)
//
// The player logs: startup time (PLAYING request -> pipeline PLAYING),
// buffering percent messages, end-of-stream and errors.

#include <gst/gst.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

struct Player {
    GstElement* playbin = nullptr;
    GMainLoop* loop = nullptr;
    std::chrono::steady_clock::time_point play_requested;
    bool startup_logged = false;
    bool scripted = false;
};

double seconds_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

void print_position(Player* p, const char* label) {
    gint64 pos = -1, dur = -1;
    gst_element_query_position(p->playbin, GST_FORMAT_TIME, &pos);
    gst_element_query_duration(p->playbin, GST_FORMAT_TIME, &dur);
    std::printf("[%s] position=%.3fs duration=%.3fs\n", label,
                pos >= 0 ? pos / 1e9 : -1.0, dur >= 0 ? dur / 1e9 : -1.0);
    std::fflush(stdout);
}

void do_play(Player* p) {
    p->play_requested = std::chrono::steady_clock::now();
    gst_element_set_state(p->playbin, GST_STATE_PLAYING);
    std::printf("[cmd] play\n");
    std::fflush(stdout);
}

void do_pause(Player* p) {
    gst_element_set_state(p->playbin, GST_STATE_PAUSED);
    std::printf("[cmd] pause\n");
    print_position(p, "paused");
}

void do_seek(Player* p, double seconds) {
    // A flushing seek throws away queued data and jumps to the new spot.
    gboolean ok = gst_element_seek_simple(
        p->playbin, GST_FORMAT_TIME,
        (GstSeekFlags)(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT),
        (gint64)(seconds * GST_SECOND));
    std::printf("[cmd] seek %.3fs -> %s\n", seconds, ok ? "ok" : "FAILED");
    std::fflush(stdout);
}

// Messages from the pipeline arrive on the "bus". This callback logs the
// interesting ones: buffering, state changes, EOS and errors.
gboolean bus_callback(GstBus* /*bus*/, GstMessage* msg, gpointer data) {
    Player* p = static_cast<Player*>(data);
    switch (GST_MESSAGE_TYPE(msg)) {
        case GST_MESSAGE_BUFFERING: {
            gint percent = 0;
            gst_message_parse_buffering(msg, &percent);
            std::printf("[buffering] %d%%\n", percent);
            std::fflush(stdout);
            break;
        }
        case GST_MESSAGE_STATE_CHANGED: {
            if (GST_MESSAGE_SRC(msg) == GST_OBJECT(p->playbin)) {
                GstState old_s, new_s, pending;
                gst_message_parse_state_changed(msg, &old_s, &new_s, &pending);
                std::printf("[state] %s -> %s\n",
                            gst_element_state_get_name(old_s),
                            gst_element_state_get_name(new_s));
                if (new_s == GST_STATE_PLAYING && !p->startup_logged) {
                    p->startup_logged = true;
                    std::printf("[startup] first PLAYING after %.3fs\n",
                                seconds_since(p->play_requested));
                    print_position(p, "playing");
                }
                std::fflush(stdout);
            }
            break;
        }
        case GST_MESSAGE_EOS:
            std::printf("[eos] end of stream\n");
            print_position(p, "eos");
            g_main_loop_quit(p->loop);
            break;
        case GST_MESSAGE_ERROR: {
            GError* err = nullptr;
            gchar* debug = nullptr;
            gst_message_parse_error(msg, &err, &debug);
            std::printf("[error] %s (%s)\n", err ? err->message : "?",
                        debug ? debug : "");
            std::fflush(stdout);
            if (err) g_error_free(err);
            g_free(debug);
            g_main_loop_quit(p->loop);
            break;
        }
        default:
            break;
    }
    return TRUE;
}

// Read one line of keyboard input and run it as a command.
gboolean stdin_callback(GIOChannel* channel, GIOCondition cond, gpointer data) {
    Player* p = static_cast<Player*>(data);
    if (cond & (G_IO_HUP | G_IO_ERR)) return FALSE;
    gchar* line = nullptr;
    gsize len = 0;
    if (g_io_channel_read_line(channel, &line, &len, nullptr, nullptr) != G_IO_STATUS_NORMAL)
        return TRUE;
    std::string cmd(line ? line : "");
    g_free(line);
    while (!cmd.empty() && (cmd.back() == '\n' || cmd.back() == '\r' || cmd.back() == ' '))
        cmd.pop_back();

    if (cmd == "play" || cmd == "resume" || cmd == "p") do_play(p);
    else if (cmd == "pause") do_pause(p);
    else if (cmd.rfind("seek", 0) == 0) do_seek(p, std::atof(cmd.c_str() + 4));
    else if (cmd == "pos") print_position(p, "pos");
    else if (cmd == "quit" || cmd == "q") g_main_loop_quit(p->loop);
    else if (!cmd.empty())
        std::printf("commands: play, pause, seek <seconds>, pos, quit\n");
    std::fflush(stdout);
    return TRUE;
}

// Scripted test sequence, scheduled with timers on the main loop.
gboolean script_pause(gpointer data) { do_pause(static_cast<Player*>(data)); return FALSE; }
gboolean script_seek(gpointer data) { do_seek(static_cast<Player*>(data), 5.0); return FALSE; }
gboolean script_resume(gpointer data) { do_play(static_cast<Player*>(data)); return FALSE; }
gboolean script_finish(gpointer data) {
    Player* p = static_cast<Player*>(data);
    print_position(p, "scripted-end");
    std::printf("[scripted] done, quitting\n");
    g_main_loop_quit(p->loop);
    return FALSE;
}

void usage(const char* prog) {
    std::printf("Usage: %s [--headless] [--scripted] <file-or-url>\n"
                "  file-or-url: local media file, or http(s) HLS .m3u8 / DASH .mpd URL\n",
                prog);
}

}  // namespace

int main(int argc, char** argv) {
    gst_init(&argc, &argv);

    bool headless = false;
    bool scripted = false;
    std::string target;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--headless") headless = true;
        else if (a == "--scripted") scripted = true;
        else if (a == "--help" || a == "-h") { usage(argv[0]); return 0; }
        else target = a;
    }
    if (target.empty()) { usage(argv[0]); return 2; }

    // playbin wants a URI. Convert a plain file path to a file:// URI;
    // http(s) URLs (HLS/DASH) are passed through unchanged.
    std::string uri;
    if (target.find("://") != std::string::npos) {
        uri = target;
    } else {
        gchar* file_uri = gst_filename_to_uri(target.c_str(), nullptr);
        if (!file_uri) {
            std::fprintf(stderr, "Cannot make URI from path: %s\n", target.c_str());
            return 2;
        }
        uri = file_uri;
        g_free(file_uri);
    }

    Player player;
    player.scripted = scripted;
    // playbin3 is the newer playbin; the adaptive demuxers used for
    // HLS/DASH (hlsdemux2 / dashdemux2) need its streams-aware context.
    // Fall back to the classic playbin on older GStreamer installs.
    player.playbin = gst_element_factory_make("playbin3", "player");
    if (!player.playbin)
        player.playbin = gst_element_factory_make("playbin", "player");
    if (!player.playbin) {
        std::fprintf(stderr, "playbin element not available (install GStreamer plugins)\n");
        return 1;
    }
    g_object_set(player.playbin, "uri", uri.c_str(), nullptr);

    if (headless) {
        // fakesink discards decoded frames/samples: full decode pipeline,
        // no window or sound card needed.
        GstElement* vsink = gst_element_factory_make("fakesink", "vsink");
        GstElement* asink = gst_element_factory_make("fakesink", "asink");
        g_object_set(vsink, "sync", TRUE, nullptr);
        g_object_set(asink, "sync", TRUE, nullptr);
        g_object_set(player.playbin, "video-sink", vsink, "audio-sink", asink, nullptr);
    }

    player.loop = g_main_loop_new(nullptr, FALSE);
    GstBus* bus = gst_element_get_bus(player.playbin);
    gst_bus_add_watch(bus, bus_callback, &player);
    gst_object_unref(bus);

    if (!scripted) {
        GIOChannel* stdin_channel = g_io_channel_unix_new(0);
        g_io_add_watch(stdin_channel, G_IO_IN, stdin_callback, &player);
        std::printf("commands: play, pause, seek <seconds>, pos, quit\n");
    } else {
        g_timeout_add(2000, script_pause, &player);
        g_timeout_add(3000, script_seek, &player);
        g_timeout_add(4000, script_resume, &player);
        g_timeout_add(6500, script_finish, &player);
    }

    std::printf("[open] %s%s\n", uri.c_str(), headless ? " (headless fakesink)" : "");
    do_play(&player);
    g_main_loop_run(player.loop);

    gst_element_set_state(player.playbin, GST_STATE_NULL);
    gst_object_unref(player.playbin);
    g_main_loop_unref(player.loop);
    std::printf("[exit] clean shutdown\n");
    return 0;
}
