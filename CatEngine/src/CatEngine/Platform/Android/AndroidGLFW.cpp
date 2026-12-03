// ---------------------------------------------------------------------------------------------
// GLFW on Android: the calls the engine and ImGui's GLFW backend make, on NativeActivity
// (android_native_app_glue). There's one window, the activity's, always full screen; Vulkan only.
//
//   - Touch is the mouse: the first finger moves the cursor and holds the left button.
//   - A mouse or touchpad works as one (buttons, wheel); a keyboard's keys are GLFW's keys, and
//     the Back button is Escape.
//   - The window goes away while the app is in the background: glfwPollEvents waits until it's
//     back, and the renderer moves onto the new one (VulkanContext::OnWindowSurfaceReplaced).
//   - The activity finishing (or the system closing it) is the window's close request.
// ---------------------------------------------------------------------------------------------

#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/Platform/Android/AndroidApp.h"
#include "CatEngine/Platform/Vulkan/VulkanContext.h"

#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>

#include <GLFW/glfw3.h>

#include <android/input.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>

#include <ctime>
#include <utility>

struct GLFWwindow {
  ANativeWindow *Native = nullptr;
  int Width = 0, Height = 0; // what the callbacks were last told
  void *UserPointer = nullptr;
  bool Focused = true;
  bool CloseRequested = false;
  double CursorX = 0.0, CursorY = 0.0;
  bool Buttons[GLFW_MOUSE_BUTTON_LAST + 1] = {};
  bool Keys[GLFW_KEY_LAST + 1] = {};
  int CursorMode = GLFW_CURSOR_NORMAL;
  std::string Title;

  GLFWwindowsizefun SizeCallback = nullptr;
  GLFWwindowclosefun CloseCallback = nullptr;
  GLFWwindowfocusfun FocusCallback = nullptr;
  GLFWwindowposfun PosCallback = nullptr;
  GLFWkeyfun KeyCallback = nullptr;
  GLFWcharfun CharCallback = nullptr;
  GLFWmousebuttonfun MouseButtonCallback = nullptr;
  GLFWcursorposfun CursorPosCallback = nullptr;
  GLFWcursorenterfun CursorEnterCallback = nullptr;
  GLFWscrollfun ScrollCallback = nullptr;
  GLFWdropfun DropCallback = nullptr;
};
struct GLFWmonitor {
  GLFWvidmode Mode{};
};
struct GLFWcursor {
  int Shape = 0;
};

namespace {

struct State {
  GLFWwindow *Window = nullptr;
  GLFWmonitor Monitor;
  bool HadWindow = false; // (a window after the first is a replacement)
  timespec Start{};
  int ClientApi = GLFW_OPENGL_API;
  std::string Clipboard;
  GLFWerrorfun ErrorCallback = nullptr;
  GLFWmonitorfun MonitorCallback = nullptr;
};
State s;

void Error(int code, const char *description) {
  if (s.ErrorCallback)
    s.ErrorCallback(code, description);
}

android_app *App() { return CatEngine::Android::GetApp(); }

// ---- Input ----

int TranslateKey(int32_t key) {
  if (key >= AKEYCODE_A && key <= AKEYCODE_Z)
    return GLFW_KEY_A + (key - AKEYCODE_A);
  if (key >= AKEYCODE_0 && key <= AKEYCODE_9)
    return GLFW_KEY_0 + (key - AKEYCODE_0);
  if (key >= AKEYCODE_F1 && key <= AKEYCODE_F12)
    return GLFW_KEY_F1 + (key - AKEYCODE_F1);
  switch (key) {
  case AKEYCODE_BACK: return GLFW_KEY_ESCAPE; // (Android's Back: a game's "back" or "pause")
  case AKEYCODE_ESCAPE: return GLFW_KEY_ESCAPE;
  case AKEYCODE_SPACE: return GLFW_KEY_SPACE;
  case AKEYCODE_ENTER: return GLFW_KEY_ENTER;
  case AKEYCODE_NUMPAD_ENTER: return GLFW_KEY_KP_ENTER;
  case AKEYCODE_DEL: return GLFW_KEY_BACKSPACE;
  case AKEYCODE_FORWARD_DEL: return GLFW_KEY_DELETE;
  case AKEYCODE_TAB: return GLFW_KEY_TAB;
  case AKEYCODE_DPAD_UP: return GLFW_KEY_UP;
  case AKEYCODE_DPAD_DOWN: return GLFW_KEY_DOWN;
  case AKEYCODE_DPAD_LEFT: return GLFW_KEY_LEFT;
  case AKEYCODE_DPAD_RIGHT: return GLFW_KEY_RIGHT;
  case AKEYCODE_SHIFT_LEFT: return GLFW_KEY_LEFT_SHIFT;
  case AKEYCODE_SHIFT_RIGHT: return GLFW_KEY_RIGHT_SHIFT;
  case AKEYCODE_CTRL_LEFT: return GLFW_KEY_LEFT_CONTROL;
  case AKEYCODE_CTRL_RIGHT: return GLFW_KEY_RIGHT_CONTROL;
  case AKEYCODE_ALT_LEFT: return GLFW_KEY_LEFT_ALT;
  case AKEYCODE_ALT_RIGHT: return GLFW_KEY_RIGHT_ALT;
  case AKEYCODE_MOVE_HOME: return GLFW_KEY_HOME;
  case AKEYCODE_MOVE_END: return GLFW_KEY_END;
  case AKEYCODE_PAGE_UP: return GLFW_KEY_PAGE_UP;
  case AKEYCODE_PAGE_DOWN: return GLFW_KEY_PAGE_DOWN;
  case AKEYCODE_INSERT: return GLFW_KEY_INSERT;
  case AKEYCODE_COMMA: return GLFW_KEY_COMMA;
  case AKEYCODE_PERIOD: return GLFW_KEY_PERIOD;
  case AKEYCODE_MINUS: return GLFW_KEY_MINUS;
  case AKEYCODE_EQUALS: return GLFW_KEY_EQUAL;
  case AKEYCODE_LEFT_BRACKET: return GLFW_KEY_LEFT_BRACKET;
  case AKEYCODE_RIGHT_BRACKET: return GLFW_KEY_RIGHT_BRACKET;
  case AKEYCODE_BACKSLASH: return GLFW_KEY_BACKSLASH;
  case AKEYCODE_SEMICOLON: return GLFW_KEY_SEMICOLON;
  case AKEYCODE_APOSTROPHE: return GLFW_KEY_APOSTROPHE;
  case AKEYCODE_SLASH: return GLFW_KEY_SLASH;
  case AKEYCODE_GRAVE: return GLFW_KEY_GRAVE_ACCENT;
  default: return GLFW_KEY_UNKNOWN;
  }
}

// The character a key types (plain US ASCII: the system's key maps need Java).
unsigned int TypedCharacter(int key, bool shift) {
  if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
    return (unsigned int)((shift ? 'A' : 'a') + (key - GLFW_KEY_A));
  if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9 && !shift)
    return (unsigned int)('0' + (key - GLFW_KEY_0));
  switch (key) {
  case GLFW_KEY_SPACE: return ' ';
  case GLFW_KEY_COMMA: return shift ? '<' : ',';
  case GLFW_KEY_PERIOD: return shift ? '>' : '.';
  case GLFW_KEY_MINUS: return shift ? '_' : '-';
  case GLFW_KEY_EQUAL: return shift ? '+' : '=';
  case GLFW_KEY_SLASH: return shift ? '?' : '/';
  case GLFW_KEY_SEMICOLON: return shift ? ':' : ';';
  case GLFW_KEY_APOSTROPHE: return shift ? '"' : '\'';
  default: return 0;
  }
}

void SetButton(GLFWwindow *w, int button, bool down) {
  if (w->Buttons[button] == down)
    return;
  w->Buttons[button] = down;
  if (w->MouseButtonCallback)
    w->MouseButtonCallback(w, button, down ? GLFW_PRESS : GLFW_RELEASE, 0);
}

void MoveCursor(GLFWwindow *w, double x, double y) {
  if (x == w->CursorX && y == w->CursorY)
    return;
  w->CursorX = x;
  w->CursorY = y;
  if (w->CursorPosCallback)
    w->CursorPosCallback(w, x, y);
}

int32_t OnInput(android_app *, AInputEvent *event) {
  GLFWwindow *w = s.Window;
  if (!w)
    return 0;
  if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY) {
    const int32_t action = AKeyEvent_getAction(event);
    const int key = TranslateKey(AKeyEvent_getKeyCode(event));
    if (key == GLFW_KEY_UNKNOWN)
      return 0; // (volume and the rest: the system's)
    const bool shift = (AKeyEvent_getMetaState(event) & AMETA_SHIFT_ON) != 0;
    const bool repeat = AKeyEvent_getRepeatCount(event) > 0;
    if (action == AKEY_EVENT_ACTION_DOWN) {
      w->Keys[key] = true;
      if (w->KeyCallback)
        w->KeyCallback(w, key, 0, repeat ? GLFW_REPEAT : GLFW_PRESS, shift ? GLFW_MOD_SHIFT : 0);
      if (const unsigned int c = TypedCharacter(key, shift); c && w->CharCallback)
        w->CharCallback(w, c);
    } else if (action == AKEY_EVENT_ACTION_UP) {
      w->Keys[key] = false;
      if (w->KeyCallback)
        w->KeyCallback(w, key, 0, GLFW_RELEASE, shift ? GLFW_MOD_SHIFT : 0);
    }
    return 1;
  }
  if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION)
    return 0;

  const int32_t source = AInputEvent_getSource(event);
  const int32_t action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
  const double x = AMotionEvent_getX(event, 0), y = AMotionEvent_getY(event, 0);
  if ((source & AINPUT_SOURCE_MOUSE) == AINPUT_SOURCE_MOUSE) {
    // A mouse: its buttons as they are, its wheel.
    MoveCursor(w, x, y);
    if (action == AMOTION_EVENT_ACTION_SCROLL) {
      const float h = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HSCROLL, 0);
      const float v = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_VSCROLL, 0);
      if (w->ScrollCallback)
        w->ScrollCallback(w, h, v);
      return 1;
    }
    const int32_t buttons = AMotionEvent_getButtonState(event);
    SetButton(w, GLFW_MOUSE_BUTTON_LEFT, buttons & AMOTION_EVENT_BUTTON_PRIMARY);
    SetButton(w, GLFW_MOUSE_BUTTON_RIGHT, buttons & AMOTION_EVENT_BUTTON_SECONDARY);
    SetButton(w, GLFW_MOUSE_BUTTON_MIDDLE, buttons & AMOTION_EVENT_BUTTON_TERTIARY);
    return 1;
  }
  // Touch: the first finger is the mouse's left button.
  switch (action) {
  case AMOTION_EVENT_ACTION_DOWN:
    MoveCursor(w, x, y); // (where it lands, before it's pressed there)
    SetButton(w, GLFW_MOUSE_BUTTON_LEFT, true);
    break;
  case AMOTION_EVENT_ACTION_MOVE:
    MoveCursor(w, x, y);
    break;
  case AMOTION_EVENT_ACTION_UP:
  case AMOTION_EVENT_ACTION_CANCEL:
    MoveCursor(w, x, y);
    SetButton(w, GLFW_MOUSE_BUTTON_LEFT, false);
    break;
  default: break;
  }
  return 1;
}

// ---- The activity ----

void OnCommand(android_app *app, int32_t cmd) {
  GLFWwindow *w = s.Window;
  switch (cmd) {
  case APP_CMD_INIT_WINDOW:
    if (w) {
      w->Native = app->window;
      if (s.HadWindow && CatEngine::VulkanContext::IsAlive())
        CatEngine::VulkanContext::Get().OnWindowSurfaceReplaced();
      s.HadWindow = true;
    }
    break;
  case APP_CMD_TERM_WINDOW:
    // (Its swapchain keeps its own reference to it: the renderer lets go when the new one comes.)
    if (w)
      w->Native = nullptr;
    break;
  case APP_CMD_GAINED_FOCUS:
  case APP_CMD_LOST_FOCUS:
    if (w) {
      w->Focused = cmd == APP_CMD_GAINED_FOCUS;
      if (w->FocusCallback)
        w->FocusCallback(w, w->Focused ? GLFW_TRUE : GLFW_FALSE);
    }
    break;
  case APP_CMD_DESTROY:
    if (w)
      w->CloseRequested = true;
    break;
  default: break;
  }
}

// What the activity sent (waiting for something first, if `wait`).
void Pump(bool wait) {
  android_app *app = App();
  for (;;) {
    int events = 0;
    android_poll_source *source = nullptr;
    const int id = ALooper_pollOnce(wait ? -1 : 0, nullptr, &events, (void **)&source);
    if (id == ALOOPER_POLL_TIMEOUT || id == ALOOPER_POLL_ERROR)
      return;
    if (source)
      source->process(app, source);
    if (app->destroyRequested)
      return;
    wait = false; // (then whatever else is waiting, without blocking)
  }
}

// The window's size, told to the callbacks when it changed (turned, resized).
void CheckSize(GLFWwindow *w) {
  if (!w->Native)
    return;
  const int width = ANativeWindow_getWidth(w->Native), height = ANativeWindow_getHeight(w->Native);
  if (width <= 0 || height <= 0 || (width == w->Width && height == w->Height))
    return;
  w->Width = width;
  w->Height = height;
  s.Monitor.Mode.width = width;
  s.Monitor.Mode.height = height;
  if (w->SizeCallback)
    w->SizeCallback(w, width, height);
}

} // namespace

namespace CatEngine::Android {

void InstallHandlers(android_app *app) {
  app->onAppCmd = OnCommand;
  app->onInputEvent = OnInput;
}

} // namespace CatEngine::Android

extern "C" {

// ---- Library ----

int glfwInit() {
  clock_gettime(CLOCK_MONOTONIC, &s.Start);
  s.Monitor.Mode = {1920, 1080, 8, 8, 8, 60};
  return App() ? GLFW_TRUE : GLFW_FALSE;
}
void glfwTerminate() {}
GLFWerrorfun glfwSetErrorCallback(GLFWerrorfun callback) { return std::exchange(s.ErrorCallback, callback); }
int glfwGetError(const char **description) {
  if (description)
    *description = nullptr;
  return GLFW_NO_ERROR;
}
int glfwGetPlatform() { return GLFW_PLATFORM_NULL; }
double glfwGetTime() {
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (double)(now.tv_sec - s.Start.tv_sec) + (double)(now.tv_nsec - s.Start.tv_nsec) * 1e-9;
}

void glfwInitHint(int, int) {} // (one platform here: Android's)

// ---- Window ----

void glfwDefaultWindowHints() { s.ClientApi = GLFW_OPENGL_API; }
void glfwWindowHint(int hint, int value) {
  if (hint == GLFW_CLIENT_API)
    s.ClientApi = value;
}

GLFWwindow *glfwCreateWindow(int, int, const char *title, GLFWmonitor *, GLFWwindow *) {
  if (s.ClientApi != GLFW_NO_API) {
    Error(GLFW_API_UNAVAILABLE, "Android runs the Vulkan renderer only");
    return nullptr;
  }
  if (s.Window) {
    Error(GLFW_PLATFORM_ERROR, "Android has one window");
    return nullptr;
  }
  android_app *app = App();
  // The activity's window: there once it's shown.
  while (!app->window && !app->destroyRequested)
    Pump(true);
  if (!app->window)
    return nullptr;
  s.Window = new GLFWwindow();
  s.Window->Title = title ? title : "";
  s.Window->Native = app->window;
  s.HadWindow = true;
  s.Window->Width = ANativeWindow_getWidth(app->window);
  s.Window->Height = ANativeWindow_getHeight(app->window);
  s.Monitor.Mode.width = s.Window->Width;
  s.Monitor.Mode.height = s.Window->Height;
  return s.Window;
}

void glfwDestroyWindow(GLFWwindow *window) {
  if (window == s.Window)
    s.Window = nullptr;
  delete window;
}

void glfwPollEvents() {
  android_app *app = App();
  Pump(false);
  GLFWwindow *w = s.Window;
  // In the background there's no window to draw in: wait for it (or for the end).
  while (w && !w->Native && !app->destroyRequested)
    Pump(true);
  if (!w)
    return;
  CheckSize(w);
  if ((app->destroyRequested || w->CloseRequested) && w->CloseCallback) {
    w->CloseRequested = false;
    w->CloseCallback(w);
  }
}
void glfwWaitEvents() { glfwPollEvents(); }

void glfwSetWindowUserPointer(GLFWwindow *window, void *pointer) { window->UserPointer = pointer; }
void *glfwGetWindowUserPointer(GLFWwindow *window) { return window->UserPointer; }
void glfwGetWindowSize(GLFWwindow *window, int *width, int *height) {
  if (width)
    *width = window->Width;
  if (height)
    *height = window->Height;
}
void glfwGetFramebufferSize(GLFWwindow *window, int *width, int *height) {
  int w = 0, h = 0; // (in the background: nothing to draw in)
  if (window->Native) {
    w = ANativeWindow_getWidth(window->Native);
    h = ANativeWindow_getHeight(window->Native);
  }
  if (width)
    *width = w;
  if (height)
    *height = h;
}
void glfwGetWindowPos(GLFWwindow *, int *x, int *y) {
  if (x)
    *x = 0;
  if (y)
    *y = 0;
}
void glfwSetWindowPos(GLFWwindow *, int, int) {}
void glfwSetWindowSize(GLFWwindow *, int, int) {}
void glfwSetWindowTitle(GLFWwindow *window, const char *title) { window->Title = title ? title : ""; }
void glfwShowWindow(GLFWwindow *) {}
void glfwFocusWindow(GLFWwindow *) {}
void glfwSetWindowOpacity(GLFWwindow *, float) {}
int glfwGetWindowAttrib(GLFWwindow *window, int attrib) {
  switch (attrib) {
  case GLFW_FOCUSED: return window->Focused ? GLFW_TRUE : GLFW_FALSE;
  case GLFW_HOVERED: return GLFW_TRUE;
  case GLFW_VISIBLE: return window->Native ? GLFW_TRUE : GLFW_FALSE;
  case GLFW_ICONIFIED: return window->Native ? GLFW_FALSE : GLFW_TRUE;
  case GLFW_CLIENT_API: return GLFW_NO_API;
  default: return GLFW_FALSE;
  }
}
void glfwSetWindowAttrib(GLFWwindow *, int, int) {}
GLFWmonitor *glfwGetWindowMonitor(GLFWwindow *) { return &s.Monitor; } // (always full screen)
void glfwSetWindowMonitor(GLFWwindow *, GLFWmonitor *, int, int, int, int, int) {}

GLFWwindowsizefun glfwSetWindowSizeCallback(GLFWwindow *w, GLFWwindowsizefun f) { return std::exchange(w->SizeCallback, f); }
GLFWwindowclosefun glfwSetWindowCloseCallback(GLFWwindow *w, GLFWwindowclosefun f) { return std::exchange(w->CloseCallback, f); }
GLFWwindowfocusfun glfwSetWindowFocusCallback(GLFWwindow *w, GLFWwindowfocusfun f) { return std::exchange(w->FocusCallback, f); }
GLFWwindowposfun glfwSetWindowPosCallback(GLFWwindow *w, GLFWwindowposfun f) { return std::exchange(w->PosCallback, f); }
GLFWkeyfun glfwSetKeyCallback(GLFWwindow *w, GLFWkeyfun f) { return std::exchange(w->KeyCallback, f); }
GLFWcharfun glfwSetCharCallback(GLFWwindow *w, GLFWcharfun f) { return std::exchange(w->CharCallback, f); }
GLFWmousebuttonfun glfwSetMouseButtonCallback(GLFWwindow *w, GLFWmousebuttonfun f) { return std::exchange(w->MouseButtonCallback, f); }
GLFWcursorposfun glfwSetCursorPosCallback(GLFWwindow *w, GLFWcursorposfun f) { return std::exchange(w->CursorPosCallback, f); }
GLFWcursorenterfun glfwSetCursorEnterCallback(GLFWwindow *w, GLFWcursorenterfun f) { return std::exchange(w->CursorEnterCallback, f); }
GLFWscrollfun glfwSetScrollCallback(GLFWwindow *w, GLFWscrollfun f) { return std::exchange(w->ScrollCallback, f); }
GLFWdropfun glfwSetDropCallback(GLFWwindow *w, GLFWdropfun f) { return std::exchange(w->DropCallback, f); }

// ---- Monitors: the screen ----

GLFWmonitor *glfwGetPrimaryMonitor() { return &s.Monitor; }
GLFWmonitor **glfwGetMonitors(int *count) {
  static GLFWmonitor *monitors[1] = {&s.Monitor};
  if (count)
    *count = 1;
  return monitors;
}
const GLFWvidmode *glfwGetVideoMode(GLFWmonitor *monitor) { return &monitor->Mode; }
void glfwGetMonitorPos(GLFWmonitor *, int *x, int *y) {
  if (x)
    *x = 0;
  if (y)
    *y = 0;
}
void glfwGetMonitorWorkarea(GLFWmonitor *monitor, int *x, int *y, int *width, int *height) {
  if (x)
    *x = 0;
  if (y)
    *y = 0;
  if (width)
    *width = monitor->Mode.width;
  if (height)
    *height = monitor->Mode.height;
}
GLFWmonitorfun glfwSetMonitorCallback(GLFWmonitorfun callback) { return std::exchange(s.MonitorCallback, callback); }

// ---- Input ----

int glfwGetKey(GLFWwindow *window, int key) {
  return key >= 0 && key <= GLFW_KEY_LAST && window->Keys[key] ? GLFW_PRESS : GLFW_RELEASE;
}
const char *glfwGetKeyName(int, int) { return nullptr; }
int glfwGetMouseButton(GLFWwindow *window, int button) {
  return button >= 0 && button <= GLFW_MOUSE_BUTTON_LAST && window->Buttons[button] ? GLFW_PRESS : GLFW_RELEASE;
}
void glfwGetCursorPos(GLFWwindow *window, double *x, double *y) {
  if (x)
    *x = window->CursorX;
  if (y)
    *y = window->CursorY;
}
void glfwSetCursorPos(GLFWwindow *window, double x, double y) {
  window->CursorX = x;
  window->CursorY = y;
}
int glfwGetInputMode(GLFWwindow *window, int mode) { return mode == GLFW_CURSOR ? window->CursorMode : GLFW_FALSE; }
void glfwSetInputMode(GLFWwindow *window, int mode, int value) {
  if (mode == GLFW_CURSOR)
    window->CursorMode = value;
}
int glfwRawMouseMotionSupported() { return GLFW_FALSE; }
GLFWcursor *glfwCreateStandardCursor(int shape) { return new GLFWcursor{shape}; }
void glfwDestroyCursor(GLFWcursor *cursor) { delete cursor; }
void glfwSetCursor(GLFWwindow *, GLFWcursor *) {}
int glfwGetGamepadState(int, GLFWgamepadstate *) { return GLFW_FALSE; }
const char *glfwGetClipboardString(GLFWwindow *) { return s.Clipboard.c_str(); }
void glfwSetClipboardString(GLFWwindow *, const char *text) { s.Clipboard = text ? text : ""; }

// ---- Contexts: none (Vulkan) ----

void glfwMakeContextCurrent(GLFWwindow *) {}
GLFWwindow *glfwGetCurrentContext() { return nullptr; }
void glfwSwapBuffers(GLFWwindow *) {}
void glfwSwapInterval(int) {}
GLFWglproc glfwGetProcAddress(const char *) { return nullptr; }

// ---- Vulkan ----

const char **glfwGetRequiredInstanceExtensions(uint32_t *count) {
  static const char *extensions[2] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
  *count = 2;
  return extensions;
}

VkResult glfwCreateWindowSurface(VkInstance instance, GLFWwindow *window, const VkAllocationCallbacks *allocator,
                                 VkSurfaceKHR *surface) {
  if (!window || !window->Native)
    return VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;
  VkAndroidSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
  info.window = window->Native;
  return vkCreateAndroidSurfaceKHR(instance, &info, allocator, surface);
}

} // extern "C"
