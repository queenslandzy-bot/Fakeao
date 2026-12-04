// fakeao: vignette + tint overlay (fake AO) untuk GLES2, arm64.
// Dua mode:
//   1) fakeao_install()  -> hook eglSwapBuffers pakai Dobby
//   2) fakeao_render()   -> dipanggil manual dari Lua tiap frame (tanpa hook)
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/log.h>
#include <dlfcn.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include "dobby.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "fakeao", __VA_ARGS__)
#define API extern "C" __attribute__((visibility("default")))

namespace {

std::atomic<int>   g_enabled{1};
std::atomic<float> g_intensity{0.55f};
std::atomic<float> g_radius{0.35f};
std::atomic<float> g_tr{0.95f}, g_tg{0.88f}, g_tb{0.80f};
std::atomic<float> g_tamt{0.06f};

struct {
  EGLContext ctx = EGL_NO_CONTEXT;
  GLuint prog = 0;
  GLint uInt = -1, uRad = -1, uAspect = -1, uTint = -1, uTamt = -1;
} gl;

const char* VS =
  "attribute vec2 p; varying vec2 uv;"
  "void main(){ uv = p*0.5+0.5; gl_Position = vec4(p,0.0,1.0); }";

const char* FS =
  "precision mediump float;"
  "varying vec2 uv;"
  "uniform float u_int; uniform float u_rad; uniform float u_aspect;"
  "uniform vec3 u_tint; uniform float u_tamt;"
  "void main(){"
  "  vec2 d = uv - 0.5; d.x *= u_aspect;"
  "  float r = length(d) / (0.5*sqrt(u_aspect*u_aspect+1.0));"
  "  float vig = smoothstep(u_rad, 1.0, r) * u_int;"
  "  float keep = (1.0-u_tamt) * (1.0-vig);"
  "  float a = 1.0 - keep;"
  "  vec3 col = u_tint * u_tamt * (1.0-vig) / max(a, 0.0001);"
  "  gl_FragColor = vec4(col, a);"
  "}";

GLuint compile(GLenum type, const char* src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char buf[512]; glGetShaderInfoLog(s, 512, nullptr, buf); LOG("shader: %s", buf); glDeleteShader(s); return 0; }
  return s;
}

GLuint build() {
  GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS);
  if (!vs || !fs) return 0;
  GLuint p = glCreateProgram();
  glAttachShader(p, vs); glAttachShader(p, fs);
  glBindAttribLocation(p, 0, "p");
  glLinkProgram(p);
  glDeleteShader(vs); glDeleteShader(fs);
  GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { LOG("link failed"); glDeleteProgram(p); return 0; }
  gl.uInt = glGetUniformLocation(p, "u_int");
  gl.uRad = glGetUniformLocation(p, "u_rad");
  gl.uAspect = glGetUniformLocation(p, "u_aspect");
  gl.uTint = glGetUniformLocation(p, "u_tint");
  gl.uTamt = glGetUniformLocation(p, "u_tamt");
  return p;
}

void render(EGLDisplay dpy, EGLSurface surf) {
  if (!g_enabled.load()) return;
  EGLContext c = eglGetCurrentContext();
  if (c == EGL_NO_CONTEXT) return;
  if (!dpy) dpy = eglGetCurrentDisplay();
  if (!surf) surf = eglGetCurrentSurface(EGL_DRAW);

  if (c != gl.ctx) { gl.ctx = c; gl.prog = build(); }
  if (!gl.prog) return;

  EGLint w = 0, h = 0;
  eglQuerySurface(dpy, surf, EGL_WIDTH, &w);
  eglQuerySurface(dpy, surf, EGL_HEIGHT, &h);
  if (w <= 0 || h <= 0) return;

  // --- simpan state ---
  GLint prog, abuf, fbo, vp[4], attr0;
  GLint bsrc, bdst, bsrcA, bdstA;
  GLboolean cm[4];
  GLboolean blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST),
            cull = glIsEnabled(GL_CULL_FACE), scis = glIsEnabled(GL_SCISSOR_TEST),
            sten = glIsEnabled(GL_STENCIL_TEST);
  glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &abuf);
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
  glGetIntegerv(GL_VIEWPORT, vp);
  glGetIntegerv(GL_BLEND_SRC_RGB, &bsrc);
  glGetIntegerv(GL_BLEND_DST_RGB, &bdst);
  glGetIntegerv(GL_BLEND_SRC_ALPHA, &bsrcA);
  glGetIntegerv(GL_BLEND_DST_ALPHA, &bdstA);
  glGetBooleanv(GL_COLOR_WRITEMASK, cm);
  glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &attr0);

  // --- gambar ---
  static const float quad[] = {-1,-1, 1,-1, -1,1, 1,1};
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, w, h);
  glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
  glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glEnable(GL_BLEND);
  glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
  glUseProgram(gl.prog);
  glUniform1f(gl.uInt, g_intensity.load());
  glUniform1f(gl.uRad, g_radius.load());
  glUniform1f(gl.uAspect, (float)w / (float)h);
  glUniform3f(gl.uTint, g_tr.load(), g_tg.load(), g_tb.load());
  glUniform1f(gl.uTamt, g_tamt.load());
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

  // --- restore state ---
  if (!attr0) glDisableVertexAttribArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, abuf);
  glUseProgram(prog);
  glBlendFuncSeparate(bsrc, bdst, bsrcA, bdstA);
  glColorMask(cm[0], cm[1], cm[2], cm[3]);
  if (!blend) glDisable(GL_BLEND);
  if (depth) glEnable(GL_DEPTH_TEST);
  if (cull) glEnable(GL_CULL_FACE);
  if (scis) glEnable(GL_SCISSOR_TEST);
  if (sten) glEnable(GL_STENCIL_TEST);
  glViewport(vp[0], vp[1], vp[2], vp[3]);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
}

typedef EGLBoolean (*swap_t)(EGLDisplay, EGLSurface);
swap_t orig_swap = nullptr;
bool installed = false;

EGLBoolean hook_swap(EGLDisplay d, EGLSurface s) {
  render(d, s);
  return orig_swap(d, s);
}

} // namespace

// ================= API untuk Lua (ffi) =================

API int fakeao_install() {
  if (installed) return 1;
  void* addr = dlsym(RTLD_DEFAULT, "eglSwapBuffers");
  if (!addr) { LOG("eglSwapBuffers not found"); return 0; }
  int r = DobbyHook(addr, (dobby_dummy_func_t)hook_swap, (dobby_dummy_func_t*)&orig_swap);
  installed = (r == 0);
  LOG("hook result=%d", r);
  return installed ? 1 : 0;
}

API void fakeao_render() { render(nullptr, nullptr); }  // mode tanpa hook
API void fakeao_set_enabled(int v)     { g_enabled = v; }
API void fakeao_set_intensity(float v) { g_intensity = v; }
API void fakeao_set_radius(float v)    { g_radius = v; }
API void fakeao_set_tint(float r, float g, float b, float amt) {
  g_tr = r; g_tg = g; g_tb = b; g_tamt = amt;
}

// ================= Config .ini =================

API int fakeao_load(const char* path) {
  std::ifstream f(path);
  if (!f) return 0;
  std::string line;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == 0x23 || line[0] == 0x3b) continue;
    auto eq = line.find(0x3d);
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    float x = (float)atof(v.c_str());
    if (k == "enabled") g_enabled = (int)x;
    else if (k == "intensity") g_intensity = x;
    else if (k == "radius") g_radius = x;
    else if (k == "tint_r") g_tr = x;
    else if (k == "tint_g") g_tg = x;
    else if (k == "tint_b") g_tb = x;
    else if (k == "tint_amount") g_tamt = x;
  }
  return 1;
}

API int fakeao_save(const char* path) {
  std::ofstream f(path);
  if (!f) return 0;
  f << "enabled=" << g_enabled.load() << "\n"
    << "intensity=" << g_intensity.load() << "\n"
    << "radius=" << g_radius.load() << "\n"
    << "tint_r=" << g_tr.load() << "\n"
    << "tint_g=" << g_tg.load() << "\n"
    << "tint_b=" << g_tb.load() << "\n"
    << "tint_amount=" << g_tamt.load() << "\n";
  return 1;
}
