#pragma once

// The part of GLFW the God of War runtime uses (src/lib/gs/gpu/gs_gl.cpp, its
// non-Windows branch), on EGL for the Switch. There a GLFW "window" is only a
// GL context: the GS thread and its workers each make a hidden 16x16 window
// that shares objects with the game's. Here a window is an EGL context with a
// 16x16 pbuffer, sharing with the one given; the game's own window is the
// Switch's default NWindow (gow_nx_glfw_host). Implemented in
// switch/gow/src/glfw_egl.cpp.

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GLFWwindow GLFWwindow;
typedef struct GLFWmonitor GLFWmonitor;
typedef void (*GLFWglproc)(void);

#define GLFW_TRUE 1
#define GLFW_FALSE 0

#define GLFW_VISIBLE 0x00020004
#define GLFW_CONTEXT_VERSION_MAJOR 0x00022002
#define GLFW_CONTEXT_VERSION_MINOR 0x00022003
#define GLFW_OPENGL_PROFILE 0x00022008
#define GLFW_OPENGL_CORE_PROFILE 0x00032001

int glfwInit(void);
void glfwWindowHint(int hint, int value);
GLFWwindow *glfwCreateWindow(int width, int height, const char *title, GLFWmonitor *monitor, GLFWwindow *share);
void glfwDestroyWindow(GLFWwindow *window);
void glfwMakeContextCurrent(GLFWwindow *window);
GLFWwindow *glfwGetCurrentContext(void);
GLFWglproc glfwGetProcAddress(const char *name);

// Switch only: the game's window (the default NWindow, double buffered), made
// once by the host side (switch/gow/src/raylib_nx.cpp) and current on the
// calling thread; later calls return the same one.
GLFWwindow *gow_nx_glfw_host(void);
// Presents the game's window.
void gow_nx_glfw_swap(GLFWwindow *window);

#ifdef __cplusplus
}
#endif
