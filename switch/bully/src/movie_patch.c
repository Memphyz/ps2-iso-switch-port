/* movie_patch.c -- Video playback for OS_Movie* (ffmpeg software decode)
 *
 * The Android build plays movies through a Java MediaPlayer overlay. Here the
 * file is decoded on a worker thread (libavformat/libavcodec, H.264 + AAC),
 * audio is streamed through OpenAL, and the video frame is drawn over the
 * game's framebuffer just before eglSwapBuffers.
 *
 * Copyright (C) 2026 givethesourceplox, Andy Nguyen, irolup
 *
 * This software may be modified and distributed under the terms
 * of the MIT license.  See the LICENSE file for details.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <AL/al.h>
#include <AL/alc.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>

#include "main.h"
#include "config.h"
#include "so_util.h"
#include "nsp.h"
#include <switch.h>

extern EGLDisplay g_egl_display;
extern EGLSurface g_egl_surface;
extern EGLContext g_egl_context;
extern EGLBoolean eglSwapBuffers_wrapper(EGLDisplay dpy, EGLSurface surface);
extern EGLBoolean eglMakeCurrent_wrapper(EGLDisplay dpy, EGLSurface draw, EGLSurface read, EGLContext ctx);

#define SLOTS 24    // 0.8 s of video, ~33 MB while a movie plays
#define AL_BUFS 48  // 1 s of audio (1024 samples each)
#define AHEAD_S 0.7 // how far the decoder runs ahead of the clock

typedef struct {
  uint8_t *p[3];
  double pts;
  int valid;
} slot_t;

static struct {
  pthread_mutex_t mu;
  pthread_t thr;
  int thr_started;
  volatile int active;    // movie is playing (visible to the game)
  volatile int stop_req;
  volatile int decoder_done;
  volatile int clock_started;
  struct timespec t0;
  float volume;
  int w, h;               // video size
  slot_t ring[SLOTS];
  int head, count;        // ring read index and fill
  // renderer-side state (GL thread)
  int have_frame;
  GLuint tex[3], prog, vbo;
  GLint u_tex[3];
  int tex_w, tex_h;
  int shown, dropped, audio_restarts;
  char path[512];
} M = {.mu = PTHREAD_MUTEX_INITIALIZER};

static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

static double clock_s(void) {
  if (!M.clock_started) return 0.0;
  return now_s() - (M.t0.tv_sec + M.t0.tv_nsec / 1e9);
}

static void start_clock(void) {
  if (!M.clock_started) {
    clock_gettime(CLOCK_MONOTONIC, &M.t0);
    M.clock_started = 1;
  }
}

/* ---------------------------------------------------------------- decoder */

static void free_ring(void) {
  for (int i = 0; i < SLOTS; i++) {
    for (int k = 0; k < 3; k++) { free(M.ring[i].p[k]); M.ring[i].p[k] = NULL; }
    M.ring[i].valid = 0;
  }
  M.head = M.count = 0;
}

static void push_frame(const AVFrame *f, double pts) {
  while (!M.stop_req) {
    pthread_mutex_lock(&M.mu);
    if (M.count < SLOTS) {
      slot_t *s = &M.ring[(M.head + M.count) % SLOTS];
      int w = f->width, h = f->height;
      int pw[3] = {w, (w + 1) / 2, (w + 1) / 2};
      int ph[3] = {h, (h + 1) / 2, (h + 1) / 2};
      for (int k = 0; k < 3; k++) {
        if (!s->p[k]) s->p[k] = malloc((size_t)pw[k] * ph[k]);
        for (int y = 0; y < ph[k]; y++)
          memcpy(s->p[k] + (size_t)y * pw[k], f->data[k] + (size_t)y * f->linesize[k], pw[k]);
      }
      s->pts = pts;
      s->valid = 1;
      M.count++;
      pthread_mutex_unlock(&M.mu);
      return;
    }
    pthread_mutex_unlock(&M.mu);
    usleep(4000);
  }
}

static void al_feed(ALuint src, ALuint *pool, int *npool, const int16_t *pcm, int frames, int rate,
                    int *queued, double pts) {
  ALint done = 0;
  alGetSourcei(src, AL_BUFFERS_PROCESSED, &done);
  while (done-- > 0) {
    ALuint b;
    alSourceUnqueueBuffers(src, 1, &b);
    pool[(*npool)++] = b;
    (*queued)--;
  }
  while (*npool == 0 && !M.stop_req) {
    usleep(4000);
    alGetSourcei(src, AL_BUFFERS_PROCESSED, &done);
    while (done-- > 0) {
      ALuint b;
      alSourceUnqueueBuffers(src, 1, &b);
      pool[(*npool)++] = b;
      (*queued)--;
    }
  }
  if (M.stop_req) return;
  // A source that ran dry is STOPPED, and buffers queued on a stopped source
  // count as already played: the queue would never reach 3 again and the movie
  // would stay silent. Rewind it, and skip what is late to stay in sync.
  ALint was = 0;
  alGetSourcei(src, AL_SOURCE_STATE, &was);
  if (was == AL_STOPPED) {
    alGetSourcei(src, AL_BUFFERS_PROCESSED, &done);
    while (done-- > 0) {
      ALuint old;
      alSourceUnqueueBuffers(src, 1, &old);
      pool[(*npool)++] = old;
      (*queued)--;
    }
    alSourceRewind(src);
    M.audio_restarts++;
  }
  if (was != AL_PLAYING && M.clock_started && pts < clock_s() - 0.02) return;
  ALuint b = pool[--(*npool)];
  alBufferData(b, AL_FORMAT_STEREO16, pcm, frames * 2 * (int)sizeof(int16_t), rate);
  alSourceQueueBuffers(src, 1, &b);
  (*queued)++;
  ALint st;
  alGetSourcei(src, AL_SOURCE_STATE, &st);
  if (st != AL_PLAYING && *queued >= 3) {
    alSourcePlay(src);
    start_clock();
  }
}

static void *decoder_thread(void *arg) {
  (void)arg;
  // core 2: the render thread (1) and the game (0) keep theirs
  svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, 0x7);
  AVFormatContext *fmt = NULL;
  AVCodecContext *vc = NULL, *ac = NULL;
  SwrContext *swr = NULL;
  AVPacket *pkt = av_packet_alloc();
  AVFrame *fr = av_frame_alloc();
  int vi = -1, ai = -1;
  ALuint src = 0, pool[AL_BUFS];
  int npool = 0, queued = 0, have_al = 0;
  int16_t *pcm = NULL;
  int pcm_cap = 0;

  // "file:": without it FFmpeg takes "romfs:" for a protocol, like "http:"
  char url[sizeof(M.path) + 8];
  snprintf(url, sizeof(url), "file:%s", M.path);
  if (avformat_open_input(&fmt, url, NULL, NULL) < 0 || avformat_find_stream_info(fmt, NULL) < 0) {
    debugPrintf("movie: cannot open %s\n", M.path);
    goto out;
  }
  vi = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
  ai = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
  if (vi < 0) goto out;

  {
    const AVCodec *c = avcodec_find_decoder(fmt->streams[vi]->codecpar->codec_id);
    vc = avcodec_alloc_context3(c);
    avcodec_parameters_to_context(vc, fmt->streams[vi]->codecpar);
    vc->thread_count = 1;
    if (avcodec_open2(vc, c, NULL) < 0) goto out;
    M.w = vc->width;
    M.h = vc->height;
  }
  if (ai >= 0 && alcGetCurrentContext()) {
    const AVCodec *c = avcodec_find_decoder(fmt->streams[ai]->codecpar->codec_id);
    ac = avcodec_alloc_context3(c);
    avcodec_parameters_to_context(ac, fmt->streams[ai]->codecpar);
    if (avcodec_open2(ac, c, NULL) == 0) {
      AVChannelLayout out_l = AV_CHANNEL_LAYOUT_STEREO;
      if (swr_alloc_set_opts2(&swr, &out_l, AV_SAMPLE_FMT_S16, ac->sample_rate, &ac->ch_layout,
                              ac->sample_fmt, ac->sample_rate, 0, NULL) == 0 && swr_init(swr) == 0) {
        alGenSources(1, &src);
        alGenBuffers(AL_BUFS, pool);
        npool = AL_BUFS;
        alSourcef(src, AL_GAIN, M.volume);
        have_al = 1;
      }
    }
  }
  debugPrintf("movie: playing %s (%dx%d, audio=%d)\n", M.path, M.w, M.h, have_al);

  while (!M.stop_req && av_read_frame(fmt, pkt) >= 0) {
    AVStream *st = fmt->streams[pkt->stream_index];
    double pt = pkt->pts != AV_NOPTS_VALUE ? pkt->pts * av_q2d(st->time_base) : 0;
#ifdef MOVIE_TEST_STALL
    static int stalled;
    if (!stalled && pt > 20) { stalled = 1; debugPrintf("movie: TEST stall\n"); usleep(3000000); }
#endif
    // don't run more than AHEAD_S ahead of the playback clock
    while (!M.stop_req && M.clock_started && pt - clock_s() > AHEAD_S) usleep(5000);

    if (pkt->stream_index == vi) {
      if (avcodec_send_packet(vc, pkt) >= 0) {
        while (!M.stop_req && avcodec_receive_frame(vc, fr) >= 0) {
          double pts = fr->best_effort_timestamp != AV_NOPTS_VALUE
                           ? fr->best_effort_timestamp * av_q2d(fmt->streams[vi]->time_base) : 0;
          if (fr->format == AV_PIX_FMT_YUV420P || fr->format == AV_PIX_FMT_YUVJ420P)
            push_frame(fr, pts);
          if (!have_al) start_clock();
        }
      }
    } else if (have_al && pkt->stream_index == ai) {
      if (avcodec_send_packet(ac, pkt) >= 0) {
        while (!M.stop_req && avcodec_receive_frame(ac, fr) >= 0) {
          int max = swr_get_out_samples(swr, fr->nb_samples);
          if (max > pcm_cap) {
            pcm = realloc(pcm, (size_t)max * 2 * sizeof(int16_t));
            pcm_cap = max;
          }
          uint8_t *o[1] = {(uint8_t *)pcm};
          int n = swr_convert(swr, o, max, (const uint8_t **)fr->extended_data, fr->nb_samples);
          if (n > 0) {
            const double apts = fr->best_effort_timestamp != AV_NOPTS_VALUE
                                    ? fr->best_effort_timestamp * av_q2d(st->time_base) : pt;
            al_feed(src, pool, &npool, pcm, n, ac->sample_rate, &queued, apts);
          }
        }
      }
    }
    av_packet_unref(pkt);
  }

  if (have_al) {
    ALint end = 0;
    alGetSourcei(src, AL_SOURCE_STATE, &end);
    debugPrintf("movie: audio %s when decoding ended\n", end == AL_PLAYING ? "playing" : "NOT playing");
  }
  // drain: let the audio queue play out
  if (have_al && !M.stop_req) {
    ALint st;
    do {
      usleep(10000);
      alGetSourcei(src, AL_SOURCE_STATE, &st);
    } while (!M.stop_req && st == AL_PLAYING);
  }

out:
  if (have_al) {
    alSourceStop(src);
    alSourcei(src, AL_BUFFER, 0);
    alDeleteSources(1, &src);
    alDeleteBuffers(AL_BUFS, pool);
  }
  free(pcm);
  swr_free(&swr);
  avcodec_free_context(&vc);
  avcodec_free_context(&ac);
  avformat_close_input(&fmt);
  av_frame_free(&fr);
  av_packet_free(&pkt);
  M.decoder_done = 1;
  return NULL;
}

/* ------------------------------------------------------------ GL drawing */

static const char *VS =
    "attribute vec2 p; varying highp vec2 uv;\n"
    "void main(){ uv = vec2(p.x*0.5+0.5, 0.5-p.y*0.5); gl_Position = vec4(p,0.0,1.0); }\n";
static const char *FS =
    "precision highp float; varying highp vec2 uv;\n"
    "uniform sampler2D ty, tu, tv;\n"
    "void main(){\n"
    "  float y = (texture2D(ty,uv).r - 0.0627451) * 1.1643836;\n"
    "  float u = texture2D(tu,uv).r - 0.5;\n"
    "  float v = texture2D(tv,uv).r - 0.5;\n"
    "  gl_FragColor = vec4(y + 1.7927*v, y - 0.2132*u - 0.5329*v, y + 2.1124*u, 1.0);\n"
    "}\n";

static GLuint compile(GLenum type, const char *src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, NULL);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[256];
    glGetShaderInfoLog(s, sizeof(log), NULL, log);
    debugPrintf("movie: shader error: %s\n", log);
  }
  return s;
}

static void gl_init(void) {
  GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS);
  M.prog = glCreateProgram();
  glAttachShader(M.prog, vs);
  glAttachShader(M.prog, fs);
  glBindAttribLocation(M.prog, 0, "p");
  glLinkProgram(M.prog);
  M.u_tex[0] = glGetUniformLocation(M.prog, "ty");
  M.u_tex[1] = glGetUniformLocation(M.prog, "tu");
  M.u_tex[2] = glGetUniformLocation(M.prog, "tv");
  glGenTextures(3, M.tex);
  glGenBuffers(1, &M.vbo);
  static const float quad[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
  GLint old;
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &old);
  glBindBuffer(GL_ARRAY_BUFFER, M.vbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, old);
}

static void gl_free(void) {
  if (!M.prog) return;
  glDeleteProgram(M.prog);
  glDeleteTextures(3, M.tex);
  glDeleteBuffers(1, &M.vbo);
  M.prog = 0;
  M.tex_w = M.tex_h = 0;
}

// Pull the frame that is due and draw it. Called on the thread that owns the GL context.
static void movie_present(void) {
  static double last;
  if (!M.active) return;

  // HOME or sleep stops the audio but not the wall clock: take the gap out,
  // or the picture jumps ahead of the sound
  const double now = now_s();
  if (M.clock_started && M.shown && now - last > 1.0) {
    const double gap = now - last;
    pthread_mutex_lock(&M.mu);
    M.t0.tv_sec += (time_t)gap;
    M.t0.tv_nsec += (long)((gap - (time_t)gap) * 1e9);
    if (M.t0.tv_nsec >= 1000000000L) {
      M.t0.tv_nsec -= 1000000000L;
      M.t0.tv_sec++;
    }
    pthread_mutex_unlock(&M.mu);
    debugPrintf("movie: resumed after %.1f s\n", gap);
  }
  last = now;

  if (!M.prog) gl_init();

  // pick the newest frame whose time has come; the lock is held until it is
  // uploaded so the decoder cannot reuse the slot underneath us
  slot_t *show = NULL;
  pthread_mutex_lock(&M.mu);
  double t = clock_s();
  while (M.count > 0 && M.clock_started && M.ring[M.head].pts <= t) {
    show = &M.ring[M.head];
    M.head = (M.head + 1) % SLOTS;
    M.count--;
    // keep popping only while a newer frame is also due; the popped slot stays
    // valid because the producer writes at (head+count), which we just passed
    if (M.count == 0 || M.ring[M.head].pts > t) break;
    M.dropped++;
  }

  // save GL state we touch
  GLint prog, abuf, fbo, atex, vp[4], cmask[4];
  GLint en0 = 0, a_buf = 0, a_size = 4, a_type = GL_FLOAT, a_norm = 0, a_stride = 0, unpack = 4;
  GLvoid *a_ptr = NULL;
  GLint tb[3];
  GLboolean sc = glIsEnabled(GL_SCISSOR_TEST), bl = glIsEnabled(GL_BLEND), dt = glIsEnabled(GL_DEPTH_TEST),
            cf = glIsEnabled(GL_CULL_FACE), st = glIsEnabled(GL_STENCIL_TEST), di = glIsEnabled(GL_DITHER);
  glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &abuf);
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &atex);
  glGetIntegerv(GL_VIEWPORT, vp);
  glGetIntegerv(GL_COLOR_WRITEMASK, cmask);
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &en0);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &a_buf);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_SIZE, &a_size);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_TYPE, &a_type);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &a_norm);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &a_stride);
  glGetVertexAttribPointerv(0, GL_VERTEX_ATTRIB_ARRAY_POINTER, &a_ptr);
  for (int i = 0; i < 3; i++) {
    glActiveTexture(GL_TEXTURE0 + i);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tb[i]);
  }

  EGLint sw = 1920, sh = 1080;
  eglQuerySurface(g_egl_display, g_egl_surface, EGL_WIDTH, &sw);
  eglQuerySurface(g_egl_display, g_egl_surface, EGL_HEIGHT, &sh);

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_STENCIL_TEST);
  glDisable(GL_DITHER);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glViewport(0, 0, sw, sh);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);

  if (show && show->valid) {
    int w = M.w, h = M.h, pw[3] = {w, (w + 1) / 2, (w + 1) / 2}, ph[3] = {h, (h + 1) / 2, (h + 1) / 2};
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int i = 0; i < 3; i++) {
      glActiveTexture(GL_TEXTURE0 + i);
      glBindTexture(GL_TEXTURE_2D, M.tex[i]);
      if (M.tex_w != w || M.tex_h != h) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, pw[i], ph[i], 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
      }
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, pw[i], ph[i], GL_LUMINANCE, GL_UNSIGNED_BYTE, show->p[i]);
    }
    M.tex_w = w;
    M.tex_h = h;
    M.have_frame = 1;
    M.shown++;
  }
  pthread_mutex_unlock(&M.mu);

  if (M.have_frame && M.w > 0 && M.h > 0) {
    // letterbox to keep the aspect ratio
    int vw = sw, vh = sw * M.h / M.w;
    if (vh > sh) { vh = sh; vw = sh * M.w / M.h; }
    glViewport((sw - vw) / 2, (sh - vh) / 2, vw, vh);
    glUseProgram(M.prog);
    for (int i = 0; i < 3; i++) {
      glActiveTexture(GL_TEXTURE0 + i);
      glBindTexture(GL_TEXTURE_2D, M.tex[i]);
      glUniform1i(M.u_tex[i], i);
    }
    glBindBuffer(GL_ARRAY_BUFFER, M.vbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (const void *)0);
    glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

  // restore
  glBindBuffer(GL_ARRAY_BUFFER, a_buf);
  glVertexAttribPointer(0, a_size, a_type, a_norm, a_stride, a_ptr);
  if (en0) glEnableVertexAttribArray(0); else glDisableVertexAttribArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, abuf);
  glUseProgram(prog);
  for (int i = 0; i < 3; i++) {
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, tb[i]);
  }
  glActiveTexture(atex);
  glPixelStorei(GL_UNPACK_ALIGNMENT, unpack);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glViewport(vp[0], vp[1], vp[2], vp[3]);
  glColorMask(cmask[0], cmask[1], cmask[2], cmask[3]);
  if (sc) glEnable(GL_SCISSOR_TEST);
  if (bl) glEnable(GL_BLEND);
  if (dt) glEnable(GL_DEPTH_TEST);
  if (cf) glEnable(GL_CULL_FACE);
  if (st) glEnable(GL_STENCIL_TEST);
  if (di) glEnable(GL_DITHER);

  // end of stream: decoder finished and nothing left to show
  if (M.decoder_done) {
    pthread_mutex_lock(&M.mu);
    int left = M.count;
    pthread_mutex_unlock(&M.mu);
    if (left == 0) {
      M.active = 0;
      gl_free();
    }
  }
}

// Called from eglSwapBuffers_wrapper right before the real swap.
void movie_draw_frame(void) {
  if (M.active) movie_present();
}

int movie_is_active(void) { return M.active; }

/* ------------------------------------------------------------- game API */

static void movie_stop_internal(void) {
  if (M.thr_started) {
    M.stop_req = 1;
    pthread_join(M.thr, NULL);
    M.thr_started = 0;
    debugPrintf("movie: ended at %.1f s, %d frames shown, %d dropped, %d audio restarts\n", clock_s(), M.shown, M.dropped, M.audio_restarts);
  }
  M.active = 0;
  M.stop_req = 0;
  free_ring();
}

// The game asks for its skip button in its video loop, but nothing refreshes
// the gamepad there, so read the pad here. A, B or + skips.
static PadState s_pad;
static int skip_pressed(void) {
  static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; // polled from two threads
  pthread_mutex_lock(&mu);
  padUpdate(&s_pad);
  const int skip = (padGetButtonsDown(&s_pad) & (HidNpadButton_A | HidNpadButton_B | HidNpadButton_Plus)) != 0;
  pthread_mutex_unlock(&mu);
  return skip;
}

static int movie_start(const char *file, float volume) {
  movie_stop_internal();
  const char *base = strrchr(file, '/');
  base = base ? base + 1 : file;
  // FFmpeg opens the file by itself, past the fopen wrap: give it the real path
  snprintf(M.path, sizeof(M.path), "romfs:/assets/movies/%s", base);
  if (!nsp_has_romfs() || access(M.path, R_OK) != 0)
    snprintf(M.path, sizeof(M.path), "assets/movies/%s", base);
  if (access(M.path, R_OK) != 0) {
    debugPrintf("movie: %s not found (copy assets/movies from the APK); skipping\n", M.path);
    return 0;
  }
  padInitializeAny(&s_pad);
  padUpdate(&s_pad); // a button already held does not skip
  M.volume = volume > 0 ? volume : 1.0f;
  M.decoder_done = 0;
  M.clock_started = 0;
  M.have_frame = 0;
  M.shown = M.dropped = M.audio_restarts = 0;
  M.w = M.h = 0;
  M.active = 1;
  if (pthread_create(&M.thr, NULL, decoder_thread, NULL) != 0) {
    M.active = 0;
    return 0;
  }
  M.thr_started = 1;
  return 1;
}

int OS_MoviePlay(const char *file, int a2, int a3, float volume) {
  debugPrintf("OS_MoviePlay(%s)\n", file);
  return movie_start(file, volume);
}

int OS_MoviePlayinWindow(const char *file, int x, int y, int w, int h, int a6, int a7, float volume) {
  debugPrintf("OS_MoviePlayinWindow(%s) -> fullscreen\n", file);
  return movie_start(file, volume);
}

void OS_MovieStop(void) {
  debugPrintf("OS_MovieStop\n");
  movie_stop_internal();
}

// The game polls this in a loop on its own thread while the movie runs. In the
// Android build the Java overlay does the drawing; here, if this thread owns
// the GL context, draw and swap from here so the picture keeps updating.
int OS_MovieIsPlaying(int *loops) {
  (void)loops;
  if (!M.active) return 0;
  if (skip_pressed()) {
    M.active = 0; // the game then calls OS_MovieStop
    return 0;
  }
  if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
    eglSwapBuffers_wrapper(g_egl_display, g_egl_surface);
  } else if (eglMakeCurrent_wrapper(g_egl_display, g_egl_surface, g_egl_surface, g_egl_context)) {
    // the game releases the context before playing a movie: take it for one
    // draw+swap, then hand it back
    eglSwapBuffers_wrapper(g_egl_display, g_egl_surface);
    eglMakeCurrent_wrapper(g_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  }
  return M.active;
}

void patch_movie(void) {
  hook_arm64(so_find_addr("_Z12OS_MoviePlayPKcbbf"), (uintptr_t)OS_MoviePlay);
  hook_arm64(so_find_addr("_Z20OS_MoviePlayinWindowPKciiiibbf"), (uintptr_t)OS_MoviePlayinWindow);
  hook_arm64(so_find_addr("_Z12OS_MovieStopv"), (uintptr_t)OS_MovieStop);
  hook_arm64(so_find_addr("_Z17OS_MovieIsPlayingPi"), (uintptr_t)OS_MovieIsPlaying);
}
