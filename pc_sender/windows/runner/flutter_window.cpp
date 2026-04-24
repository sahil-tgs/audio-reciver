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

namespace {
constexpr const char* kChannelName = "audio_reciver/method";
}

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
  return true;
}

void FlutterWindow::OnDestroy() {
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
  }

  return Win32Window::MessageHandler(hwnd, message, wparam, lparam);
}
