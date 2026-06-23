// Drop-in replacement for windows/runner/flutter_window.h that adds
// the AudioSender + MethodChannel members.

#ifndef RUNNER_FLUTTER_WINDOW_H_
#define RUNNER_FLUTTER_WINDOW_H_

#include <flutter/dart_project.h>
#include <flutter/flutter_view_controller.h>
#include <flutter/method_channel.h>
#include <windows.h>
#include <shellapi.h>

#include <memory>

#include "audio_sender.h"
#include "win32_window.h"

class FlutterWindow : public Win32Window {
 public:
  explicit FlutterWindow(const flutter::DartProject& project);
  virtual ~FlutterWindow();

 protected:
  bool OnCreate() override;
  void OnDestroy() override;
  LRESULT MessageHandler(HWND window, UINT const message, WPARAM const wparam,
                         LPARAM const lparam) noexcept override;

 private:
  // System-tray support so closing the window keeps the app (and the
  // WASAPI capture thread) running in the background, like Discord/WhatsApp.
  void SetupTrayIcon();
  void RemoveTrayIcon();
  void MinimizeToTray();
  void RestoreFromTray();
  void ShowTrayMenu();
  void OnTrayCallback(LPARAM lparam);

  flutter::DartProject project_;
  std::unique_ptr<flutter::FlutterViewController> flutter_controller_;
  std::unique_ptr<AudioSender> audio_sender_;
  std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>>
      method_channel_;

  NOTIFYICONDATA tray_icon_{};
  bool tray_icon_added_ = false;
  bool tray_hint_shown_ = false;
  // Set true only when the user really wants to exit (tray menu "Quit"),
  // so WM_CLOSE knows to destroy the window instead of hiding it.
  bool quitting_ = false;
};

#endif  // RUNNER_FLUTTER_WINDOW_H_
