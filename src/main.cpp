/*
 * 1337CMC - by 1337Games
 * Cross-platform Dear ImGui (GLFW + OpenGL3) application for Windows, Linux, and macOS.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#define GLFW_INCLUDE_NONE
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif
#include <GLFW/glfw3.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include "i18n.h"
#include "platform.h"

static const char *APP_TITLE = "1337CMC";
static const int MAX_CLIPS = 64;

enum { ST_WAIT = 0, ST_WORK = 1, ST_OK = 2, ST_OPT = 3, ST_ERR = 4 };

struct Level {
    int str_id;
    int img_side, img_q;
    int vid_side, crf, maxrate, abr, abr_mono;
    const char *preset;
};

static const Level LEVELS[] = {
    { S_LVL_LIGHT,    2048, 4, 1920, 23, 4500, 128, 96, "medium" },
    { S_LVL_MEDIUM,   1600, 6, 1280, 26, 2200,  96, 64, "slow"   },
    { S_LVL_HIGH,     1280, 9,  854, 30, 1000,  64, 48, "slow"   },
    { S_LVL_WHATSAPP, 1600, 6, 1280, 28, 1800,  96, 64, "slow"   },
    { S_LVL_TELEGRAM, 2560, 4, 1920, 24, 3500, 128, 96, "slow"   },
};
static const int NUM_LEVELS = (int)(sizeof(LEVELS) / sizeof(LEVELS[0]));
static const int DEFAULT_LEVEL = 3; /* WhatsApp */

struct Clip { double start = 0, end = 0; };

struct CompItem {
    std::string path;
    std::string status;
    std::string beforeSz;
    std::string afterSz;
    int statusKind = ST_WAIT;
    bool isVideo = false;
    bool hasCrop = false;
    double fx = 0, fy = 0, fw = 0, fh = 0;
};

struct MergeItem {
    std::string path;
    double dur = 0;
    int w = 0, h = 0, hdr = 0, ach = -1;
    long long sz = 0;
};

struct PreviewTex {
    GLuint id = 0;
    int w = 0, h = 0;
    GLenum fmt = GL_RGBA;
    void clear() {
        if (id) { glDeleteTextures(1, &id); id = 0; }
        w = h = 0;
    }
    void upload_rgb24(const unsigned char *rgb, int iw, int ih) {
        if (!rgb || iw <= 0 || ih <= 0) return;
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        if (!id || w != iw || h != ih || fmt != GL_RGB) {
            clear();
            glGenTextures(1, &id);
            glBindTexture(GL_TEXTURE_2D, id);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, iw, ih, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb);
            w = iw; h = ih; fmt = GL_RGB;
        } else {
            glBindTexture(GL_TEXTURE_2D, id);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, iw, ih, GL_RGB, GL_UNSIGNED_BYTE, rgb);
        }
    }
    bool load_file(const std::string &path) {
        int iw = 0, ih = 0, comp = 0;
        unsigned char *data = nullptr;
#ifdef _WIN32
        FILE *fp = _wfopen(utf8_to_wide(path).c_str(), L"rb");
        if (fp) { data = stbi_load_from_file(fp, &iw, &ih, &comp, 4); fclose(fp); }
#else
        data = stbi_load(path.c_str(), &iw, &ih, &comp, 4);
#endif
        if (!data) return false;
        clear();
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, iw, ih, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        stbi_image_free(data);
        w = iw; h = ih; fmt = GL_RGBA;
        return true;
    }
};

/* Global App State */
static GLFWwindow *g_win = nullptr;
static ImFont *g_font_ui = nullptr;
static ImFont *g_font_title = nullptr;
static ImFont *g_font_small = nullptr;
static std::string g_ffmpeg = "ffmpeg", g_ffprobe = "ffprobe";
static bool g_has_ffmpeg = false;

static int g_tab = 0;
static std::mutex g_mtx;
static std::atomic<bool> g_busy{false};
static std::thread g_worker;
static float g_prog = 0.0f;
static std::string g_status;
static std::string g_notice;

/* Tab 0: Compress */
static std::vector<CompItem> g_comp_items;
static int g_comp_sel = -1;
static int g_comp_level = DEFAULT_LEVEL;
static char g_comp_out[512] = "";

/* Crop modal for Tab 0 */
static bool g_crop_open = false;
static int g_crop_idx = -1;
static PreviewTex g_crop_tex;
static bool g_crop_has = false;
static double g_crop_fx = 0, g_crop_fy = 0, g_crop_fw = 0, g_crop_fh = 0;
static bool g_crop_drag = false;
static ImVec2 g_crop_anchor = {};

/* Tab 1: Create Clips (Cutter) */
static struct {
    std::string path;
    bool loaded = false, isVideo = false, hasAudio = false, hasCrop = false, fastCopy = false;
    int splitMode = 0, level = DEFAULT_LEVEL;
    char outdir[512] = "";
    double dur = 0, pos = 0;
    double fx = 0, fy = 0, fw = 0, fh = 0;
    std::vector<Clip> clips;
    int selClip = -1;
    bool hasPend = false;
    double pendStart = 0;
    PreviewTex tex;
    bool dragCrop = false;
    ImVec2 cropAnchor = {};
    bool pendingSeekLoad = false;
    double seekChangedAt = 0;
} K;

/* Real-time Video + Audio Playback Engine for Tab 1 */
struct VideoPlayer {
    static constexpr int SR = 48000;
    static constexpr int CH = 2;
    static constexpr size_t RING_SAMPLES = SR * CH * 2; /* 2 seconds stereo */

    std::atomic<bool> playing{false};
    std::atomic<bool> stopReq{false};
    std::atomic<bool> ended{false};
    std::atomic<bool> muted{false};
    std::atomic<bool> audioEof{false};
    std::atomic<uint64_t> audioFramesPlayed{0};
    bool audioActive = false;

    ma_device audioDev = {};
    bool audioDevInit = false;
    std::mutex aMtx;
    std::vector<int16_t> aRing;
    size_t aRead = 0, aWrite = 0, aCount = 0;

    std::mutex vMtx;
    std::vector<unsigned char> vFrame;
    int vw = 0, vh = 0;
    bool vReady = false;
    double curPos = 0;

    PlatPipe vPipe, aPipe;
    std::thread vThread, aThread;

    static void audio_cb(ma_device *dev, void *pOut, const void *, ma_uint32 frameCount) {
        auto *self = (VideoPlayer *)dev->pUserData;
        int16_t *out = (int16_t *)pOut;
        size_t need = (size_t)frameCount * CH;
        size_t got = 0;
        {
            std::lock_guard<std::mutex> lk(self->aMtx);
            got = std::min(need, self->aCount);
            for (size_t i = 0; i < got; i++) {
                out[i] = self->aRing[self->aRead];
                self->aRead = (self->aRead + 1) % RING_SAMPLES;
            }
            self->aCount -= got;
        }
        if (got < need) std::memset(out + got, 0, (need - got) * sizeof(int16_t));
        if (self->muted.load()) std::memset(out, 0, need * sizeof(int16_t));
        if (got > 0) self->audioFramesPlayed.fetch_add(got / CH);
    }

    void stop() {
        if (!playing.load() && !vThread.joinable() && !aThread.joinable() && !audioDevInit) return;
        stopReq.store(true);
        vPipe.terminate();
        aPipe.terminate();
        if (audioDevInit) {
            ma_device_stop(&audioDev);
            ma_device_uninit(&audioDev);
            audioDevInit = false;
        }
        if (vThread.joinable()) vThread.join();
        if (aThread.joinable()) aThread.join();
        vPipe.close_handles();
        aPipe.close_handles();
        audioActive = false;
        playing.store(false);
        ended.store(false);
    }

    void start(const std::string &path, double startPos, double dur, int refW, int refH, bool hasAudio) {
        stop();
        if (!g_has_ffmpeg || path.empty()) return;
        if (startPos >= dur - 0.15) startPos = 0.0;

        /* Fit preview resolution within 640x360 keeping aspect ratio (even dims) */
        int sw = refW > 0 ? refW : 640, sh = refH > 0 ? refH : 360;
        double sc = std::min(640.0 / sw, 360.0 / sh);
        if (sc > 1.0) sc = 1.0;
        vw = std::max(64, ((int)(sw * sc) / 2) * 2);
        vh = std::max(64, ((int)(sh * sc) / 2) * 2);

        stopReq.store(false);
        ended.store(false);
        audioEof.store(false);
        audioFramesPlayed.store(0);
        curPos = startPos;
        vReady = false;
        vFrame.assign((size_t)vw * vh * 3, 0);

        audioActive = false;
        if (hasAudio) {
            aRing.assign(RING_SAMPLES, 0);
            aRead = aWrite = aCount = 0;
            char ssBuf[32]; std::snprintf(ssBuf, sizeof ssBuf, "%.3f", startPos);
            if (aPipe.open({g_ffmpeg, "-hide_banner", "-loglevel", "error",
                            "-ss", ssBuf, "-i", path, "-vn",
                            "-f", "s16le", "-ac", "2", "-ar", "48000", "pipe:1"})) {
                ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
                cfg.playback.format = ma_format_s16;
                cfg.playback.channels = CH;
                cfg.sampleRate = SR;
                cfg.dataCallback = audio_cb;
                cfg.pUserData = this;
                if (ma_device_init(nullptr, &cfg, &audioDev) == MA_SUCCESS) {
                    audioDevInit = true;
                    if (ma_device_start(&audioDev) == MA_SUCCESS) {
                        audioActive = true;
                        aThread = std::thread([this]() {
                            int16_t chunk[2048];
                            while (!stopReq.load()) {
                                {
                                    std::lock_guard<std::mutex> lk(aMtx);
                                    if (aCount > RING_SAMPLES * 3 / 4) {
                                        /* wait for audio buffer to drain */
                                        goto wait_a;
                                    }
                                }
                                {
                                    size_t n = aPipe.read_exact(chunk, sizeof chunk);
                                    if (n < 4) break;
                                    size_t ns = n / sizeof(int16_t);
                                    std::lock_guard<std::mutex> lk(aMtx);
                                    size_t space = RING_SAMPLES - aCount;
                                    size_t put = std::min(ns, space);
                                    for (size_t i = 0; i < put; i++) {
                                        aRing[aWrite] = chunk[i];
                                        aWrite = (aWrite + 1) % RING_SAMPLES;
                                    }
                                    aCount += put;
                                    if (n < sizeof chunk) break;
                                    continue;
                                }
                            wait_a:
                                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                            }
                            audioEof.store(true);
                        });
                    } else {
                        ma_device_uninit(&audioDev);
                        audioDevInit = false;
                        aPipe.terminate();
                        aPipe.close_handles();
                    }
                } else {
                    aPipe.terminate();
                    aPipe.close_handles();
                }
            }
        }

        char ssBuf[32], vfBuf[256];
        std::snprintf(ssBuf, sizeof ssBuf, "%.3f", startPos);
        std::snprintf(vfBuf, sizeof vfBuf,
            "scale=%d:%d:force_original_aspect_ratio=decrease,pad=%d:%d:(ow-iw)/2:(oh-ih)/2:black,fps=30",
            vw, vh, vw, vh);
        if (!vPipe.open({g_ffmpeg, "-hide_banner", "-loglevel", "error",
                         "-ss", ssBuf, "-i", path, "-an",
                         "-vf", vfBuf, "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"})) {
            stop();
            return;
        }

        playing.store(true);
        bool useAudioClock = audioActive;
        int fW = vw, fH = vh;
        vThread = std::thread([this, startPos, dur, fW, fH, useAudioClock]() {
            const size_t frameBytes = (size_t)fW * fH * 3;
            std::vector<unsigned char> tmp(frameBytes);
            auto t0 = std::chrono::steady_clock::now();
            bool clockStarted = false;
            uint64_t frameIdx = 0;

            while (!stopReq.load()) {
                size_t got = vPipe.read_exact(tmp.data(), frameBytes);
                if (got < frameBytes) break;
                if (!clockStarted) { t0 = std::chrono::steady_clock::now(); clockStarted = true; }

                double target = (double)frameIdx / 30.0;
                while (!stopReq.load()) {
                    double elapsed = 0.0;
                    auto now = std::chrono::steady_clock::now();
                    uint64_t af = audioFramesPlayed.load();
                    if (useAudioClock && af > 0 && !audioEof.load()) {
                        elapsed = (double)af / (double)SR;
                        t0 = now - std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                       std::chrono::duration<double>(elapsed));
                    } else {
                        elapsed = std::chrono::duration<double>(now - t0).count();
                    }
                    double diff = target - elapsed;
                    if (diff <= 0.004) break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(diff > 0.015 ? 8 : 3));
                }
                if (stopReq.load()) break;
                {
                    std::lock_guard<std::mutex> lk(vMtx);
                    std::swap(vFrame, tmp);
                    vReady = true;
                    curPos = std::min(dur, startPos + target);
                }
                frameIdx++;
            }
            if (!stopReq.load()) ended.store(true);
        });
    }

    void poll_frame(PreviewTex &tex, double &outPos) {
        if (!playing.load()) return;
        std::vector<unsigned char> upload;
        int uw = 0, uh = 0;
        {
            std::lock_guard<std::mutex> lk(vMtx);
            if (vReady) {
                upload = vFrame;
                uw = vw; uh = vh;
                outPos = curPos;
                vReady = false;
            }
        }
        if (!upload.empty()) tex.upload_rgb24(upload.data(), uw, uh);
        if (ended.load()) stop();
    }
};
static VideoPlayer P;

/* Tab 2: Merge */
static std::vector<MergeItem> g_merge_items;
static int g_merge_sel = -1;
static int g_merge_level = DEFAULT_LEVEL;
static bool g_merge_fast = false;
static char g_merge_out[512] = "";

/* ---------- String & Media Helpers ---------- */
static std::string to_lower_ascii(std::string s) {
    for (char &c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}
static bool is_img_ext(const std::string &p) {
    auto dot = p.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string e = to_lower_ascii(p.substr(dot));
    return e == ".jpg" || e == ".jpeg" || e == ".png" || e == ".bmp" || e == ".webp" || e == ".tif" || e == ".tiff";
}
static bool is_vid_ext(const std::string &p) {
    auto dot = p.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string e = to_lower_ascii(p.substr(dot));
    return e == ".mp4" || e == ".mov" || e == ".mkv" || e == ".avi" || e == ".wmv" || e == ".webm" || e == ".3gp" || e == ".m4v" || e == ".flv";
}
static std::string fmt_size(long long b) {
    if (b < 0) return "";
    char buf[64];
    if (b >= 1048576) std::snprintf(buf, sizeof buf, "%.2f MB", b / 1048576.0);
    else std::snprintf(buf, sizeof buf, "%.0f KB", b / 1024.0);
    return buf;
}
static std::string fmt_time(double s) {
    if (s < 0) s = 0;
    int h = (int)(s / 3600), m = ((int)s % 3600) / 60;
    double sec = s - h * 3600 - m * 60;
    char buf[48];
    if (h) std::snprintf(buf, sizeof buf, "%d:%02d:%04.1f", h, m, sec);
    else   std::snprintf(buf, sizeof buf, "%d:%04.1f", m, sec);
    return buf;
}
static std::string fmt_str(const char *fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return buf;
}
static std::string base_name(const std::string &p) {
    size_t pos = p.find_last_of("\\/");
    return pos == std::string::npos ? p : p.substr(pos + 1);
}
static std::string make_out_suffix(const std::string &in, const std::string &outdir, const std::string &suffix, const std::string &ext) {
    size_t sl = in.find_last_of("\\/");
    std::string dir = (sl == std::string::npos) ? "." : in.substr(0, sl);
    std::string name = (sl == std::string::npos) ? in : in.substr(sl + 1);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name = name.substr(0, dot);
    if (!outdir.empty()) { dir = outdir; plat_mkdir(dir); }
#ifdef _WIN32
    return dir + "\\" + name + suffix + ext;
#else
    return dir + "/" + name + suffix + ext;
#endif
}
static std::string make_copy_dest(const std::string &in, const std::string &outdir) {
    plat_mkdir(outdir);
#ifdef _WIN32
    return outdir + "\\" + base_name(in);
#else
    return outdir + "/" + base_name(in);
#endif
}
static void write_concat_entry(FILE *fp, const std::string &p) {
    std::fputs("file '", fp);
    for (char c : p) {
        if (c == '\\') std::fputc('/', fp);
        else if (c == '\'') std::fputs("'\\''", fp);
        else std::fputc(c, fp);
    }
    std::fputs("'\n", fp);
}
static std::string hdr_filter(int hdr) {
    if (hdr == 1)
        return "zscale=tin=smpte2084:pin=bt2020:min=bt2020nc:t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,tonemap=tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv,";
    if (hdr == 2)
        return "zscale=tin=arib-std-b67:pin=bt2020:min=bt2020nc:t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,tonemap=tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv,";
    return "";
}
static std::string crop_filter(bool hasCrop, double fx, double fy, double fw, double fh) {
    if (!hasCrop) return "";
    return fmt_str("crop=w=max(2\\,trunc(iw*%.5f/2)*2):h=max(2\\,trunc(ih*%.5f/2)*2):x=trunc(iw*%.5f/2)*2:y=trunc(ih*%.5f/2)*2,",
                   fw, fh, fx, fy);
}

static void probe_media(const std::string &path, double *dur, int *w, int *h, int *hdr, int *ach) {
    if (dur) *dur = 0;
    if (w) *w = 0;
    if (h) *h = 0;
    if (hdr) *hdr = 0;
    if (ach) *ach = -1;
    std::string out = plat_capture_args({
        g_ffprobe, "-v", "error",
        "-show_entries", "format=duration:stream=codec_type,width,height,color_transfer,channels",
        "-of", "default=nw=1", path
    });
    if (out.empty()) return;
    int in_vid = 0, in_aud = 0, got_vid = 0, got_aud = 0;
    if (ach) *ach = 0;
    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line == "codec_type=video") { in_vid = !got_vid; in_aud = 0; got_vid = 1; }
        else if (line == "codec_type=audio") { in_aud = !got_aud; in_vid = 0; got_aud = 1; }
        else if (line.rfind("codec_type=", 0) == 0) { in_vid = 0; in_aud = 0; }
        else if (line.rfind("duration=", 0) == 0 && dur) {
            double d = std::atof(line.c_str() + 9);
            if (d > *dur) *dur = d;
        } else if (in_vid && line.rfind("width=", 0) == 0 && w) *w = std::atoi(line.c_str() + 6);
        else if (in_vid && line.rfind("height=", 0) == 0 && h) *h = std::atoi(line.c_str() + 7);
        else if (in_vid && line.rfind("color_transfer=", 0) == 0 && hdr) {
            std::string tr = line.substr(15);
            if (tr == "smpte2084") *hdr = 1;
            else if (tr == "arib-std-b67") *hdr = 2;
        } else if (in_aud && line.rfind("channels=", 0) == 0 && ach) *ach = std::atoi(line.c_str() + 9);
    }
}

/* ---------- FFmpeg Pipelines ---------- */
static int encode_video_single(const std::string &in, const std::string &out, const Level &L,
                               const std::string &crop, int hdr, int ach, double s, double dur) {
    auto build = [&](bool useHdr) {
        std::vector<std::string> a = {g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y"};
        if (s > 0.01) { a.push_back("-ss"); a.push_back(fmt_str("%.3f", s)); }
        a.push_back("-i"); a.push_back(in);
        if (dur > 0.01) { a.push_back("-t"); a.push_back(fmt_str("%.3f", dur)); }
        a.push_back("-map"); a.push_back("0:v:0");
        if (ach == 0) { a.push_back("-an"); }
        else {
            a.push_back("-map"); a.push_back("0:a:0?");
            a.push_back("-c:a"); a.push_back("aac");
            a.push_back("-b:a"); a.push_back(fmt_str("%dk", ach == 1 ? L.abr_mono : L.abr));
            a.push_back("-ac"); a.push_back(ach == 1 ? "1" : "2");
        }
        a.push_back("-map_metadata"); a.push_back("-1");
        std::string vf = crop + (useHdr ? hdr_filter(hdr) : "") +
            fmt_str("scale=w='min(%d,iw)':h='min(%d,ih)':force_original_aspect_ratio=decrease:force_divisible_by=2:flags=lanczos,fps=fps='min(30,source_fps)',format=yuv420p",
                    L.vid_side, L.vid_side);
        a.push_back("-vf"); a.push_back(vf);
        a.push_back("-c:v"); a.push_back("libx264");
        a.push_back("-preset"); a.push_back(L.preset);
        a.push_back("-crf"); a.push_back(std::to_string(L.crf));
        a.push_back("-maxrate"); a.push_back(fmt_str("%dk", L.maxrate));
        a.push_back("-bufsize"); a.push_back(fmt_str("%dk", L.maxrate * 2));
        a.push_back("-profile:v"); a.push_back("high");
        a.push_back("-level"); a.push_back("4.0");
        a.push_back("-pix_fmt"); a.push_back("yuv420p");
        a.push_back("-movflags"); a.push_back("+faststart");
        a.push_back(out);
        return a;
    };
    int rc = plat_run_args(build(hdr != 0));
    if (rc != 0 && rc != -1 && rc != -2 && hdr != 0) {
        plat_delete_file(out);
        rc = plat_run_args(build(false));
    }
    return rc;
}

static int encode_image_single(const std::string &in, const std::string &out, const Level &L, const std::string &crop) {
    std::string fc = fmt_str(
        "[0:v]%sscale=w='min(%d,iw)':h='min(%d,ih)':force_original_aspect_ratio=decrease:flags=lanczos,"
        "split[a][b];[a]format=rgb24,drawbox=color=white:t=fill[bg];[bg][b]overlay=format=auto,format=yuvj420p",
        crop.c_str(), L.img_side, L.img_side);
    return plat_run_args({
        g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", in,
        "-filter_complex", fc, "-frames:v", "1", "-q:v", std::to_string(L.img_q),
        "-huffman", "optimal", "-map_metadata", "-1", out
    });
}

static bool extract_preview_bmp(const std::string &path, bool isVideo, double pos, int maxW, int maxH, PreviewTex &tex) {
    if (!g_has_ffmpeg) return false;
    std::string tmp = plat_temp_dir();
#ifdef _WIN32
    if (!tmp.empty() && tmp.back() != '\\') tmp.push_back('\\');
#else
    if (!tmp.empty() && tmp.back() != '/') tmp.push_back('/');
#endif
    tmp += "c1337_imgui_prev.bmp";
    plat_delete_file(tmp);
    std::vector<std::string> a = {g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y"};
    if (isVideo) { a.push_back("-ss"); a.push_back(fmt_str("%.3f", pos)); }
    a.push_back("-i"); a.push_back(path);
    a.push_back("-frames:v"); a.push_back("1");
    a.push_back("-vf"); a.push_back(fmt_str("scale=w='min(%d,iw)':h='min(%d,ih)':force_original_aspect_ratio=decrease", maxW, maxH));
    a.push_back("-pix_fmt"); a.push_back("bgr24");
    a.push_back(tmp);
    plat_run_args(a);
    bool ok = tex.load_file(tmp);
    plat_delete_file(tmp);
    return ok;
}

/* ---------- Queue Helpers ---------- */
static void add_comp_file(const std::string &path) {
    bool isV = is_vid_ext(path), isI = is_img_ext(path);
    if (!isV && !isI) return;
    for (const auto &it : g_comp_items) if (it.path == path) return;
    CompItem ci;
    ci.path = path;
    ci.isVideo = isV;
    ci.status = TR(S_ST_WAITING);
    ci.beforeSz = fmt_size(plat_file_size(path));
    g_comp_items.push_back(ci);
}

static void add_comp_path(const std::string &path) {
    try {
        auto fp = fs::u8path(path);
        if (!fs::exists(fp)) return;
        if (!fs::is_directory(fp)) { add_comp_file(path); return; }
        for (const auto &entry : fs::directory_iterator(fp)) {
            if (entry.is_directory()) continue;
            std::string p = entry.path().u8string();
            std::string bn = base_name(p);
            if (bn.find("_1337.") != std::string::npos || bn.find("_wa.") != std::string::npos) continue;
            add_comp_file(p);
        }
    } catch (...) {}
}

static void add_merge_file(const std::string &path) {
    if (!is_vid_ext(path)) return;
    MergeItem mi;
    mi.path = path;
    mi.sz = plat_file_size(path);
    probe_media(path, &mi.dur, &mi.w, &mi.h, &mi.hdr, &mi.ach);
    g_merge_items.push_back(mi);
}

static void open_cutter_file(const std::string &path) {
    bool isV = is_vid_ext(path), isI = is_img_ext(path);
    if (!isV && !isI) return;
    P.stop();
    double dur = 0;
    int ach = -1;
    if (isV) {
        probe_media(path, &dur, nullptr, nullptr, nullptr, &ach);
        if (dur <= 0) { g_notice = TR(S_MSG_NO_DUR); return; }
    }
    K.path = path; K.loaded = true; K.isVideo = isV; K.hasAudio = (ach != 0); K.dur = dur; K.pos = 0;
    K.clips.clear(); K.selClip = -1; K.hasPend = false; K.hasCrop = false; K.pendingSeekLoad = false;
    extract_preview_bmp(K.path, K.isVideo, K.pos, 960, 540, K.tex);
    g_status = TR(S_READY_CUT);
}

static void drop_callback(GLFWwindow *win, int count, const char **paths) {
    (void)win;
    if (g_busy.load()) return;
    for (int i = 0; i < count; i++) {
        std::string p = paths[i];
        if (g_tab == 0) add_comp_path(p);
        else if (g_tab == 1) { open_cutter_file(p); break; }
        else add_merge_file(p);
    }
}

/* ---------- Worker Launchers ---------- */
static void join_worker_if_done() {
    if (!g_busy.load() && g_worker.joinable()) g_worker.join();
}

static void start_compress() {
    if (!g_has_ffmpeg) { g_notice = TR(S_NO_FFMPEG_MSG); return; }
    if (g_comp_items.empty()) { g_notice = TR(S_MSG_ADD_FIRST); return; }
    join_worker_if_done();
    g_cancel_req.store(false);
    g_busy.store(true);
    g_prog = 0.0f;
    g_status = TR(S_ST_COMPRESSING);

    int lvl = g_comp_level;
    std::string outdir = g_comp_out;
    std::vector<CompItem> jobs = g_comp_items;
    for (auto &it : g_comp_items) { it.status = TR(S_ST_WAITING); it.statusKind = ST_WAIT; it.afterSz.clear(); }

    g_worker = std::thread([jobs, lvl, outdir]() {
        const Level &L = LEVELS[lvl];
        long long totA = 0, totB = 0;
        int ok = 0, n = (int)jobs.size();

        for (int i = 0; i < n && !g_cancel_req.load(); i++) {
            {
                std::lock_guard<std::mutex> lk(g_mtx);
                if (i < (int)g_comp_items.size()) {
                    g_comp_items[i].status = TR(S_ST_COMPRESSING);
                    g_comp_items[i].statusKind = ST_WORK;
                }
                g_status = fmt_str(TR(S_ST_COMPRESSING_OF), i + 1, n);
            }
            const auto &j = jobs[i];
            std::string crop = crop_filter(j.hasCrop, j.fx, j.fy, j.fw, j.fh);
            std::string out;
            int rc = -1;
            if (!j.isVideo) {
                out = make_out_suffix(j.path, outdir, "_1337", ".jpg");
                rc = encode_image_single(j.path, out, L, crop);
            } else {
                int hdr = 0, ach = -1;
                probe_media(j.path, nullptr, nullptr, nullptr, &hdr, &ach);
                out = make_out_suffix(j.path, outdir, "_1337", ".mp4");
                rc = encode_video_single(j.path, out, L, crop, hdr, ach, 0, 0);
            }
            long long a = plat_file_size(j.path), b = plat_file_size(out);
            std::string st, bsz = fmt_size(a), asz;
            int sk = ST_ERR;
            if (rc == 0 && b > 0) {
                if (!j.hasCrop && a > 0 && b >= a) {
                    plat_delete_file(out);
                    if (!outdir.empty()) plat_copy_file(j.path, make_copy_dest(j.path, outdir));
                    ok++; totA += a; totB += a;
                    asz = bsz; st = TR(S_ST_ALREADY_OPT); sk = ST_OPT;
                } else {
                    ok++; totA += a; totB += b;
                    asz = fmt_size(b);
                    double diff = a > 0 ? 100.0 * (a - b) / a : 0.0;
                    st = diff >= 0 ? fmt_str(TR(S_ST_DONE_PCT), diff) : fmt_str(TR(S_ST_DONE_PLUS), -diff);
                    sk = ST_OK;
                }
            } else if (rc == -2) {
                plat_delete_file(out); st = TR(S_ST_CANCELED); sk = ST_ERR;
            } else {
                plat_delete_file(out); st = TR(rc == -1 ? S_ST_ERR_FFMPEG : S_ST_ERR_COMP); sk = ST_ERR;
            }
            {
                std::lock_guard<std::mutex> lk(g_mtx);
                if (i < (int)g_comp_items.size()) {
                    g_comp_items[i].status = st;
                    g_comp_items[i].statusKind = sk;
                    g_comp_items[i].beforeSz = bsz;
                    g_comp_items[i].afterSz = asz;
                }
                g_prog = (float)(i + 1) / (float)n;
            }
        }
        int saved = totA > 0 ? (int)(100.0 - 100.0 * totB / totA) : 0;
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            g_status = g_cancel_req.load() ? fmt_str(TR(S_ST_ALL_CANCELED), ok) : fmt_str(TR(S_ST_ALL_DONE), ok, saved);
        }
        g_busy.store(false);
    });
}

static void start_export_clips() {
    P.stop();
    if (!g_has_ffmpeg) { g_notice = TR(S_NO_FFMPEG_MSG); return; }
    if (!K.loaded) { g_notice = TR(S_MSG_OPEN_FIRST); return; }
    if (K.isVideo && K.hasPend && K.dur > K.pendStart + 0.1 && (int)K.clips.size() < MAX_CLIPS) {
        K.clips.push_back({K.pendStart, K.dur});
        K.hasPend = false;
    }
    if (K.isVideo && K.clips.empty() && !K.hasCrop) { g_notice = TR(S_MSG_MARK_ONE); return; }
    if (!K.isVideo && !K.hasCrop) { g_notice = TR(S_MSG_CROP_IMG_FIRST); return; }

    join_worker_if_done();
    g_cancel_req.store(false);
    g_busy.store(true);
    g_prog = 0.0f;
    g_status = TR(S_ST_EXPORTING);

    auto path = K.path; std::string outdir = K.outdir;
    auto clips = K.clips;
    int splitMode = K.splitMode, lvl = K.level;
    bool fastCopy = K.fastCopy, isVideo = K.isVideo, hasCrop = K.hasCrop;
    double fx = K.fx, fy = K.fy, fw = K.fw, fh = K.fh;

    g_worker = std::thread([=]() {
        const Level &L = LEVELS[lvl];
        std::string crop = crop_filter(hasCrop, fx, fy, fw, fh);
        std::string msg;
        int rc = 0;

        if (!isVideo) {
            std::string out = make_out_suffix(path, outdir, "_crop", ".jpg");
            rc = encode_image_single(path, out, L, crop);
            if (rc == 0) msg = fmt_str(TR(S_ST_IMG_SAVED), out.c_str());
        } else {
            int hdr = 0, ach = -1;
            probe_media(path, nullptr, nullptr, nullptr, &hdr, &ach);
            if (!clips.empty() && splitMode == 1) {
                int made = 0;
                for (size_t c = 0; c < clips.size() && !g_cancel_req.load(); c++) {
                    double s = clips[c].start, dur = clips[c].end - s;
                    if (dur <= 0.01) continue;
                    std::string out = make_out_suffix(path, outdir, fmt_str("_clip%02d", (int)c + 1), ".mp4");
                    if (fastCopy && !hasCrop) {
                        rc = plat_run_args({g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
                            "-ss", fmt_str("%.3f", s), "-i", path, "-t", fmt_str("%.3f", dur),
                            "-map", "0:v:0", "-map", "0:a:0?", "-c", "copy",
                            "-avoid_negative_ts", "make_zero", "-movflags", "+faststart", out});
                    } else {
                        rc = encode_video_single(path, out, L, crop, hdr, ach, s, dur);
                    }
                    if (rc != 0) { plat_delete_file(out); break; }
                    made++;
                    std::lock_guard<std::mutex> lk(g_mtx);
                    g_prog = (float)made / (float)clips.size();
                }
                if (rc == 0) msg = fmt_str(TR(S_ST_CLIPS_SEP_DONE), made);
            } else if (clips.size() > 1) {
                std::string out = make_out_suffix(path, outdir, "_clips", ".mp4");
                if (fastCopy && !hasCrop) {
                    std::string tdir = plat_temp_dir();
#ifdef _WIN32
                    if (!tdir.empty() && tdir.back() != '\\') tdir.push_back('\\');
#else
                    if (!tdir.empty() && tdir.back() != '/') tdir.push_back('/');
#endif
                    std::string listp = tdir + "c1337_cut_list.txt";
                    std::vector<std::string> segs;
                    FILE *fp = std::fopen(listp.c_str(), "wb");
                    if (!fp) rc = 1;
                    for (size_t c = 0; fp && c < clips.size() && !g_cancel_req.load(); c++) {
                        double s = clips[c].start, dur = clips[c].end - s;
                        if (dur <= 0.01) continue;
                        std::string seg = tdir + fmt_str("c1337_seg_%02d.mp4", (int)c);
                        rc = plat_run_args({g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
                            "-ss", fmt_str("%.3f", s), "-i", path, "-t", fmt_str("%.3f", dur),
                            "-map", "0:v:0", "-map", "0:a:0?", "-c", "copy",
                            "-avoid_negative_ts", "make_zero", seg});
                        if (rc != 0) break;
                        write_concat_entry(fp, seg);
                        segs.push_back(seg);
                        std::lock_guard<std::mutex> lk(g_mtx);
                        g_prog = (float)(c + 1) / (float)(clips.size() + 1);
                    }
                    if (fp) std::fclose(fp);
                    if (rc == 0 && !segs.empty() && !g_cancel_req.load()) {
                        rc = plat_run_args({g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
                            "-f", "concat", "-safe", "0", "-i", listp, "-c", "copy", "-movflags", "+faststart", out});
                    }
                    plat_delete_file(listp);
                    for (const auto &s : segs) plat_delete_file(s);
                } else {
                    bool hasAud = (ach != 0);
                    std::vector<std::string> a = {g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y"};
                    std::string fc;
                    int valid = 0;
                    for (const auto &c : clips) {
                        double dur = c.end - c.start;
                        if (dur <= 0.01) continue;
                        a.push_back("-ss"); a.push_back(fmt_str("%.3f", c.start));
                        a.push_back("-t"); a.push_back(fmt_str("%.3f", dur));
                        a.push_back("-i"); a.push_back(path);
                        fc += hasAud ? fmt_str("[%d:v:0][%d:a:0]", valid, valid) : fmt_str("[%d:v:0]", valid);
                        valid++;
                    }
                    fc += hasAud ? fmt_str("concat=n=%d:v=1:a=1[vc][ac];", valid) : fmt_str("concat=n=%d:v=1:a=0[vc];", valid);
                    fc += "[vc]" + crop + hdr_filter(hdr) +
                        fmt_str("scale=w='min(%d,iw)':h='min(%d,ih)':force_original_aspect_ratio=decrease:force_divisible_by=2:flags=lanczos,fps=fps='min(30,source_fps)',format=yuv420p[vout]",
                                L.vid_side, L.vid_side);
                    a.push_back("-filter_complex"); a.push_back(fc);
                    a.push_back("-map"); a.push_back("[vout]");
                    if (hasAud) {
                        a.push_back("-map"); a.push_back("[ac]");
                        a.push_back("-c:a"); a.push_back("aac");
                        a.push_back("-b:a"); a.push_back(fmt_str("%dk", ach == 1 ? L.abr_mono : L.abr));
                        a.push_back("-ac"); a.push_back(ach == 1 ? "1" : "2");
                    } else a.push_back("-an");
                    a.push_back("-map_metadata"); a.push_back("-1");
                    a.push_back("-c:v"); a.push_back("libx264");
                    a.push_back("-preset"); a.push_back(L.preset);
                    a.push_back("-crf"); a.push_back(std::to_string(L.crf));
                    a.push_back("-maxrate"); a.push_back(fmt_str("%dk", L.maxrate));
                    a.push_back("-bufsize"); a.push_back(fmt_str("%dk", L.maxrate * 2));
                    a.push_back("-profile:v"); a.push_back("high");
                    a.push_back("-level"); a.push_back("4.0");
                    a.push_back("-pix_fmt"); a.push_back("yuv420p");
                    a.push_back("-movflags"); a.push_back("+faststart");
                    a.push_back(out);
                    rc = plat_run_args(a);
                }
                if (rc == 0) msg = fmt_str(TR(S_ST_CLIPS_JOIN_DONE), (int)clips.size(), fmt_size(plat_file_size(out)).c_str(), out.c_str());
                else plat_delete_file(out);
            } else {
                std::string out = make_out_suffix(path, outdir, "_clip", ".mp4");
                double s = clips.size() == 1 ? clips[0].start : 0;
                double dur = clips.size() == 1 ? (clips[0].end - s) : 0;
                if (clips.size() == 1 && fastCopy && !hasCrop) {
                    rc = plat_run_args({g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
                        "-ss", fmt_str("%.3f", s), "-i", path, "-t", fmt_str("%.3f", dur),
                        "-map", "0:v:0", "-map", "0:a:0?", "-c", "copy",
                        "-avoid_negative_ts", "make_zero", "-movflags", "+faststart", out});
                } else {
                    rc = encode_video_single(path, out, L, crop, hdr, ach, s, dur);
                }
                if (rc == 0) msg = fmt_str(TR(S_ST_CLIP_ONE_DONE), fmt_size(plat_file_size(out)).c_str(), out.c_str());
                else plat_delete_file(out);
            }
        }
        if (rc == -2) msg = TR(S_ST_EXPORT_CANCELED);
        else if (rc != 0) msg = TR(rc == -1 ? S_ST_ERR_FFMPEG : S_ST_ERR_EXPORT);

        {
            std::lock_guard<std::mutex> lk(g_mtx);
            if (rc == 0) g_prog = 1.0f;
            g_status = msg;
        }
        g_busy.store(false);
    });
}

static void start_merge() {
    if (!g_has_ffmpeg) { g_notice = TR(S_NO_FFMPEG_MSG); return; }
    if (g_merge_items.size() < 2) { g_notice = TR(S_MSG_NEED_2_VIDS); return; }
    join_worker_if_done();
    g_cancel_req.store(false);
    g_busy.store(true);
    g_prog = 0.0f;
    g_status = TR(S_ST_MERGING);

    auto items = g_merge_items;
    int lvl = g_merge_level;
    bool fastCopy = g_merge_fast;
    std::string out = g_merge_out;
    if (out.empty()) out = make_out_suffix(items[0].path, "", "_merged", ".mp4");

    g_worker = std::thread([items, lvl, fastCopy, out]() {
        const Level &L = LEVELS[lvl];
        std::string msg;
        int rc = 0;
        if (fastCopy) {
            std::string tdir = plat_temp_dir();
#ifdef _WIN32
            if (!tdir.empty() && tdir.back() != '\\') tdir.push_back('\\');
#else
            if (!tdir.empty() && tdir.back() != '/') tdir.push_back('/');
#endif
            std::string listp = tdir + "c1337_merge_list.txt";
            FILE *fp = std::fopen(listp.c_str(), "wb");
            if (!fp) rc = 1;
            else {
                for (const auto &it : items) write_concat_entry(fp, it.path);
                std::fclose(fp);
                rc = plat_run_args({g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
                    "-f", "concat", "-safe", "0", "-i", listp, "-c", "copy", "-movflags", "+faststart", out});
                plat_delete_file(listp);
            }
            if (rc != 0 && rc != -1 && rc != -2) {
                plat_delete_file(out);
                std::lock_guard<std::mutex> lk(g_mtx);
                g_status = TR(S_ST_ERR_FAST_MERGE);
                g_busy.store(false);
                return;
            }
        } else {
            int bw = items[0].w > 0 ? items[0].w : 1280;
            int bh = items[0].h > 0 ? items[0].h : 720;
            int tw = bw, th = bh;
            if (tw > L.vid_side || th > L.vid_side) {
                double sc = (double)L.vid_side / (tw > th ? tw : th);
                tw = (int)(tw * sc); th = (int)(th * sc);
            }
            tw = (tw / 2) * 2; th = (th / 2) * 2;
            if (tw < 2) tw = 1280;
            if (th < 2) th = 720;
            bool anyAud = false;
            for (const auto &it : items) if (it.ach != 0) { anyAud = true; break; }

            std::vector<std::string> a = {g_ffmpeg, "-hide_banner", "-loglevel", "error", "-y"};
            std::string fc;
            for (size_t i = 0; i < items.size(); i++) {
                a.push_back("-i"); a.push_back(items[i].path);
                fc += fmt_str("[%d:v:0]%sscale=%d:%d:force_original_aspect_ratio=decrease:flags=lanczos,"
                              "pad=%d:%d:(ow-iw)/2:(oh-ih)/2:black,setsar=1,fps=30,format=yuv420p[v%d];",
                              (int)i, hdr_filter(items[i].hdr).c_str(), tw, th, tw, th, (int)i);
                if (anyAud) {
                    if (items[i].ach != 0)
                        fc += fmt_str("[%d:a:0]aformat=sample_fmts=fltp:sample_rates=48000:channel_layouts=stereo,asetpts=PTS-STARTPTS[a%d];", (int)i, (int)i);
                    else
                        fc += fmt_str("anullsrc=r=48000:cl=stereo,atrim=0:%.3f,asetpts=PTS-STARTPTS[a%d];", items[i].dur > 0.05 ? items[i].dur : 1.0, (int)i);
                }
            }
            for (size_t i = 0; i < items.size(); i++)
                fc += anyAud ? fmt_str("[v%d][a%d]", (int)i, (int)i) : fmt_str("[v%d]", (int)i);
            fc += anyAud ? fmt_str("concat=n=%d:v=1:a=1[vout][aout]", (int)items.size())
                         : fmt_str("concat=n=%d:v=1:a=0[vout]", (int)items.size());

            a.push_back("-filter_complex"); a.push_back(fc);
            a.push_back("-map"); a.push_back("[vout]");
            if (anyAud) {
                a.push_back("-map"); a.push_back("[aout]");
                a.push_back("-c:a"); a.push_back("aac");
                a.push_back("-b:a"); a.push_back(fmt_str("%dk", L.abr));
                a.push_back("-ac"); a.push_back("2");
            } else a.push_back("-an");
            a.push_back("-map_metadata"); a.push_back("-1");
            a.push_back("-c:v"); a.push_back("libx264");
            a.push_back("-preset"); a.push_back(L.preset);
            a.push_back("-crf"); a.push_back(std::to_string(L.crf));
            a.push_back("-maxrate"); a.push_back(fmt_str("%dk", L.maxrate));
            a.push_back("-bufsize"); a.push_back(fmt_str("%dk", L.maxrate * 2));
            a.push_back("-profile:v"); a.push_back("high");
            a.push_back("-level"); a.push_back("4.0");
            a.push_back("-pix_fmt"); a.push_back("yuv420p");
            a.push_back("-movflags"); a.push_back("+faststart");
            a.push_back(out);
            rc = plat_run_args(a);
        }
        if (rc == 0) msg = fmt_str(TR(S_ST_MERGE_DONE), (int)items.size(), fmt_size(plat_file_size(out)).c_str(), out.c_str());
        else {
            plat_delete_file(out);
            msg = rc == -2 ? TR(S_ST_MERGE_CANCELED) : TR(rc == -1 ? S_ST_ERR_FFMPEG : S_ST_ERR_MERGE);
        }
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            if (rc == 0) g_prog = 1.0f;
            g_status = msg;
        }
        g_busy.store(false);
    });
}

/* ---------- ImGui Styling & Custom Widgets ---------- */
static void setup_imgui_style() {
    ImGuiStyle &s = ImGui::GetStyle();
    s.WindowRounding = 0.0f;
    s.ChildRounding = 6.0f;
    s.FrameRounding = 6.0f;
    s.PopupRounding = 6.0f;
    s.GrabRounding = 6.0f;
    s.ScrollbarRounding = 6.0f;
    s.WindowPadding = ImVec2(16, 12);
    s.FramePadding = ImVec2(10, 6);
    s.ItemSpacing = ImVec2(8, 8);
    s.WindowBorderSize = 0.0f;
    s.ChildBorderSize = 1.0f;
    s.FrameBorderSize = 1.0f;

    ImVec4 *c = s.Colors;
    c[ImGuiCol_Text]                 = ImVec4(0.93f, 0.95f, 0.97f, 1.00f);
    c[ImGuiCol_TextDisabled]         = ImVec4(0.45f, 0.49f, 0.56f, 1.00f);
    c[ImGuiCol_WindowBg]             = ImVec4(0.08f, 0.09f, 0.11f, 1.00f); /* #14171C */
    c[ImGuiCol_ChildBg]              = ImVec4(0.11f, 0.125f, 0.153f, 1.00f); /* #1C2027 */
    c[ImGuiCol_PopupBg]              = ImVec4(0.11f, 0.125f, 0.153f, 0.98f);
    c[ImGuiCol_Border]               = ImVec4(0.22f, 0.25f, 0.30f, 1.00f);
    c[ImGuiCol_FrameBg]              = ImVec4(0.11f, 0.125f, 0.153f, 1.00f);
    c[ImGuiCol_FrameBgHovered]       = ImVec4(0.16f, 0.19f, 0.23f, 1.00f);
    c[ImGuiCol_FrameBgActive]        = ImVec4(0.19f, 0.22f, 0.27f, 1.00f);
    c[ImGuiCol_Button]               = ImVec4(0.165f, 0.188f, 0.231f, 1.00f);
    c[ImGuiCol_ButtonHovered]        = ImVec4(0.215f, 0.247f, 0.302f, 1.00f);
    c[ImGuiCol_ButtonActive]         = ImVec4(0.133f, 0.153f, 0.188f, 1.00f);
    c[ImGuiCol_Header]               = ImVec4(0.00f, 0.55f, 0.43f, 0.45f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(0.00f, 0.66f, 0.52f, 0.65f);
    c[ImGuiCol_HeaderActive]         = ImVec4(0.00f, 0.66f, 0.52f, 0.85f);
    c[ImGuiCol_TableHeaderBg]        = ImVec4(0.137f, 0.157f, 0.192f, 1.00f);
    c[ImGuiCol_TableBorderStrong]    = ImVec4(0.22f, 0.25f, 0.30f, 1.00f);
    c[ImGuiCol_TableBorderLight]     = ImVec4(0.18f, 0.21f, 0.26f, 0.60f);
    c[ImGuiCol_TableRowBg]           = ImVec4(0.11f, 0.125f, 0.153f, 1.00f);
    c[ImGuiCol_TableRowBgAlt]        = ImVec4(0.125f, 0.145f, 0.176f, 1.00f);
    c[ImGuiCol_CheckMark]            = ImVec4(0.00f, 0.78f, 0.62f, 1.00f);
    c[ImGuiCol_SliderGrab]           = ImVec4(0.00f, 0.66f, 0.52f, 1.00f);
    c[ImGuiCol_SliderGrabActive]     = ImVec4(0.05f, 0.78f, 0.62f, 1.00f);
    c[ImGuiCol_PlotHistogram]        = ImVec4(0.00f, 0.66f, 0.52f, 1.00f);
    c[ImGuiCol_Separator]            = ImVec4(0.18f, 0.21f, 0.26f, 1.00f);
    c[ImGuiCol_ScrollbarBg]          = ImVec4(0.08f, 0.09f, 0.11f, 0.60f);
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.24f, 0.27f, 0.33f, 1.00f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.32f, 0.36f, 0.43f, 1.00f);
}

static void load_fonts(float dpiScale) {
    ImGuiIO &io = ImGui::GetIO();
    io.Fonts->Clear();
    auto load_pair = [&](float sz, bool mergeJp) -> ImFont * {
        ImFontConfig cfg; cfg.OversampleH = 2; cfg.OversampleV = 1;
        const char *latinPaths[] = {
#ifdef _WIN32
            "C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\arial.ttf",
#elif defined(__APPLE__)
            "/System/Library/Fonts/SFNS.ttf", "/System/Library/Fonts/Helvetica.ttc",
#else
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/TTF/DejaVuSans.ttf",
#endif
            nullptr
        };
        ImFont *f = nullptr;
        for (int i = 0; latinPaths[i]; i++) {
            if (plat_file_exists(latinPaths[i])) {
                f = io.Fonts->AddFontFromFileTTF(latinPaths[i], sz, &cfg, io.Fonts->GetGlyphRangesDefault());
                if (f) break;
            }
        }
        if (!f) { cfg.SizePixels = sz; f = io.Fonts->AddFontDefault(&cfg); }

        if (mergeJp) {
            const char *jpPaths[] = {
#ifdef _WIN32
                "C:\\Windows\\Fonts\\YuGothM.ttc", "C:\\Windows\\Fonts\\meiryo.ttc", "C:\\Windows\\Fonts\\msgothic.ttc",
#elif defined(__APPLE__)
                "/System/Library/Fonts/ヒラギノ角ゴシック W3.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc",
#else
                "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
                "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
                "/usr/share/fonts/truetype/takao-gothic/TakaoPGothic.ttf",
#endif
                nullptr
            };
            for (int i = 0; jpPaths[i]; i++) {
                if (plat_file_exists(jpPaths[i])) {
                    ImFontConfig mcfg; mcfg.MergeMode = true; mcfg.OversampleH = 1; mcfg.OversampleV = 1;
                    io.Fonts->AddFontFromFileTTF(jpPaths[i], sz, &mcfg, io.Fonts->GetGlyphRangesJapanese());
                    break;
                }
            }
        }
        return f;
    };
    g_font_ui    = load_pair(16.0f * dpiScale, true);
    g_font_title = load_pair(22.0f * dpiScale, false);
    g_font_small = load_pair(13.5f * dpiScale, true);
    io.FontGlobalScale = 1.0f / dpiScale;
}

static void set_window_icon(GLFWwindow *win) {
    const int S = 32;
    std::vector<unsigned char> px(S * S * 4, 0);
    float rc = S * 0.22f;
    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            float dx = std::max(0.0f, std::fabs(x - (S - 1) * 0.5f) - (S * 0.5f - rc - 1.0f));
            float dy = std::max(0.0f, std::fabs(y - (S - 1) * 0.5f) - (S * 0.5f - rc - 1.0f));
            float a = std::max(0.0f, std::min(1.0f, 0.5f - (std::hypot(dx, dy) - rc)));
            if (a <= 0) continue;
            float t = y / (float)(S - 1);
            unsigned char r = 0, g = (unsigned char)(176 - 44 * t), b = (unsigned char)(136 - 30 * t);
            float nx = (x - S * 0.5f) / (S * 0.5f), ny = (y - S * 0.5f) / (S * 0.5f);
            bool w = (std::fabs(nx) <= 0.06f && std::fabs(ny) <= 0.44f) ||
                     (nx >= -0.62f && nx <= -0.18f && std::fabs(ny) <= 0.08f) ||
                     (nx >=  0.18f && nx <=  0.62f && std::fabs(ny) <= 0.08f) ||
                     (nx >= -0.34f && nx <= -0.14f && std::fabs(std::fabs(ny) - (-0.14f - nx)) <= 0.10f && std::fabs(ny) <= 0.26f) ||
                     (nx >=  0.14f && nx <=  0.34f && std::fabs(std::fabs(ny) - (nx - 0.14f)) <= 0.10f && std::fabs(ny) <= 0.26f);
            if (w) { r = 248; g = 250; b = 252; }
            int idx = (y * S + x) * 4;
            px[idx] = r; px[idx + 1] = g; px[idx + 2] = b; px[idx + 3] = (unsigned char)(a * 255);
        }
    }
    GLFWimage img{S, S, px.data()};
    glfwSetWindowIcon(win, 1, &img);
}

static bool primary_button(const char *label, ImVec2 sz = ImVec2(0, 0)) {
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.00f, 0.66f, 0.52f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.05f, 0.75f, 0.60f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.00f, 0.54f, 0.42f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_Border,        ImVec4(0.00f, 0.66f, 0.52f, 1.00f));
    bool clicked = ImGui::Button(label, sz);
    ImGui::PopStyleColor(4);
    return clicked;
}

static bool danger_button(const char *label, ImVec2 sz = ImVec2(0, 0)) {
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.75f, 0.23f, 0.23f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.29f, 0.29f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.61f, 0.17f, 0.17f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_Border,        ImVec4(0.75f, 0.23f, 0.23f, 1.00f));
    bool clicked = ImGui::Button(label, sz);
    ImGui::PopStyleColor(4);
    return clicked;
}

static bool draw_level_combo(const char *id, int &sel, float width) {
    ImGui::SetNextItemWidth(width);
    bool changed = false;
    if (ImGui::BeginCombo(id, TR(LEVELS[sel].str_id))) {
        for (int i = 0; i < NUM_LEVELS; i++) {
            bool isSel = (sel == i);
            if (ImGui::Selectable(TR(LEVELS[i].str_id), isSel)) { sel = i; changed = true; }
            if (isSel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

static void draw_preview_with_crop(const char *id, const PreviewTex &tex, ImVec2 areaSz, const char *emptyText,
                                   bool &hasCrop, double &fx, double &fy, double &fw, double &fh,
                                   bool &dragging, ImVec2 &anchor, bool interactive) {
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 p1 = ImVec2(p0.x + areaSz.x, p0.y + areaSz.y);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, IM_COL32(12, 14, 18, 255), 6.0f);
    dl->AddRect(p0, p1, IM_COL32(56, 63, 76, 255), 6.0f);

    ImGui::InvisibleButton(id, areaSz);
    if (tex.id && tex.w > 0 && tex.h > 0) {
        float sc = std::min((areaSz.x - 4.0f) / tex.w, (areaSz.y - 4.0f) / tex.h);
        float dw = tex.w * sc, dh = tex.h * sc;
        ImVec2 d0(p0.x + (areaSz.x - dw) * 0.5f, p0.y + (areaSz.y - dh) * 0.5f);
        ImVec2 d1(d0.x + dw, d0.y + dh);
        dl->AddImage((ImTextureID)(intptr_t)tex.id, d0, d1);

        ImVec2 mp = ImGui::GetIO().MousePos;
        bool inDisp = mp.x >= d0.x && mp.x <= d1.x && mp.y >= d0.y && mp.y <= d1.y;
        if (interactive && ImGui::IsItemHovered() && inDisp) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        if (interactive && ImGui::IsItemClicked(ImGuiMouseButton_Left) && inDisp) {
            dragging = true; anchor = mp; hasCrop = false;
        }
        if (dragging) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                ImVec2 cp(std::clamp(mp.x, d0.x, d1.x), std::clamp(mp.y, d0.y, d1.y));
                float x0 = std::min(cp.x, anchor.x), x1 = std::max(cp.x, anchor.x);
                float y0 = std::min(cp.y, anchor.y), y1 = std::max(cp.y, anchor.y);
                fx = (x0 - d0.x) / dw; fw = (x1 - x0) / dw;
                fy = (y0 - d0.y) / dh; fh = (y1 - y0) / dh;
                hasCrop = true;
            } else {
                dragging = false;
                if (fw * dw < 8.0 || fh * dh < 8.0) hasCrop = false;
            }
        }
        if (hasCrop) {
            ImVec2 c0(d0.x + (float)(fx * dw), d0.y + (float)(fy * dh));
            ImVec2 c1(c0.x + (float)(fw * dw), c0.y + (float)(fh * dh));
            ImU32 dim = IM_COL32(0, 0, 0, 165);
            dl->AddRectFilled(d0, ImVec2(d1.x, c0.y), dim);
            dl->AddRectFilled(ImVec2(d0.x, c1.y), d1, dim);
            dl->AddRectFilled(ImVec2(d0.x, c0.y), ImVec2(c0.x, c1.y), dim);
            dl->AddRectFilled(ImVec2(c1.x, c0.y), ImVec2(d1.x, c1.y), dim);
            dl->AddRect(c0, c1, IM_COL32(0, 168, 132, 255), 0.0f, 0, 2.0f);
            float hs = 4.0f;
            ImVec2 corners[4] = {c0, {c1.x, c0.y}, {c0.x, c1.y}, c1};
            for (auto &pt : corners)
                dl->AddRectFilled({pt.x - hs, pt.y - hs}, {pt.x + hs, pt.y + hs}, IM_COL32(255, 255, 255, 255));
        }
    } else if (emptyText) {
        ImVec2 tsz = ImGui::CalcTextSize(emptyText);
        dl->AddText(ImVec2(p0.x + (areaSz.x - tsz.x) * 0.5f, p0.y + (areaSz.y - tsz.y) * 0.5f),
                    IM_COL32(148, 158, 174, 255), emptyText);
    }
}

/* ---------- Render Frame ---------- */
static void render_ui() {
    join_worker_if_done();
    bool busy = g_busy.load();

    /* Live video playback & debounced seek preview in Tab 1 */
    if (g_tab == 1) {
        P.poll_frame(K.tex, K.pos);
        if (K.pendingSeekLoad && !P.playing.load() && !busy && glfwGetTime() - K.seekChangedAt > 0.12) {
            K.pendingSeekLoad = false;
            extract_preview_bmp(K.path, K.isVideo, K.pos, 960, 540, K.tex);
        }
    }

    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##Root", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar);

    float availW = ImGui::GetContentRegionAvail().x;

    /* ===== Header ===== */
    {
        ImVec2 hp = ImGui::GetCursorScreenPos();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        /* Emerald app icon */
        dl->AddRectFilled(hp, ImVec2(hp.x + 34, hp.y + 34), IM_COL32(0, 168, 132, 255), 8.0f);
        ImU32 wh = IM_COL32(248, 250, 252, 255);
        dl->AddRectFilled({hp.x + 16, hp.y + 8}, {hp.x + 18, hp.y + 26}, wh);
        dl->AddTriangleFilled({hp.x + 14, hp.y + 17}, {hp.x + 8, hp.y + 12}, {hp.x + 8, hp.y + 22}, wh);
        dl->AddTriangleFilled({hp.x + 20, hp.y + 17}, {hp.x + 26, hp.y + 12}, {hp.x + 26, hp.y + 22}, wh);

        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 44);
        ImGui::BeginGroup();
        ImGui::PushFont(g_font_title);
        ImGui::TextUnformatted(APP_TITLE);
        ImGui::PopFont();
        ImGui::PushFont(g_font_small);
        ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", TR(S_SUBTITLE));
        ImGui::PopFont();
        ImGui::EndGroup();

        /* Top-right Language selector */
        ImGui::SameLine(availW - 110.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
        ImGui::BeginDisabled(busy);
        ImGui::SetNextItemWidth(124.0f);
        if (ImGui::BeginCombo("##lang", LANG_NAMES[g_lang])) {
            for (int i = 0; i < NUM_LANGS; i++) {
                bool sel = (g_lang == i);
                if (ImGui::Selectable(LANG_NAMES[i], sel)) {
                    g_lang = i;
                    plat_save_lang(g_lang);
                    if (!busy) {
                        if (g_tab == 0) g_status = TR(g_has_ffmpeg ? S_READY_COMP : S_NO_FFMPEG_WARN);
                        else if (g_tab == 1) g_status = TR(K.loaded ? S_READY_CUT : S_READY_CUT_EMPTY);
                        else g_status = TR(S_READY_MERGE_EMPTY);
                    }
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
    }

    ImGui::Dummy(ImVec2(0, 4));
    /* ===== Mode Tab Bar ===== */
    {
        ImGui::PushID("tab_bar");
        ImGui::BeginDisabled(busy);
        const char *tabNames[3] = { TR(S_TAB_COMP), TR(S_TAB_CUT), TR(S_TAB_MERGE) };
        for (int t = 0; t < 3; t++) {
            if (t > 0) ImGui::SameLine();
            ImGui::PushID(t);
            bool act = (g_tab == t);
            ImGui::PushStyleColor(ImGuiCol_Button,        act ? ImVec4(0.11f, 0.13f, 0.16f, 1.0f) : ImVec4(0.08f, 0.09f, 0.11f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.16f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Border,        act ? ImVec4(0.22f, 0.25f, 0.30f, 1.0f) : ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_Text,          act ? ImVec4(0.95f, 0.96f, 0.98f, 1.0f) : ImVec4(0.58f, 0.62f, 0.68f, 1.0f));
            ImVec2 b0 = ImGui::GetCursorScreenPos();
            if (ImGui::Button(tabNames[t], ImVec2(142, 32))) {
                if (g_tab != t) P.stop();
                g_tab = t;
                if (!busy) {
                    if (g_tab == 0) g_status = TR(g_has_ffmpeg ? S_READY_COMP : S_NO_FFMPEG_WARN);
                    else if (g_tab == 1) g_status = TR(K.loaded ? S_READY_CUT : S_READY_CUT_EMPTY);
                    else g_status = TR(S_READY_MERGE_EMPTY);
                }
            }
            if (act) {
                ImGui::GetWindowDrawList()->AddRectFilled(
                    ImVec2(b0.x + 12, b0.y + 29), ImVec2(b0.x + 130, b0.y + 32), IM_COL32(0, 168, 132, 255));
            }
            ImGui::PopStyleColor(4);
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 2));

    float footerH = (g_tab == 1) ? 98.0f : 142.0f;
    float bodyH = ImGui::GetContentRegionAvail().y - footerH;
    if (bodyH < 200.0f) bodyH = 200.0f;

    /* ==================== TAB 0: COMPRESS ==================== */
    ImGui::PushID(g_tab == 0 ? "tab_compress" : (g_tab == 1 ? "tab_clips" : "tab_merge"));
    if (g_tab == 0) {
        ImGui::BeginDisabled(busy);
        if (ImGui::Button(TR(S_BTN_ADD_FILES))) {
            for (const auto &f : plat_open_files(g_win, false)) add_comp_file(f);
        }
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_ADD_FOLDER))) {
            std::string d = plat_pick_folder(g_win);
            if (!d.empty()) add_comp_path(d);
        }
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_CROP_AREA))) {
            if (g_comp_sel >= 0 && g_comp_sel < (int)g_comp_items.size()) {
                const auto &it = g_comp_items[g_comp_sel];
                g_crop_idx = g_comp_sel; g_crop_has = it.hasCrop;
                g_crop_fx = it.fx; g_crop_fy = it.fy; g_crop_fw = it.fw; g_crop_fh = it.fh;
                extract_preview_bmp(it.path, it.isVideo, 0.0, 720, 440, g_crop_tex);
                g_crop_open = true;
            } else g_notice = TR(S_MSG_SEL_FIRST);
        }
        ImGui::SameLine(availW - 168.0f);
        if (ImGui::Button(TR(S_BTN_REMOVE), ImVec2(80, 0))) {
            if (g_comp_sel >= 0 && g_comp_sel < (int)g_comp_items.size()) {
                g_comp_items.erase(g_comp_items.begin() + g_comp_sel);
                if (g_comp_sel >= (int)g_comp_items.size()) g_comp_sel = (int)g_comp_items.size() - 1;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_CLEAR), ImVec2(80, 0))) {
            g_comp_items.clear(); g_comp_sel = -1; g_prog = 0.0f;
        }
        ImGui::EndDisabled();

        float tblH = bodyH - 38.0f;
        ImGui::BeginChild("##CompListBox", ImVec2(0, tblH), true);
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            if (g_comp_items.empty()) {
                ImVec2 sz = ImGui::GetContentRegionAvail();
                ImVec2 ts = ImGui::CalcTextSize(TR(S_EMPTY_COMP));
                ImGui::SetCursorPos(ImVec2((sz.x - ts.x) * 0.5f, (sz.y - ts.y) * 0.5f));
                ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", TR(S_EMPTY_COMP));
            } else if (ImGui::BeginTable("##CompTbl", 5,
                ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn(TR(S_COL_FILE),       ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn(TR(S_COL_STATUS),     ImGuiTableColumnFlags_WidthFixed, 195.0f);
                ImGui::TableSetupColumn(TR(S_COL_ORIGINAL),   ImGuiTableColumnFlags_WidthFixed, 85.0f);
                ImGui::TableSetupColumn(TR(S_COL_COMPRESSED), ImGuiTableColumnFlags_WidthFixed, 92.0f);
                ImGui::TableSetupColumn(TR(S_COL_CROP),       ImGuiTableColumnFlags_WidthFixed, 125.0f);
                ImGui::TableHeadersRow();
                for (int i = 0; i < (int)g_comp_items.size(); i++) {
                    const auto &it = g_comp_items[i];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    bool sel = (g_comp_sel == i);
                    if (ImGui::Selectable((it.path + "##c" + std::to_string(i)).c_str(), sel, ImGuiSelectableFlags_SpanAllColumns))
                        g_comp_sel = i;
                    if (!busy && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
                        g_crop_idx = i; g_crop_has = it.hasCrop;
                        g_crop_fx = it.fx; g_crop_fy = it.fy; g_crop_fw = it.fw; g_crop_fh = it.fh;
                        extract_preview_bmp(it.path, it.isVideo, 0.0, 720, 440, g_crop_tex);
                        g_crop_open = true;
                    }
                    ImGui::TableNextColumn();
                    ImVec4 col(0.58f, 0.62f, 0.68f, 1.0f);
                    if (it.statusKind == ST_OK) col = ImVec4(0.20f, 0.83f, 0.60f, 1.0f);
                    else if (it.statusKind == ST_OPT) col = ImVec4(0.98f, 0.75f, 0.14f, 1.0f);
                    else if (it.statusKind == ST_WORK) col = ImVec4(0.38f, 0.65f, 0.98f, 1.0f);
                    else if (it.statusKind == ST_ERR) col = ImVec4(0.97f, 0.44f, 0.44f, 1.0f);
                    ImGui::TextColored(col, "%s", it.status.c_str());
                    ImGui::TableNextColumn(); ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", it.beforeSz.c_str());
                    ImGui::TableNextColumn(); ImGui::TextColored(ImVec4(0.20f, 0.83f, 0.60f, 1.0f), "%s", it.afterSz.c_str());
                    ImGui::TableNextColumn();
                    if (it.hasCrop) ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), TR(S_CROP_SHORT_FMT), it.fw * 100.0, it.fh * 100.0);
                }
                ImGui::EndTable();
            }
        }
        ImGui::EndChild();

        /* Tab 0 Footer Settings */
        ImGui::BeginDisabled(busy);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(TR(S_LBL_COMP_LEVEL));
        ImGui::SameLine(155.0f);
        draw_level_combo("##comp_lvl", g_comp_level, 360.0f);

        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(TR(S_LBL_OUT_FOLDER));
        ImGui::SameLine(155.0f);
        ImGui::SetNextItemWidth(availW - 265.0f);
        ImGui::InputTextWithHint("##comp_out", TR(S_CUE_SAME_FOLDER), g_comp_out, sizeof g_comp_out);
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_BROWSE), ImVec2(100, 0))) {
            std::string d = plat_pick_folder(g_win);
            if (!d.empty()) std::strncpy(g_comp_out, d.c_str(), sizeof(g_comp_out) - 1);
        }
        ImGui::EndDisabled();
    }

    /* ==================== TAB 1: CREATE CLIPS (VIDCUTTER) ==================== */
    else if (g_tab == 1) {
        float rightW = 300.0f;
        float leftW = availW - rightW - 12.0f;
        if (leftW < 360.0f) leftW = 360.0f;

        /* Left Column: Preview + Timeline + Mark Controls */
        ImGui::BeginGroup();
        ImGui::BeginDisabled(busy);
        if (ImGui::Button(TR(S_BTN_OPEN_MEDIA))) {
            P.stop();
            std::string f = plat_open_single(g_win);
            if (!f.empty()) open_cutter_file(f);
        }
        ImGui::SameLine();
        ImGui::TextColored(K.loaded ? ImVec4(0.93f, 0.95f, 0.97f, 1.0f) : ImVec4(0.58f, 0.62f, 0.68f, 1.0f),
                           "%s", K.loaded ? base_name(K.path).c_str() : TR(S_NO_VIDEO_SEL));
        ImGui::SameLine(leftW - 126.0f);
        ImGui::BeginDisabled(!K.loaded || !K.hasCrop);
        if (ImGui::Button(TR(S_BTN_CLEAR_CROP), ImVec2(126, 0))) K.hasCrop = false;
        ImGui::EndDisabled();
        ImGui::EndDisabled();

        float canvasH = bodyH - 154.0f;
        if (canvasH < 170.0f) canvasH = 170.0f;
        draw_preview_with_crop("##CutCanvas", K.tex, ImVec2(leftW, canvasH), TR(S_EMPTY_CUT_CANVAS),
                               K.hasCrop, K.fx, K.fy, K.fw, K.fh, K.dragCrop, K.cropAnchor, K.loaded && !busy);

        /* Scrubber + Multi-Clip Visual Timeline Bar */
        ImGui::BeginDisabled(!K.loaded || !K.isVideo || busy);
        float posF = (float)K.pos;
        ImGui::SetNextItemWidth(leftW);
        if (ImGui::SliderFloat("##Scrub", &posF, 0.0f, (float)(K.dur > 0 ? K.dur : 1.0), "")) {
            P.stop();
            K.pos = posF; K.pendingSeekLoad = true; K.seekChangedAt = glfwGetTime();
        }
        ImVec2 tp0 = ImGui::GetCursorScreenPos();
        ImVec2 tp1(tp0.x + leftW, tp0.y + 12.0f);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(tp0, tp1, IM_COL32(44, 50, 62, 255), 3.0f);
        ImGui::InvisibleButton("##TimelineClick", ImVec2(leftW, 14.0f));
        if (K.loaded && K.isVideo && K.dur > 0) {
            for (int i = 0; i < (int)K.clips.size(); i++) {
                float x0 = tp0.x + (float)(leftW * K.clips[i].start / K.dur);
                float x1 = tp0.x + (float)(leftW * K.clips[i].end / K.dur);
                if (x1 < x0 + 3.0f) x1 = x0 + 3.0f;
                dl->AddRectFilled({x0, tp0.y}, {x1, tp1.y},
                    i == K.selClip ? IM_COL32(12, 192, 152, 255) : IM_COL32(0, 118, 92, 255), 2.0f);
                if (i == K.selClip) dl->AddRect({x0, tp0.y}, {x1, tp1.y}, IM_COL32(238, 241, 246, 255), 2.0f);
            }
            if (K.hasPend) {
                float sx = tp0.x + (float)(leftW * K.pendStart / K.dur);
                float ex = tp0.x + (float)(leftW * K.pos / K.dur);
                if (ex > sx) dl->AddRectFilled({sx, tp0.y}, {ex, tp1.y}, IM_COL32(185, 138, 28, 255));
                dl->AddRectFilled({sx - 1.5f, tp0.y - 3}, {sx + 1.5f, tp1.y + 3}, IM_COL32(251, 191, 36, 255));
            }
            float px = tp0.x + (float)(leftW * K.pos / K.dur);
            dl->AddRectFilled({px - 1.5f, tp0.y - 4}, {px + 1.5f, tp1.y + 4}, IM_COL32(250, 252, 255, 255));

            if (!busy && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                bool wasPlay = P.playing.load();
                P.stop();
                float frac = std::clamp((ImGui::GetIO().MousePos.x - tp0.x) / leftW, 0.0f, 1.0f);
                K.pos = frac * K.dur;
                K.pendingSeekLoad = false;
                if (wasPlay) P.start(K.path, K.pos, K.dur, K.tex.w, K.tex.h, K.hasAudio);
                else extract_preview_bmp(K.path, K.isVideo, K.pos, 960, 540, K.tex);
            }
        }

        if (!K.loaded) {
            ImGui::TextUnformatted(TR(S_NO_FILE_OPEN));
            ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", TR(S_CUT_HINT_OPEN));
        } else if (K.isVideo) {
            ImGui::Text(TR(S_POS_FMT), fmt_time(K.pos).c_str(), fmt_time(K.dur).c_str());
            std::string info = K.hasPend ? fmt_str(TR(S_PEND_START_FMT), fmt_time(K.pendStart).c_str())
                : (K.clips.empty() ? std::string(TR(S_CUT_HINT_MARKS))
                   : (K.clips.size() == 1 ? std::string(TR(S_CLIPS_COUNT_ONE))
                                          : fmt_str(TR(S_CLIPS_COUNT_MANY), (int)K.clips.size())));
            if (K.hasCrop) info += "   |   " + fmt_str(TR(S_CROP_PCT_FMT), K.fw * 100.0, K.fh * 100.0);
            ImGui::TextColored(K.hasPend ? ImVec4(0.98f, 0.75f, 0.14f, 1.0f) : ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", info.c_str());
        } else {
            ImGui::TextUnformatted(TR(S_CUT_IMG_OPEN));
            if (K.hasCrop) ImGui::TextColored(ImVec4(0.20f, 0.83f, 0.60f, 1.0f), TR(S_CROP_PCT_FMT), K.fw * 100.0, K.fh * 100.0);
            else ImGui::Dummy(ImVec2(0, 16));
        }

        auto do_toggle_play = [&]() {
            if (!K.loaded || !K.isVideo) return;
            if (P.playing.load()) {
                P.stop();
            } else {
                K.pendingSeekLoad = false;
                P.start(K.path, K.pos, K.dur, K.tex.w, K.tex.h, K.hasAudio);
            }
        };
        auto do_step_seek = [&](double delta) {
            bool wasPlay = P.playing.load();
            P.stop();
            K.pos = std::clamp(K.pos + delta, 0.0, K.dur);
            K.pendingSeekLoad = false;
            if (wasPlay) P.start(K.path, K.pos, K.dur, K.tex.w, K.tex.h, K.hasAudio);
            else extract_preview_bmp(K.path, K.isVideo, K.pos, 960, 540, K.tex);
        };
        auto do_mark_start = [&]() { K.pendStart = K.pos; K.hasPend = true; };
        auto do_mark_end = [&]() {
            if ((int)K.clips.size() >= MAX_CLIPS) { g_notice = TR(S_MSG_MAX_CLIPS); return; }
            double s = K.hasPend ? K.pendStart : 0.0, e = K.pos;
            if (e <= s + 0.1) { g_notice = TR(S_MSG_END_AFTER_START); return; }
            K.clips.push_back({s, e});
            K.selClip = (int)K.clips.size() - 1;
            K.hasPend = false;
        };
        {
            bool isPlay = P.playing.load();
            std::string playLbl = std::string(TR(isPlay ? S_BTN_PAUSE : S_BTN_PLAY)) + "##playbtn";
            if (isPlay) {
                if (ImGui::Button(playLbl.c_str(), ImVec2(86, 30))) do_toggle_play();
            } else {
                if (primary_button(playLbl.c_str(), ImVec2(86, 30))) do_toggle_play();
            }
        }
        ImGui::SameLine();
        {
            bool isMuted = P.muted.load();
            std::string muteLbl = std::string(TR(isMuted ? S_BTN_UNMUTE : S_BTN_MUTE)) + "##mutebtn";
            ImGui::BeginDisabled(!K.hasAudio);
            if (ImGui::Button(muteLbl.c_str(), ImVec2(68, 30))) P.muted.store(!isMuted);
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_MARK_START), ImVec2(104, 30))) do_mark_start();
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_MARK_END), ImVec2(124, 30))) do_mark_end();
        ImGui::SameLine();
        if (ImGui::Button("-1s", ImVec2(42, 30))) do_step_seek(-1.0);
        ImGui::SameLine();
        if (ImGui::Button("+1s", ImVec2(42, 30))) do_step_seek(1.0);

        /* Keyboard shortcuts when not typing */
        if (K.loaded && K.isVideo && !busy && !ImGui::GetIO().WantTextInput &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
            if (ImGui::IsKeyPressed(ImGuiKey_Space)) do_toggle_play();
            if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) do_mark_start();
            if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) do_mark_end();
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) do_step_seek(-1.0);
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) do_step_seek(1.0);
        }
        ImGui::EndDisabled();
        ImGui::EndGroup();

        /* Right Column: VidCutter-style Clip Panel */
        ImGui::SameLine(0, 12.0f);
        ImGui::BeginChild("##ClipPanel", ImVec2(rightW, bodyH - 4.0f), true);
        {
            double tot = 0;
            for (const auto &c : K.clips) tot += std::max(0.0, c.end - c.start);
            if (!K.clips.empty()) ImGui::Text(TR(S_CLIPS_FMT), (int)K.clips.size(), fmt_time(tot).c_str());
            else ImGui::TextUnformatted(TR(K.loaded ? S_CLIPS_ZERO_FULL : S_CLIPS_ZERO));

            float lbH = ImGui::GetContentRegionAvail().y - 252.0f;
            if (lbH < 70.0f) lbH = 70.0f;
            ImGui::BeginChild("##ClipList", ImVec2(0, lbH), true);
            for (int i = 0; i < (int)K.clips.size(); i++) {
                std::string lbl = fmt_str("#%02d   %s -> %s  (%s)##cl%d",
                    i + 1, fmt_time(K.clips[i].start).c_str(), fmt_time(K.clips[i].end).c_str(),
                    fmt_time(K.clips[i].end - K.clips[i].start).c_str(), i);
                if (ImGui::Selectable(lbl.c_str(), K.selClip == i) && !busy) {
                    P.stop();
                    K.selClip = i;
                    K.pos = K.clips[i].start;
                    K.pendingSeekLoad = false;
                    extract_preview_bmp(K.path, K.isVideo, K.pos, 960, 540, K.tex);
                }
            }
            ImGui::EndChild();

            ImGui::BeginDisabled(busy || K.clips.empty());
            if (ImGui::Button(TR(S_BTN_MOVE_UP), ImVec2(58, 0)) && K.selClip > 0) {
                std::swap(K.clips[K.selClip], K.clips[K.selClip - 1]); K.selClip--;
            }
            ImGui::SameLine();
            if (ImGui::Button(TR(S_BTN_MOVE_DOWN), ImVec2(62, 0)) && K.selClip >= 0 && K.selClip < (int)K.clips.size() - 1) {
                std::swap(K.clips[K.selClip], K.clips[K.selClip + 1]); K.selClip++;
            }
            ImGui::SameLine();
            if (ImGui::Button(TR(S_BTN_REMOVE), ImVec2(68, 0)) && K.selClip >= 0 && K.selClip < (int)K.clips.size()) {
                K.clips.erase(K.clips.begin() + K.selClip);
                if (K.selClip >= (int)K.clips.size()) K.selClip = (int)K.clips.size() - 1;
            }
            ImGui::SameLine();
            if (ImGui::Button(TR(S_BTN_CLEAR), ImVec2(-1, 0))) { K.clips.clear(); K.selClip = -1; K.hasPend = false; }
            ImGui::EndDisabled();

            ImGui::Dummy(ImVec2(0, 4));
            ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", TR(S_LBL_MULTI_CLIPS));
            ImGui::BeginDisabled(busy || !K.isVideo || K.clips.size() <= 1);
            ImGui::SetNextItemWidth(-1);
            const char *modes[2] = { TR(S_MODE_JOIN_1), TR(S_MODE_SEPARATE) };
            if (ImGui::BeginCombo("##kmode", modes[K.splitMode])) {
                for (int i = 0; i < 2; i++) if (ImGui::Selectable(modes[i], K.splitMode == i)) K.splitMode = i;
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();

            if (K.hasCrop) K.fastCopy = false;
            ImGui::BeginDisabled(busy || !K.isVideo || K.clips.empty() || K.hasCrop);
            ImGui::Checkbox(TR(S_CHK_FAST_CUT), &K.fastCopy);
            ImGui::EndDisabled();

            ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", TR(S_LBL_COMP_LEVEL));
            ImGui::BeginDisabled(busy || !K.loaded || (K.fastCopy && K.isVideo && !K.clips.empty()));
            draw_level_combo("##klvl", K.level, -1);
            ImGui::EndDisabled();

            ImGui::BeginDisabled(busy);
            ImGui::AlignTextToFramePadding(); ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", TR(S_LBL_OUTPUT_SHORT));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 36.0f);
            ImGui::InputTextWithHint("##kout", TR(S_CUE_SAME_SHORT), K.outdir, sizeof K.outdir);
            ImGui::SameLine();
            if (ImGui::Button("...##kb", ImVec2(28, 0))) {
                std::string d = plat_pick_folder(g_win);
                if (!d.empty()) std::strncpy(K.outdir, d.c_str(), sizeof(K.outdir) - 1);
            }
            ImGui::EndDisabled();
        }
        ImGui::EndChild();
    }

    /* ==================== TAB 2: MERGE VIDEOS ==================== */
    else {
        ImGui::BeginDisabled(busy);
        if (ImGui::Button(TR(S_BTN_ADD_VIDEOS))) {
            for (const auto &f : plat_open_files(g_win, true)) add_merge_file(f);
        }
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_MOVE_UP), ImVec2(76, 0)) && g_merge_sel > 0) {
            std::swap(g_merge_items[g_merge_sel], g_merge_items[g_merge_sel - 1]); g_merge_sel--;
        }
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_MOVE_DOWN), ImVec2(76, 0)) && g_merge_sel >= 0 && g_merge_sel < (int)g_merge_items.size() - 1) {
            std::swap(g_merge_items[g_merge_sel], g_merge_items[g_merge_sel + 1]); g_merge_sel++;
        }
        ImGui::SameLine(availW - 168.0f);
        if (ImGui::Button(TR(S_BTN_REMOVE), ImVec2(80, 0)) && g_merge_sel >= 0 && g_merge_sel < (int)g_merge_items.size()) {
            g_merge_items.erase(g_merge_items.begin() + g_merge_sel);
            if (g_merge_sel >= (int)g_merge_items.size()) g_merge_sel = (int)g_merge_items.size() - 1;
        }
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_CLEAR), ImVec2(80, 0))) { g_merge_items.clear(); g_merge_sel = -1; }
        ImGui::EndDisabled();

        float tblH = bodyH - 38.0f;
        ImGui::BeginChild("##MergeListBox", ImVec2(0, tblH), true);
        if (g_merge_items.empty()) {
            ImVec2 sz = ImGui::GetContentRegionAvail();
            ImVec2 ts = ImGui::CalcTextSize(TR(S_EMPTY_MERGE));
            ImGui::SetCursorPos(ImVec2((sz.x - ts.x) * 0.5f, (sz.y - ts.y) * 0.5f));
            ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", TR(S_EMPTY_MERGE));
        } else if (ImGui::BeginTable("##MergeTbl", 5,
            ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("#",                ImGuiTableColumnFlags_WidthFixed, 42.0f);
            ImGui::TableSetupColumn(TR(S_COL_VIDEO),    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(TR(S_COL_DURATION), ImGuiTableColumnFlags_WidthFixed, 85.0f);
            ImGui::TableSetupColumn(TR(S_COL_RES),      ImGuiTableColumnFlags_WidthFixed, 96.0f);
            ImGui::TableSetupColumn(TR(S_COL_SIZE),     ImGuiTableColumnFlags_WidthFixed, 85.0f);
            ImGui::TableHeadersRow();
            for (int i = 0; i < (int)g_merge_items.size(); i++) {
                const auto &it = g_merge_items[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                std::string num = fmt_str("#%02d##m%d", i + 1, i);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.20f, 0.83f, 0.60f, 1.0f));
                if (ImGui::Selectable(num.c_str(), g_merge_sel == i, ImGuiSelectableFlags_SpanAllColumns)) g_merge_sel = i;
                ImGui::PopStyleColor();
                ImGui::TableNextColumn(); ImGui::TextUnformatted(it.path.c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", fmt_time(it.dur).c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%dx%d", it.w, it.h);
                ImGui::TableNextColumn(); ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", fmt_size(it.sz).c_str());
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::BeginDisabled(busy);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(TR(S_LBL_COMP_LEVEL));
        ImGui::SameLine(155.0f);
        ImGui::BeginDisabled(g_merge_fast);
        draw_level_combo("##mlvl", g_merge_level, 340.0f);
        ImGui::EndDisabled();
        ImGui::SameLine(0, 14.0f);
        ImGui::Checkbox(TR(S_CHK_FAST_MERGE), &g_merge_fast);

        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(TR(S_LBL_OUT_FILE));
        ImGui::SameLine(155.0f);
        ImGui::SetNextItemWidth(availW - 275.0f);
        ImGui::InputTextWithHint("##mout", TR(S_CUE_MERGE_OUT), g_merge_out, sizeof g_merge_out);
        ImGui::SameLine();
        if (ImGui::Button(TR(S_BTN_SAVE_AS), ImVec2(110, 0))) {
            std::string f = plat_save_mp4(g_win);
            if (!f.empty()) std::strncpy(g_merge_out, f.c_str(), sizeof(g_merge_out) - 1);
        }
        ImGui::EndDisabled();
    }

    ImGui::PopID();

    /* ==================== Shared Progress + Status + Action Footer ==================== */
    ImGui::PushID("shared_footer");
    ImGui::Dummy(ImVec2(0, 2));
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        ImGui::ProgressBar(g_prog, ImVec2(-1, 8.0f), "");
    }
    ImGui::Dummy(ImVec2(0, 2));
    {
        std::string stCopy;
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            stCopy = g_status;
        }
        if (g_tab == 2 && !busy && !g_merge_items.empty() && stCopy == TR(S_READY_MERGE_EMPTY)) {
            double td = 0; for (const auto &it : g_merge_items) td += it.dur;
            stCopy = fmt_str(TR(S_ST_MERGE_QUEUE), (int)g_merge_items.size(), fmt_time(td).c_str());
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(stCopy.c_str());
    }
    ImGui::SameLine(availW - 242.0f);
    ImGui::BeginDisabled(!busy);
    if (danger_button(TR(S_BTN_CANCEL), ImVec2(96, 30))) {
        plat_kill_active_child();
        std::lock_guard<std::mutex> lk(g_mtx);
        g_status = TR(S_ST_CANCELING);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(busy);
    const char *actLabel = (g_tab == 0) ? TR(S_BTN_COMPRESS) : (g_tab == 1 ? TR(S_BTN_EXPORT_CLIPS) : TR(S_BTN_MERGE_VIDEOS));
    if (primary_button(actLabel, ImVec2(138, 30))) {
        if (g_tab == 0) start_compress();
        else if (g_tab == 1) start_export_clips();
        else start_merge();
    }
    ImGui::EndDisabled();
    ImGui::PopID();

    /* ===== Crop Area Modal (Tab 0) ===== */
    if (g_crop_open) { ImGui::OpenPopup("##CropModal"); g_crop_open = false; }
    ImGui::SetNextWindowSize(ImVec2(760, 540), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("##CropModal", nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::TextUnformatted(TR(S_DLG_CROP_TITLE));
        ImGui::Separator();
        draw_preview_with_crop("##CropModalCanvas", g_crop_tex, ImVec2(728, 430), nullptr,
                               g_crop_has, g_crop_fx, g_crop_fy, g_crop_fw, g_crop_fh, g_crop_drag, g_crop_anchor, true);
        if (ImGui::Button(TR(S_BTN_CLEAR_CROP), ImVec2(130, 30))) g_crop_has = false;
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImVec4(0.58f, 0.62f, 0.68f, 1.0f), "%s", TR(S_DLG_CROP_HINT));
        ImGui::SameLine(ImGui::GetWindowWidth() - 216.0f);
        if (ImGui::Button(TR(S_BTN_CANCEL), ImVec2(92, 30))) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button(TR(S_BTN_APPLY), ImVec2(96, 30))) {
            if (g_crop_idx >= 0 && g_crop_idx < (int)g_comp_items.size()) {
                auto &it = g_comp_items[g_crop_idx];
                it.hasCrop = g_crop_has; it.fx = g_crop_fx; it.fy = g_crop_fy; it.fw = g_crop_fw; it.fh = g_crop_fh;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /* ===== Simple Notice Popup ===== */
    if (!g_notice.empty()) { ImGui::OpenPopup("##Notice"); }
    if (ImGui::BeginPopupModal("##Notice", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextWrapped("%s", g_notice.c_str());
        ImGui::Dummy(ImVec2(0, 8));
        if (primary_button("OK", ImVec2(100, 28))) { g_notice.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }

    ImGui::End();
}

/* ---------- Entry Point ---------- */
int main(int argc, char **argv) {
#ifdef _WIN32
    CoInitialize(nullptr);
#endif
    bool ffFound = false, fpFound = false;
    g_ffmpeg = plat_find_tool("ffmpeg", ffFound);
    g_ffprobe = plat_find_tool("ffprobe", fpFound);
    g_has_ffmpeg = ffFound;
    g_lang = plat_load_lang();

    std::string demoClip, shotPath;
    std::vector<std::string> initFiles;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a.rfind("--lang=", 0) == 0) {
            std::string l = to_lower_ascii(a.substr(7));
            if (l == "pt") g_lang = LANG_PT;
            else if (l == "en") g_lang = LANG_EN;
            else if (l == "es") g_lang = LANG_ES;
            else if (l == "it") g_lang = LANG_IT;
            else if (l == "fr") g_lang = LANG_FR;
            else if (l == "de") g_lang = LANG_DE;
            else if (l == "ja") g_lang = LANG_JA;
        } else if (a.rfind("--tab=", 0) == 0) {
            g_tab = std::clamp(std::atoi(a.c_str() + 6), 0, 2);
        } else if (a.rfind("--clip=", 0) == 0) {
            demoClip = a.substr(7);
        } else if (a.rfind("--shot=", 0) == 0) {
            shotPath = a.substr(7);
        } else if (!a.empty() && a[0] != '-') {
            initFiles.push_back(a);
        }
    }

    if (!glfwInit()) return 1;
#ifdef __APPLE__
    const char *glsl_ver = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    const char *glsl_ver = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif

    g_win = glfwCreateWindow(1020, 680, APP_TITLE, nullptr, nullptr);
    if (!g_win) { glfwTerminate(); return 1; }
    glfwSetWindowSizeLimits(g_win, 860, 600, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(g_win);
    glfwSwapInterval(1);
    glfwSetDropCallback(g_win, drop_callback);
    set_window_icon(g_win);
    plat_apply_dark_titlebar(g_win);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr; /* keep folder clean */

    float xscale = 1.0f, yscale = 1.0f;
    glfwGetWindowContentScale(g_win, &xscale, &yscale);
    setup_imgui_style();
    load_fonts(xscale > 0.5f ? xscale : 1.0f);

    ImGui_ImplGlfw_InitForOpenGL(g_win, true);
    ImGui_ImplOpenGL3_Init(glsl_ver);

    g_status = TR(g_has_ffmpeg ? (g_tab == 0 ? S_READY_COMP : (g_tab == 1 ? S_READY_CUT_EMPTY : S_READY_MERGE_EMPTY)) : S_NO_FFMPEG_WARN);
    for (const auto &f : initFiles) add_comp_path(f);
    if (!demoClip.empty()) { g_tab = 1; open_cutter_file(demoClip); }

    int frameCount = 0;
    while (!glfwWindowShouldClose(g_win)) {
        if (!shotPath.empty()) glfwPollEvents();
        else if (P.playing.load()) glfwWaitEventsTimeout(0.008);
        else glfwWaitEventsTimeout(0.05);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        render_ui();

        ImGui::Render();
        int fbw = 0, fbh = 0;
        glfwGetFramebufferSize(g_win, &fbw, &fbh);
        glViewport(0, 0, fbw, fbh);
        glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        if (!shotPath.empty() && ++frameCount >= 4 && fbw > 0 && fbh > 0) {
            int rowStride = (fbw * 3 + 3) & ~3;
            std::vector<unsigned char> px((size_t)rowStride * fbh, 0);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glReadPixels(0, 0, fbw, fbh, GL_RGB, GL_UNSIGNED_BYTE, px.data());
            for (int y = 0; y < fbh; y++) {
                unsigned char *row = px.data() + (size_t)y * rowStride;
                for (int x = 0; x < fbw; x++) std::swap(row[x * 3], row[x * 3 + 2]);
            }
            unsigned char hdr[54] = {'B','M'};
            unsigned int fsz = 54 + (unsigned int)px.size();
            std::memcpy(hdr + 2, &fsz, 4); hdr[10] = 54; hdr[14] = 40;
            std::memcpy(hdr + 18, &fbw, 4); std::memcpy(hdr + 22, &fbh, 4);
            hdr[26] = 1; hdr[28] = 24;
            FILE *fp = std::fopen(shotPath.c_str(), "wb");
            if (fp) { std::fwrite(hdr, 1, 54, fp); std::fwrite(px.data(), 1, px.size(), fp); std::fclose(fp); }
            glfwSetWindowShouldClose(g_win, GLFW_TRUE);
        }
        glfwSwapBuffers(g_win);
    }

    P.stop();
    if (g_busy.load()) plat_kill_active_child();
    if (g_worker.joinable()) g_worker.join();
    K.tex.clear();
    g_crop_tex.clear();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(g_win);
    glfwTerminate();
#ifdef _WIN32
    CoUninitialize();
#endif
    return 0;
}

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    int argc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    std::vector<char *> argv;
    for (int i = 0; i < argc; i++) args.push_back(wide_to_utf8(wargv[i]));
    for (auto &s : args) argv.push_back(&s[0]);
    if (wargv) LocalFree(wargv);
    return main((int)argv.size(), argv.data());
}
#endif
