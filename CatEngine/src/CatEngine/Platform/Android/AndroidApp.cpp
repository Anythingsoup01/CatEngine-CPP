// ---------------------------------------------------------------------------------------------
// Android: the app is NativeActivity running libCatRuntime.so. android_native_app_glue starts
// android_main on a thread of its own, and this runs the player (CatEngine::Main) there:
//
//   1. stdout and stderr go to logcat (the engine's log: `adb logcat -s CatEngine`).
//   2. The game's files, the APK's assets, are unpacked into the app's own storage the first time
//      it starts after an install or update. The engine reads files from disk, and an APK's assets
//      aren't files. CatBuild-Android lists them in assets/CatFiles.txt, its first line saying
//      which build they're from.
//   3. That folder is the working directory, so the player finds CatGame.yaml there, and the
//      engine its Resources/. The physics engines' manifests are in Physics/ there.
//   4. When the player is done, the activity finishes and the process ends (the next start is a
//      fresh one: the engine keeps state in statics).
// ---------------------------------------------------------------------------------------------

#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/Platform/Android/AndroidApp.h"

#include <android/asset_manager.h>
#include <android/log.h>
#include <android_native_app_glue.h>

#include <pthread.h>
#include <unistd.h>

namespace CatEngine {
int Main(int argc, char **argv); // (Core/Entrypoint.h, in the player)
}

namespace CatEngine::Android {

namespace {

android_app *s_App = nullptr;
std::filesystem::path s_Files;

// ---- The log ----

int s_LogPipe[2] = {-1, -1};

void *LogThread(void *) {
  char buffer[1024];
  std::string line;
  for (ssize_t n; (n = read(s_LogPipe[0], buffer, sizeof(buffer))) > 0;) {
    for (ssize_t i = 0; i < n; ++i) {
      if (buffer[i] == '\n') {
        __android_log_write(ANDROID_LOG_INFO, "CatEngine", line.c_str());
        line.clear();
      } else {
        line += buffer[i];
      }
    }
  }
  return nullptr;
}

void LogToLogcat() {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  setvbuf(stderr, nullptr, _IONBF, 0);
  if (pipe(s_LogPipe) != 0)
    return;
  dup2(s_LogPipe[1], STDOUT_FILENO);
  dup2(s_LogPipe[1], STDERR_FILENO);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, LogThread, nullptr) == 0)
    pthread_detach(thread);
}

// ---- The game's files ----

std::string ReadAsset(AAssetManager *assets, const char *name) {
  AAsset *asset = AAssetManager_open(assets, name, AASSET_MODE_BUFFER);
  if (!asset)
    return {};
  std::string data((const char *)AAsset_getBuffer(asset), (size_t)AAsset_getLength(asset));
  AAsset_close(asset);
  return data;
}

bool CopyAsset(AAssetManager *assets, const std::string &name, const std::filesystem::path &to) {
  AAsset *asset = AAssetManager_open(assets, name.c_str(), AASSET_MODE_STREAMING);
  if (!asset)
    return false;
  std::error_code ec;
  std::filesystem::create_directories(to.parent_path(), ec);
  std::ofstream out(to, std::ios::binary | std::ios::trunc);
  char buffer[64 * 1024];
  for (int n; (n = AAsset_read(asset, buffer, sizeof(buffer))) > 0;)
    out.write(buffer, n);
  AAsset_close(asset);
  return (bool)out;
}

// Unpacks the APK's assets, when these aren't the ones already unpacked.
bool UnpackGame(android_app *app) {
  AAssetManager *assets = app->activity->assetManager;
  const std::string list = ReadAsset(assets, "CatFiles.txt");
  if (list.empty()) {
    __android_log_write(ANDROID_LOG_ERROR, "CatEngine", "The APK has no CatFiles.txt: it wasn't built by CatBuild-Android");
    return false;
  }
  const std::filesystem::path stamp = s_Files / "CatFiles.txt";
  {
    std::ifstream in(stamp, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    if (in && ss.str() == list)
      return true; // (unpacked already)
  }
  __android_log_write(ANDROID_LOG_INFO, "CatEngine", "Unpacking the game");
  std::error_code ec;
  for (const char *dir : {"Game", "Resources", "Physics"})
    std::filesystem::remove_all(s_Files / dir, ec);
  std::filesystem::remove(stamp, ec);
  std::stringstream lines(list);
  size_t files = 0;
  for (std::string line; std::getline(lines, line);) {
    if (line.empty() || line[0] == '#')
      continue;
    if (!CopyAsset(assets, line, s_Files / line)) {
      __android_log_print(ANDROID_LOG_ERROR, "CatEngine", "Couldn't unpack %s", line.c_str());
      return false;
    }
    ++files;
  }
  std::ofstream(stamp, std::ios::binary) << list; // (last: a half-done unpack is done again)
  __android_log_print(ANDROID_LOG_INFO, "CatEngine", "Unpacked %zu files", files);
  return true;
}

} // namespace

android_app *GetApp() { return s_App; }
const std::filesystem::path &GetFilesDirectory() { return s_Files; }

} // namespace CatEngine::Android

extern "C" void android_main(android_app *app) {
  using namespace CatEngine::Android;
  s_App = app;
  InstallHandlers(app);
  LogToLogcat();

  s_Files = app->activity->internalDataPath;
  std::error_code ec;
  std::filesystem::create_directories(s_Files, ec);
  if (UnpackGame(app)) {
    std::filesystem::current_path(s_Files, ec);
    setenv("CE_PHYSICS_PATH", (s_Files / "Physics").c_str(), 1);
    char name[] = "CatRuntime";
    char *argv[] = {name, nullptr};
    CatEngine::Main(1, argv);
  }

  // Done: the activity goes, then the process (see the top).
  ANativeActivity_finish(app->activity);
  while (!app->destroyRequested) {
    int events = 0;
    android_poll_source *source = nullptr;
    if (ALooper_pollOnce(-1, nullptr, &events, (void **)&source) >= 0 && source)
      source->process(app, source);
  }
  fflush(stdout);
  _exit(0);
}

// ---------------------------------------------------------------------------------------------
// Vulkan 1.3's commands: the NDK links Vulkan 1.1 (Android 10's), so the renderer's 1.3 calls are
// looked up on the device instead (it has them: the renderer runs only on a Vulkan 1.3 GPU).
// ---------------------------------------------------------------------------------------------

#include "CatEngine/Platform/Vulkan/VulkanContext.h"

namespace {

template <typename Fn> Fn DeviceCommand(VkDevice device, const char *name, const char *khr) {
  if (!device && CatEngine::VulkanContext::IsAlive())
    device = CatEngine::VulkanContext::Get().GetDevice();
  auto fn = (Fn)vkGetDeviceProcAddr(device, name);
  if (!fn)
    fn = (Fn)vkGetDeviceProcAddr(device, khr);
  if (!fn)
    __android_log_print(ANDROID_LOG_FATAL, "CatEngine", "This GPU's Vulkan has no %s", name);
  return fn;
}

} // namespace

extern "C" {

void vkCmdBeginRendering(VkCommandBuffer cmd, const VkRenderingInfo *info) {
  static auto fn = DeviceCommand<PFN_vkCmdBeginRendering>(VK_NULL_HANDLE, "vkCmdBeginRendering", "vkCmdBeginRenderingKHR");
  fn(cmd, info);
}
void vkCmdEndRendering(VkCommandBuffer cmd) {
  static auto fn = DeviceCommand<PFN_vkCmdEndRendering>(VK_NULL_HANDLE, "vkCmdEndRendering", "vkCmdEndRenderingKHR");
  fn(cmd);
}
void vkCmdPipelineBarrier2(VkCommandBuffer cmd, const VkDependencyInfo *info) {
  static auto fn = DeviceCommand<PFN_vkCmdPipelineBarrier2>(VK_NULL_HANDLE, "vkCmdPipelineBarrier2", "vkCmdPipelineBarrier2KHR");
  fn(cmd, info);
}
void vkGetDeviceBufferMemoryRequirements(VkDevice device, const VkDeviceBufferMemoryRequirements *info,
                                         VkMemoryRequirements2 *requirements) {
  static auto fn = DeviceCommand<PFN_vkGetDeviceBufferMemoryRequirements>(device, "vkGetDeviceBufferMemoryRequirements",
                                                                          "vkGetDeviceBufferMemoryRequirementsKHR");
  fn(device, info, requirements);
}
void vkGetDeviceImageMemoryRequirements(VkDevice device, const VkDeviceImageMemoryRequirements *info,
                                        VkMemoryRequirements2 *requirements) {
  static auto fn = DeviceCommand<PFN_vkGetDeviceImageMemoryRequirements>(device, "vkGetDeviceImageMemoryRequirements",
                                                                         "vkGetDeviceImageMemoryRequirementsKHR");
  fn(device, info, requirements);
}

} // extern "C"
