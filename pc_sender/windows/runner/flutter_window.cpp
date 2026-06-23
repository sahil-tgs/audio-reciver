// Drop-in replacement for windows/runner/flutter_window.cpp that registers
// the "audio_reciver/method" MethodChannel and forwards calls to AudioSender.

#include "flutter_window.h"

#include <flutter/method_channel.h>
#include <flutter/plugin_registrar_windows.h>
#include <flutter/standard_method_codec.h>

#include <memory>
#include <optional>
#include <string>

#include "audio_sender.h"
#include "flutter/generated_plugin_registrant.h"
#include "resource.h"

namespace {
constexpr const char* kChannelName = "audio_reciver/method";

// Private window message the tray icon posts back for mouse events.
constexpr UINT kTrayCallbackMessage = WM_APP + 1;
constexpr UINT kTrayIconId = 1;
// Tray context-menu command ids.
constexpr UINT kTrayMenuOpen = 1001;
constexpr UINT kTrayMenuQuit = 1002;
constexpr const wchar_t kTrayTip[] = L"Audio Sender";
}  // namespace

FlutterWindow::FlutterWindow(const flutter::DartProject& project)
    : project_(project) {}

FlutterWindow::~FlutterWindow() {}

bool FlutterWindow::OnCreate() {
  if (!Win32Window::OnCreate()) {
    return false;
  }

  RECT frame = GetClientArea();

  flutter_controller_ = std::make_unique<flutter::FlutterViewController>(
      frame.right - frame.left, frame.bottom - frame.top, project_);
  if (!flutter_controller_->engine() || !flutter_controller_->view()) {
    return false;
  }
  RegisterPlugins(flutter_controller_->engine());
  SetChildContent(flutter_controller_->view()->GetNativeWindow());

  // Wire the MethodChannel used by lib/main.dart.
  audio_sender_ = std::make_unique<AudioSender>();
  method_channel_ = std::make_unique<
      flutter::MethodChannel<flutter::EncodableValue>>(
      flutter_controller_->engine()->messenger(), kChannelName,
      &flutter::StandardMethodCodec::GetInstance());

  method_channel_->SetMethodCallHandler(
      [this](const flutter::MethodCall<flutter::EncodableValue>& call,
             std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>>
                 result) {
        const auto& method = call.method_name();
        if (method == "start") {
          std::string ip;
          int port = 5005;
          const auto* args =
              std::get_if<flutter::EncodableMap>(call.arguments());
          if (args) {
            const auto ip_it = args->find(flutter::EncodableValue("ip"));
            if (ip_it != args->end() &&
                std::holds_alternative<std::string>(ip_it->second)) {
              ip = std::get<std::string>(ip_it->second);
            }
            const auto port_it = args->find(flutter::EncodableValue("port"));
            if (port_it != args->end()) {
              if (std::holds_alternative<int32_t>(port_it->second)) {
                port = std::get<int32_t>(port_it->second);
              } else if (std::holds_alternative<int64_t>(port_it->second)) {
                port = static_cast<int>(std::get<int64_t>(port_it->second));
              }
            }
          }
          std::string err = audio_sender_->Start(ip, port);
          result->Success(flutter::EncodableValue(err));
        } else if (method == "stop") {
          audio_sender_->Stop();
          result->Success(flutter::EncodableValue(true));
        } else if (method == "isRunning") {
          result->Success(flutter::EncodableValue(audio_sender_->IsRunning()));
        } else if (method == "stats") {
          const auto s = audio_sender_->GetStats();
          flutter::EncodableMap out;
          out[flutter::EncodableValue("running")] =
              flutter::EncodableValue(s.running);
          out[flutter::EncodableValue("packetsSent")] =
              flutter::EncodableValue(static_cast<int64_t>(s.packets_sent));
          out[flutter::EncodableValue("bytesSent")] =
              flutter::EncodableValue(static_cast<int64_t>(s.bytes_sent));
          out[flutter::EncodableValue("captureErrors")] =
              flutter::EncodableValue(static_cast<int64_t>(s.capture_errors));
          out[flutter::EncodableValue("sendErrors")] =
              flutter::EncodableValue(static_cast<int64_t>(s.send_errors));
          out[flutter::EncodableValue("sampleRate")] =
              flutter::EncodableValue(s.sample_rate);
          out[flutter::EncodableValue("channels")] =
              flutter::EncodableValue(s.channels);
          out[flutter::EncodableValue("lastError")] =
              flutter::EncodableValue(audio_sender_->LastError());
          result->Success(flutter::EncodableValue(out));
        } else {
          result->NotImplemented();
        }
      });

  flutter_controller_->engine()->SetNextFrameCallback([&]() { this->Show(); });
  flutter_controller_->ForceRedraw();

  SetupTrayIcon();
  return true;
}

void FlutterWindow::OnDestroy() {
  RemoveTrayIcon();
  if (audio_sender_) audio_sender_->Stop();
  method_channel_.reset();
  audio_sender_.reset();
  if (flutter_controller_) flutter_controller_ = nullptr;
  Win32Window::OnDestroy();
}

LRESULT FlutterWindow::MessageHandler(HWND hwnd, UINT const message,
                                      WPARAM const wparam,
                                      LPARAM const lparam) noexcept {
  if (flutter_controller_) {
    std::optional<LRESULT> result =
        flutter_controller_->HandleTopLevelWindowProc(hwnd, message, wparam,
                                                      lparam);
    if (result) return *result;
  }

  switch (message) {
    case WM_FONTCHANGE:
      flutter_controller_->engine()->ReloadSystemFonts();
      break;

    // Clicking the window's X (or Alt+F4) hides to the tray and keeps
    // streaming, unless the user chose "Quit" from the tray menu.
    case WM_CLOSE:
      if (!quitting_) {
        MinimizeToTray();
        return 0;
      }
      break;

    case kTrayCallbackMessage:
      OnTrayCallback(lparam);
      return 0;
  }

  return Win32Window::MessageHandler(hwnd, message, wparam, lparam);
}

void FlutterWindow::SetupTrayIcon() {
  tray_icon_ = {};
  tray_icon_.cbSize = sizeof(tray_icon_);
  tray_icon_.hWnd = GetHandle();
  tray_icon_.uID = kTrayIconId;
  tray_icon_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  tray_icon_.uCallbackMessage = kTrayCallbackMessage;
  tray_icon_.hIcon =
      LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_APP_ICON));
  lstrcpynW(tray_icon_.szTip, kTrayTip, ARRAYSIZE(tray_icon_.szTip));
  tray_icon_added_ = Shell_NotifyIcon(NIM_ADD, &tray_icon_) != FALSE;
}

void FlutterWindow::RemoveTrayIcon() {
  if (tray_icon_added_) {
    Shell_NotifyIcon(NIM_DELETE, &tray_icon_);
    tray_icon_added_ = false;
  }
}

void FlutterWindow::MinimizeToTray() {
  ShowWindow(GetHandle(), SW_HIDE);

  // First time only: a balloon so the user knows the app didn't quit.
  if (tray_icon_added_ && !tray_hint_shown_) {
    tray_hint_shown_ = true;
    NOTIFYICONDATA balloon = tray_icon_;
    balloon.uFlags = NIF_INFO;
    balloon.dwInfoFlags = NIIF_INFO;
    lstrcpynW(balloon.szInfoTitle, L"Audio Sender",
              ARRAYSIZE(balloon.szInfoTitle));
    lstrcpynW(balloon.szInfo,
              L"Still running and streaming in the background. "
              L"Right-click the tray icon to quit.",
              ARRAYSIZE(balloon.szInfo));
    Shell_NotifyIcon(NIM_MODIFY, &balloon);
  }
}

void FlutterWindow::RestoreFromTray() {
  HWND hwnd = GetHandle();
  ShowWindow(hwnd, SW_SHOW);
  ShowWindow(hwnd, SW_RESTORE);
  SetForegroundWindow(hwnd);
}

void FlutterWindow::ShowTrayMenu() {
  HWND hwnd = GetHandle();
  POINT pt;
  GetCursorPos(&pt);

  HMENU menu = CreatePopupMenu();
  if (!menu) return;
  AppendMenu(menu, MF_STRING, kTrayMenuOpen, L"Open Audio Sender");
  AppendMenu(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenu(menu, MF_STRING, kTrayMenuQuit, L"Quit Audio Sender");

  // Foreground the window first so the menu dismisses on outside clicks.
  SetForegroundWindow(hwnd);
  UINT cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD,
                            pt.x, pt.y, 0, hwnd, nullptr);
  // Standard shell workaround so the menu dismisses on an outside click.
  PostMessage(hwnd, WM_NULL, 0, 0);
  DestroyMenu(menu);

  if (cmd == kTrayMenuOpen) {
    RestoreFromTray();
  } else if (cmd == kTrayMenuQuit) {
    quitting_ = true;
    DestroyWindow(hwnd);
  }
}

void FlutterWindow::OnTrayCallback(LPARAM lparam) {
  switch (LOWORD(lparam)) {
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
      RestoreFromTray();
      break;
    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
      ShowTrayMenu();
      break;
  }
}
