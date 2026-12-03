#include "cepch.h" // IWYU pragma: keep

#include "Window.h"

#include "CatEngine/Renderer/RenderAPI.h"

// Event
#include "CatEngine/Event/ApplicationEvent.h"
#include "CatEngine/Event/KeyEvent.h"
#include "CatEngine/Event/MouseEvent.h"

namespace CatEngine {
// Setting GLFW Functions and Variables
static bool s_GLFWInitialized = false;

static void GLFWErrorCallback(int error, const char *description) {
  CE_PROFILE_FUNCTION();
  CE_API_ERROR("GLFW Error ({0}) : {1}", error, description);
}

void Window::Init(const WindowProps &props) {
  CE_PROFILE_FUNCTION();
  // Setting Data props to equal inputted props
  m_Data.Title = props.Title;
  m_Data.Width = props.Width;
  m_Data.Height = props.Height;

  CE_API_INFO("Creating Window {0}({1}, {2})", props.Title, props.Width,
              props.Height);

  // Initializing GLFW
  if (!s_GLFWInitialized) {
    // No renderer (headless): GLFW's null platform, a window that's never shown and needs no
    // display (input reads as nothing pressed; time works as anywhere).
    if (RenderAPI::Get() == RenderAPI::API::None)
      glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    int success = glfwInit();
    glfwSetErrorCallback(GLFWErrorCallback);
    CE_API_ASSERT(success, "Could not load GLFW!");
  }

  // Vulkan draws through its own swapchain: no OpenGL context on the window.
  glfwDefaultWindowHints();
  if (RenderAPI::Get() != RenderAPI::API::OpenGL)
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  GLFWmonitor *monitor = nullptr;
  int width = (int)props.Width, height = (int)props.Height;
  if (props.Fullscreen) {
    if ((monitor = glfwGetPrimaryMonitor()))
      if (const GLFWvidmode *mode = glfwGetVideoMode(monitor)) {
        width = mode->width;
        height = mode->height;
        glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
      }
    m_Data.Width = (unsigned)width;
    m_Data.Height = (unsigned)height;
  }
  m_Window = glfwCreateWindow(width, height, m_Data.Title.c_str(), monitor, nullptr);

  // We will simply create our graphics context without a window handle assigned
  // to it
  m_Context = GraphicsContext::Create();
  // Then we will run MakeContextCurrent(window) separately to future proof this
  // if we ever need multpile contexts
  m_Context->MakeContextCurrent(m_Window);
  m_Context->Init();

  glfwSetWindowUserPointer(m_Window, &m_Data);

  // Setting GLFW
  // Callbacks-------------------------------------------------------------------

  // Close Callback
  glfwSetWindowCloseCallback(m_Window, [](GLFWwindow *window) {
    WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
    WindowCloseEvent event;
    data.EventCallback(event);
  });

  // Files and folders dropped on the window from a file manager.
  glfwSetDropCallback(m_Window, [](GLFWwindow *window, int count, const char **paths) {
    WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
    std::vector<std::filesystem::path> dropped;
    for (int i = 0; i < count; ++i)
      dropped.emplace_back(paths[i]);
    WindowDropEvent event(std::move(dropped));
    data.EventCallback(event);
  });

  // Resize Callback
  glfwSetWindowSizeCallback(
      m_Window, [](GLFWwindow *window, int width, int height) {
        WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
        data.Width = width;
        data.Height = height;

        WindowResizeEvent event(width, height);

        data.EventCallback(event);
      });

  // Focus Callback
  glfwSetWindowFocusCallback(m_Window, [](GLFWwindow *window, int focused) {
    WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
    if (focused) {
      WindowFocusEvent event;
      data.EventCallback(event);
    } else {
      WindowLostFocusEvent event;
      data.EventCallback(event);
    }
  });

  // Key Callback
  glfwSetKeyCallback(m_Window, [](GLFWwindow *window, int key, int scancode,
                                  int action, int mods) {
    WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
    // TODO : Convert to CEKeys to generalize for crossplatform
    switch (action) {
    case GLFW_PRESS: {
      KeyPressedEvent event((KeyCode)key, 0);
      data.EventCallback(event);
      break;
    }
    case GLFW_RELEASE: {
      KeyReleasedEvent event((KeyCode)key);
      data.EventCallback(event);
      break;
    }
    case GLFW_REPEAT: {
      KeyPressedEvent event((KeyCode)key, true);
      data.EventCallback(event);
      break;
    }
    }
  });

  // Key Typed Callback
  glfwSetCharCallback(m_Window, [](GLFWwindow *window, unsigned int codepoint) {
    WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
    KeyTypedEvent event((KeyCode)codepoint);
    data.EventCallback(event);
  });

  // Mouse Callback
  glfwSetMouseButtonCallback(
      m_Window, [](GLFWwindow *window, int button, int action, int mods) {
        WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
        // TODO : Convert to CEKeys to generalize for crossplatform
        switch (action) {
        case GLFW_PRESS: {
          MouseButtonPressedEvent event((MouseCode)button);
          data.EventCallback(event);
          break;
        }
        case GLFW_RELEASE: {
          MouseButtonReleasedEvent event((MouseCode)button);
          data.EventCallback(event);
          break;
        }
        case GLFW_REPEAT: {
          MouseButtonPressedEvent event((MouseCode)button);
          data.EventCallback(event);
          break;
        }
        }
      });

  // Mouse Scroll Callback
  glfwSetScrollCallback(
      m_Window, [](GLFWwindow *window, double xoffset, double yoffset) {
        WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
        MouseScrolledEvent event((float)xoffset, (float)yoffset);
        data.EventCallback(event);
      });

  // Mouse Position Callback
  glfwSetCursorPosCallback(
      m_Window, [](GLFWwindow *window, double xpos, double ypos) {
        WindowData &data = *(WindowData *)glfwGetWindowUserPointer(window);
        MouseMovedEvent event((const float)(unsigned int)xpos,
                              (const float)(unsigned int)ypos);
        data.EventCallback(event);
      });
}

Window::~Window() {
  CE_PROFILE_FUNCTION();
  m_Context.reset(); // (a Vulkan surface goes before its window)
  glfwDestroyWindow(m_Window);
}

void Window::OnUpdate() {
  CE_PROFILE_FUNCTION();
  glfwPollEvents();
  m_Context->SwapBuffers();
}

void Window::SetVSync(bool enabled) {
  CE_PROFILE_FUNCTION();
  if (RenderAPI::Get() == RenderAPI::API::OpenGL)
    glfwSwapInterval(enabled ? 1 : 0);
  m_Context->SetVSync(enabled);
  m_Data.VSync = enabled;
}

bool Window::IsFocused() const { return m_Window && glfwGetWindowAttrib(m_Window, GLFW_FOCUSED) == GLFW_TRUE; }

void Window::SetTitle(const std::string &title) {
  if (!m_Window || title == m_Data.Title)
    return;
  m_Data.Title = title;
  glfwSetWindowTitle(m_Window, title.c_str());
}

bool Window::IsFullscreen() const { return m_Window && glfwGetWindowMonitor(m_Window) != nullptr; }

void Window::SetFullscreen(bool fullscreen) {
  if (!m_Window || fullscreen == IsFullscreen())
    return;
  if (fullscreen) {
    GLFWmonitor *monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
    if (!mode)
      return;
    glfwGetWindowPos(m_Window, &m_WindowedRect[0], &m_WindowedRect[1]);
    glfwGetWindowSize(m_Window, &m_WindowedRect[2], &m_WindowedRect[3]);
    glfwSetWindowMonitor(m_Window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
  } else {
    glfwSetWindowMonitor(m_Window, nullptr, m_WindowedRect[0], m_WindowedRect[1], m_WindowedRect[2], m_WindowedRect[3], 0);
  }
}

} // namespace CatEngine
