/* The table pass of the grey output, plain (a byte a fragment, grey 3 / 4) against packed (four
 * bytes a fragment on an RGBA8 view of a quarter of the width, grey 5), with the real shader
 * sources of our wlroots (tex_rgbx.frag, tex_rgba.frag, common.vert from DIR). Surfaceless-style:
 * EGL on a render node through GBM, GLES 3 (R8 render targets).
 *
 * pack-pass-test DIR [TRIALS]   DIR = wlroots' render/gles2/shaders
 *
 * Per trial: a random 256-byte table (or the identity, or gamma 1.8), T in 0, 4, 8, a random
 * source S and accepted picture ACC, random damage boxes. Check 1: the pixels of the damage are
 * the same bytes from both passes (any ACC). Check 2, the backend's own premise: a target that
 * is right outside the damage (ACC = target = the table over S0, S = S0 changed only inside
 * the damage) is the same, all of it, after both passes; the packed pass redraws whole columns
 * of 4, so this is the case of a pixel it redraws without new damage. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <gbm.h>

#define MAXBOX 12

struct box { int x1, y1, x2, y2; };
static int W, H;
static GLuint prog_old, prog_new;

static uint32_t rng_s = 12345;
static uint32_t rnd(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 17; rng_s ^= rng_s << 5; return rng_s; }

static char *slurp(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *b = malloc(n + 1);
    if (fread(b, 1, n, f) != (size_t)n) exit(2);
    b[n] = 0;
    fclose(f);
    return b;
}

static GLuint compile(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, NULL, log); fprintf(stderr, "shader: %s\n", log); exit(2); }
    return s;
}

static GLuint program(const char *dir, const char *frag)
{
    GLuint p = glCreateProgram();
    char *v = slurp(dir, "common.vert"), *f = slurp(dir, frag);
    glAttachShader(p, compile(GL_VERTEX_SHADER, v));
    glAttachShader(p, compile(GL_FRAGMENT_SHADER, f));
    glBindAttribLocation(p, 0, "pos");
    glLinkProgram(p);
    GLint ok;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { fprintf(stderr, "link %s failed\n", frag); exit(2); }
    return p;
}

static GLuint tex(GLenum ifmt, GLenum fmt, int w, int h, const uint8_t *data)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

/* one pass: grey 3/4 (packed 0) or 5 (packed 1) from src (bytes) with acc (NULL: none) over boxes
 * (in the pass's own pixels) into the initial contents of dst; returns the target bytes */
static void run(bool packed, const uint8_t *lut, int t, const uint8_t *src, const uint8_t *acc, const uint8_t *init,
                const struct box *bx, int nb, uint8_t *out)
{
    int w = packed ? W / 4 : W;
    GLenum ifmt = packed ? GL_RGBA8 : GL_R8, fmt = packed ? GL_RGBA : GL_RED;
    GLuint ts = tex(ifmt, fmt, w, H, src), ta = tex(ifmt, fmt, w, H, acc);
    GLuint td = tex(ifmt, fmt, w, H, init);
    GLuint tl = tex(GL_LUMINANCE, GL_LUMINANCE, 256, 1, lut);
    GLuint fbo;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, td, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "fbo incomplete\n"); exit(2); }
    glViewport(0, 0, w, H);
    glDisable(GL_BLEND);
    GLuint p = packed ? prog_new : prog_old;
    glUseProgram(p);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, ts);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, tl);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, ta);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(glGetUniformLocation(p, "tex"), 0);
    glUniform1i(glGetUniformLocation(p, "glassine_lut"), 1);
    glUniform1i(glGetUniformLocation(p, "glassine_acc"), 2);
    glUniform1f(glGetUniformLocation(p, "alpha"), 1.0f);
    glUniform1f(glGetUniformLocation(p, "glassine_t"), (float)t);
    glUniform1f(glGetUniformLocation(p, "grey"), packed ? 5.0f : t > 0 ? 4.0f : 3.0f);
    static const GLfloat proj[9] = { 2, 0, -1, 0, 2, -1, 0, 0, 1 }, ident[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    glUniformMatrix3fv(glGetUniformLocation(p, "proj"), 1, GL_FALSE, proj);
    glUniformMatrix3fv(glGetUniformLocation(p, "tex_proj"), 1, GL_FALSE, ident);
    glEnableVertexAttribArray(0);
    for (int i = 0; i < nb; i++) {
        float x1 = (float)bx[i].x1 / w, x2 = (float)bx[i].x2 / w, y1 = (float)bx[i].y1 / H, y2 = (float)bx[i].y2 / H;
        GLfloat v[12] = { x1, y1, x2, y1, x1, y2, x2, y1, x2, y2, x1, y2 };
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, v);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, H, fmt, GL_UNSIGNED_BYTE, out);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    GLuint all[4] = { ts, ta, td, tl };
    glDeleteTextures(4, all);
}

static bool inside(const struct box *bx, int nb, int x, int y)
{
    for (int i = 0; i < nb; i++) if (x >= bx[i].x1 && x < bx[i].x2 && y >= bx[i].y1 && y < bx[i].y2) return true;
    return false;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s SHADERDIR [TRIALS]\n", argv[0]); return 2; }
    int trials = argc > 2 ? atoi(argv[2]) : 60;
    const char *node = getenv("RENDER_NODE") ? getenv("RENDER_NODE") : "/dev/dri/renderD128";
    int fd = open(node, O_RDWR);
    if (fd < 0) { perror(node); return 77; }
    struct gbm_device *gbm = gbm_create_device(fd);
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd = (void *)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = gpd(EGL_PLATFORM_GBM_KHR, gbm, NULL);
    EGLint maj, min;
    if (!eglInitialize(dpy, &maj, &min)) { fprintf(stderr, "eglInitialize failed\n"); return 77; }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint ca[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) { fprintf(stderr, "no GLES 3 context\n"); return 77; }
    printf("%s\n", glGetString(GL_RENDERER));
    prog_old = program(argv[1], "tex_rgbx.frag");
    prog_new = program(argv[1], "tex_rgba.frag");

    long checked = 0, bad = 0;
    static const int sizes[][2] = { { 256, 48 }, { 1404, 20 }, { 20, 33 } };
    for (int tr = 0; tr < trials; tr++) {
        W = sizes[tr % 3][0];
        H = sizes[tr % 3][1];
        size_t n = (size_t)W * H;
        uint8_t *S0 = malloc(n), *S = malloc(n), *A = malloc(n), *L0 = malloc(n), *init = malloc(n), *o1 = malloc(n), *o2 = malloc(n);
        uint8_t lut[256];
        int kind = rnd() % 3;
        for (int i = 0; i < 256; i++) lut[i] = kind == 0 ? rnd() : kind == 1 ? i : (uint8_t)(255.0 * __builtin_pow(i / 255.0, 1.8) + 0.5);
        for (size_t i = 0; i < n; i++) {
            S0[i] = rnd();
            if (rnd() % 3 == 0) S0[i] = rnd() % 4 ? 0xff : 0;      /* flat areas */
            L0[i] = lut[S0[i]];
        }
        int nb = 1 + rnd() % MAXBOX;
        struct box bx[MAXBOX], pk[MAXBOX];
        for (int i = 0; i < nb; i++) {
            int x1 = rnd() % W, y1 = rnd() % H;
            bx[i] = (struct box){ x1, y1, x1 + 1 + rnd() % (W - x1), y1 + 1 + rnd() % (H - y1) };
            pk[i] = (struct box){ bx[i].x1 / 4, bx[i].y1, (bx[i].x2 + 3) / 4, bx[i].y2 };
        }
        for (int t = 0; t <= 8; t += 4) {
            /* check 1: any ACC and source; the damage's own pixels */
            for (size_t i = 0; i < n; i++) {
                S[i] = rnd() % 4 ? S0[i] : rnd();
                A[i] = rnd() % 2 ? lut[S[i]] + (int)(rnd() % 13) - 6 : rnd();   /* near the table's value often */
                init[i] = rnd();
            }
            run(false, lut, t, S, A, init, bx, nb, o1);
            run(true, lut, t, S, A, init, pk, nb, o2);
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++)
                    if (inside(bx, nb, x, y)) {
                        checked++;
                        if (o1[(size_t)y * W + x] != o2[(size_t)y * W + x]) {
                            if (bad++ < 10) fprintf(stderr, "check 1: trial %d T %d (%d,%d): plain %u packed %u\n", tr, t, x, y,
                                                    o1[(size_t)y * W + x], o2[(size_t)y * W + x]);
                        }
                    }
            /* check 2: the target right outside the damage; ACC = target; S changes only inside */
            memcpy(S, S0, n);
            for (size_t i = 0; i < n; i++)
                if (inside(bx, nb, i % W, i / W)) S[i] = rnd();
            run(false, lut, t, S, L0, L0, bx, nb, o1);
            run(true, lut, t, S, L0, L0, pk, nb, o2);
            for (size_t i = 0; i < n; i++) {
                checked++;
                if (o1[i] != o2[i]) {
                    if (bad++ < 10) fprintf(stderr, "check 2: trial %d T %d (%zu,%zu): plain %u packed %u\n", tr, t, i % W, i / W, o1[i], o2[i]);
                }
            }
        }
        free(S0); free(S); free(A); free(L0); free(init); free(o1); free(o2);
    }
    printf("%ld bytes compared, %ld different\n", checked, bad);
    return bad ? 1 : 0;
}
