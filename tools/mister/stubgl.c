// Stand-in for Pinedra's libGL.so.1 under qemu: every call does nothing, so the port's GPU paths run end to end.
#include <stdio.h>
#include <string.h>
static unsigned long long calls;
static void noop(void) { calls++; }
static unsigned next_name = 1;
static void gen(int n, unsigned *out) { for (int i = 0; i < n; i++) out[i] = next_name++; }
int pnd_gl_open(int w, int h) { fprintf(stderr, "[stubgl] open %dx%d\n", w, h); return 1; }
void pnd_gl_swap(void) { static int n; if (++n % 60 == 0) fprintf(stderr, "[stubgl] %d swaps, %llu calls\n", n, calls); }
void pnd_gl_swap_interval(int i) { (void)i; }
double pnd_gl_set_refresh(double r) { return r; }
const unsigned char *glGetString(unsigned e) { (void)e; return (const unsigned char *)"GL_PND_window_vertices"; }
void *pnd_gl_get_proc(const char *name) {
    if (!strcmp(name, "glGenTextures")) return (void *)gen;
    if (!strcmp(name, "glGetString")) return (void *)glGetString;
    return (void *)noop;
}
