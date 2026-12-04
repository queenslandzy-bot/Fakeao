#include <GLES2/gl2.h>
#include <EGL/egl.h>
#include <android/log.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define EXPORT __attribute__((visibility("default")))
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "FakeAO", __VA_ARGS__)

static GLuint g_prog = 0;
static GLuint g_vbo = 0;

static bool g_enabled = true;
static float g_contrast = 0.25f;   // Menggelapkan suasana agar kontras & mendung
static float g_tintR = 0.72f;      // Campuran warna biru keabuan ala foto ke-2
static float g_tintG = 0.80f;
static float g_tintB = 0.92f;
static float g_tintAmt = 0.30f;    // Kekuatan warna suasana

static const char* VS_SRC = R"(
attribute vec2 a_pos;
void main() {
    gl_Position = vec4(a_pos, 0.0, 1.0);
}
)";

static const char* FS_SRC = R"(
precision mediump float;
uniform float u_contrast;
uniform vec3 u_tint;
uniform float u_tamt;

void main() {
    // Membuat lapisan atmosfer mendung & dingin di atas layar game
    vec3 color = mix(vec3(0.05, 0.06, 0.08), u_tint * 0.45, u_tamt);
    float alpha = clamp(u_contrast + (u_tamt * 0.35), 0.0, 0.75);
    gl_FragColor = vec4(color, alpha);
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

    GLint prevProg = 0, prevVbo = 0;
    GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLboolean prevDepth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVbo);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, w, h);

    glUseProgram(g_prog);
    glUniform1f(glGetUniformLocation(g_prog, "u_contrast"), g_contrast);
    glUniform3f(glGetUniformLocation(g_prog, "u_tint"), g_tintR, g_tintG, g_tintB);
    glUniform1f(glGetUniformLocation(g_prog, "u_tamt"), g_tintAmt);

    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);

    glBindBuffer(GL_ARRAY_BUFFER, prevVbo);
    glUseProgram(prevProg);
    if (!prevBlend) glDisable(GL_BLEND);
    if (prevDepth) glEnable(GL_DEPTH_TEST);
    if (prevScissor) glEnable(GL_SCISSOR_TEST);
}

EXPORT void fakeao_set_enabled(int v) { g_enabled = (v != 0); }
EXPORT void fakeao_set_contrast(float v) { g_contrast = v; }
EXPORT void fakeao_set_tint(float r, float g, float b, float amt) {
    g_tintR = r; g_tintG = g; g_tintB = b; g_tintAmt = amt;
}

EXPORT int fakeao_load(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    int en = 1;
    if (fscanf(f, "enabled=%d\ncontrast=%f\ntint_r=%f\ntint_g=%f\ntint_b=%f\ntint_amt=%f",
               &en, &g_contrast, &g_tintR, &g_tintG, &g_tintB, &g_tintAmt) >= 1) {
        g_enabled = (en != 0);
    }
    fclose(f);
    return 1;
}

EXPORT int fakeao_save(const char* path) {
    FILE* f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "enabled=%d\ncontrast=%.2f\ntint_r=%.2f\ntint_g=%.2f\ntint_b=%.2f\ntint_amt=%.2f\n",
            g_enabled ? 1 : 0, g_contrast, g_tintR, g_tintG, g_tintB, g_tintAmt);
    fclose(f);
    return 1;
}

}
