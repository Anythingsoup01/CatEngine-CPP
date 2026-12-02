#pragma once

// Android: the app is NativeActivity running libCatRuntime.so (see AndroidApp.cpp). Only built
// for Android.

struct android_app;

namespace CatEngine::Android {

// The activity (android_native_app_glue's), for as long as the app runs.
android_app *GetApp();
// Where the game's files were unpacked to (the app's own storage): the working directory.
const std::filesystem::path &GetFilesDirectory();

// (AndroidGLFW.cpp: the window's and input's handlers.)
void InstallHandlers(android_app *app);

} // namespace CatEngine::Android
