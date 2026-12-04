#include <GLES2/gl2.h>
#include <EGL/egl.h>
#include <android/log.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

#define EXPORT __attribute__((visibility("default")))
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "FakeAO", __VA_ARGS__)

static GLuint g_prog = 0;
static GLuint g_tex = 0;
static GLuint g_vbo = 0;
static int g_texW = 0, g_texH = 0;

static bool g_enabled = true;
static float g_intensity = 0.85f;
static float g_radius = 2.5f;
static float g_contrast = 1.15f;
static float g_desat = 0.28f;
static float g_sharp = 0.35f;
static float g_tintR = 0.94f;
static float g_tintG = 0.97f;
static float g_tintB = 1.03f;

static const char* VS_SRC = R"(
attribute vec2 a_pos;
varying vec2 v_uv;
void main() {
    v_uv = a_pos * 0.5 + 0.5;
    gl_Position = vec4(a_pos, 0.0, 1.0);
}
)";

static const char* FS_SRC = R"(
precision mediump float;
varying vec2 v_uv;
uniform sampler2D u_tex;
uniform vec2 u_texel;
uniform float u_int;
uniform float u_rad;
uniform float u_contrast;
uniform float u_desat;
uniform float u_sharp;
uniform vec3 u_tint;

float getLuma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec3 base = texture2D(u_tex, v_uv).rgb;

    // 1. Sharpening ringan (1 piksel sekitar)
    vec3 sN = texture2D(u_tex, v_uv + vec2(0.0, u_texel.y)).rgb;
    vec3 sS = texture2D(u_tex, v_uv - vec2(0.0, u_texel.y)).rgb;
    vec3 sE = texture2D(u_tex, v_uv + vec2(u_texel.x, 0.0)).rgb;
    vec3 sW = texture2D(u_tex, v_uv - vec2(u_texel.x, 0.0)).rgb;
    vec3 blur1 = (sN + sS + sE + sW) * 0.25;
    vec3 sharpCol = base + (base - blur1) * u_sharp;

    // 2. Fake AO (sampling sesuai radius)
    float lumaC = getLuma(base);
    vec2 off = u_texel * u_rad;
    float l1 = getLuma(texture2D(u_tex, v_uv + vec2(off.x, 0.0)).rgb);
    float l2 = getLuma(texture2D(u_tex, v_uv - vec2(off.x, 0.0)).rgb);
    float l3 = getLuma(texture2D(u_tex, v_uv + vec2(0.0, off.y)).rgb);
    float l4 = getLuma(texture2D(u_tex, v_uv - vec2(0.0, off.y)).rgb);

    float avgLuma = (l1 + l2 + l3 + l4) * 0.25;
    float diff = max(0.0, avgLuma - lumaC);
    float ao = clamp(1.0 - (diff * u_int * 6.5), 0.35, 1.0);

    vec3 col = sharpCol * ao;

    // 3. Color Grading (Desaturasi, Kontras, & Tint)
    float gray = getLuma(col);
    col = mix(col, vec3(gray), u_desat);
    col = (col - 0.5) * u_contrast + 0.5;
    col *= u_tint;

    gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)";

static GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, 512, nullptr, log);
        LOGI("Shader error: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

extern "C" {

EXPORT int fakeao_install() {
    if (g_prog != 0) return 1;
    GLuint vs = compileShader(GL_VERTEX_SHADER, VS_SRC);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, FS_SRC);
    if (!vs || !fs) return 0;

    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs);
    glAttachShader(g_prog, fs);
    glBindAttribLocation(g_prog, 0, "a_pos");
    glLinkProgram(g_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        glDeleteProgram(g_prog);
        g_prog = 0;
        return 0;
    }

    const float quad[] = { -1.f, -1.f,  1.f, -1.f,  -1.f, 1.f,  1.f, 1.f };
    glGenBuffers(1, &g_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glGenTextures(1, &g_tex);
    glBindTexture(GL_TEXTURE_2D, g_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    return 1;
}

EXPORT void fakeao_render() {
    if (!g_enabled) return;
    if (g_prog == 0 && !fakeao_install()) return;

    EGLDisplay dpy = eglGetCurrentDisplay();
    EGLSurface surf = eglGetCurrentSurface(EGL_DRAW);
    if (dpy == EGL_NO_DISPLAY || surf == EGL_NO_SURFACE) return;

    EGLint w = 0, h = 0;
    eglQuerySurface(dpy, surf, EGL_WIDTH, &w);
    eglQuerySurface(dpy, surf, EGL_HEIGHT, &h);
    if (w <= 0 || h <= 0) return;

    GLint prevProg = 0, prevTex = 0, prevVbo = 0;
    GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLboolean prevDepth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVbo);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_tex);
    if (g_texW != w || g_texH != h) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        g_texW = w;
        g_texH = h;
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, h);

    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, w, h);

    glUseProgram(g_prog);
    glUniform1i(glGetUniformLocation(g_prog, "u_tex"), 0);
    glUniform2f(glGetUniformLocation(g_prog, "u_texel"), 1.0f / (float)w, 1.0f / (float)h);
    glUniform1f(glGetUniformLocation(g_prog, "u_int"), g_intensity);
    glUniform1f(glGetUniformLocation(g_prog, "u_rad"), g_radius);
    glUniform1f(glGetUniformLocation(g_prog, "u_contrast"), g_contrast);
    glUniform1f(glGetUniformLocation(g_prog, "u_desat"), g_desat);
    glUniform1f(glGetUniformLocation(g_prog, "u_sharp"), g_sharp);
    glUniform3f(glGetUniformLocation(g_prog, "u_tint"), g_tintR, g_tintG, g_tintB);

    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);

    glBindBuffer(GL_ARRAY_BUFFER, prevVbo);
    glBindTexture(GL_TEXTURE_2D, prevTex);
    glUseProgram(prevProg);
    if (prevBlend) glEnable(GL_BLEND);
    if (prevDepth) glEnable(GL_DEPTH_TEST);
    if (prevScissor) glEnable(GL_SCISSOR_TEST);
}

EXPORT void fakeao_set_enabled(int v) { g_enabled = (v != 0); }
EXPORT void fakeao_set_intensity(float v) { g_intensity = v; }
EXPORT void fakeao_set_radius(float v) { g_radius = v; }
EXPORT void fakeao_set_grading(float contrast, float desat, float sharp) {
    g_contrast = contrast;
    g_desat = desat;
    g_sharp = sharp;
}
EXPORT void fakeao_set_tint(float r, float g, float b) {
    g_tintR = r;
    g_tintG = g;
    g_tintB = b;
}

EXPORT int fakeao_load(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    int en = 1;
    if (fscanf(f, "enabled=%d\nintensity=%f\nradius=%f\ncontrast=%f\ndesat=%f\nsharp=%f\ntint_r=%f\ntint_g=%f\ntint_b=%f",
               &en, &g_intensity, &g_radius, &g_contrast, &g_desat, &g_sharp, &g_tintR, &g_tintG, &g_tintB) >= 1) {
        g_enabled = (en != 0);
    }
    fclose(f);
    return 1;
}

EXPORT int fakeao_save(const char* path) {
    FILE* f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "enabled=%d\nintensity=%.2f\nradius=%.2f\ncontrast=%.2f\ndesat=%.2f\nsharp=%.2f\ntint_r=%.2f\ntint_g=%.2f\ntint_b=%.2f\n",
            g_enabled ? 1 : 0, g_intensity, g_radius, g_contrast, g_desat, g_sharp, g_tintR, g_tintG, g_tintB);
    fclose(f);
    return 1;
}

}
