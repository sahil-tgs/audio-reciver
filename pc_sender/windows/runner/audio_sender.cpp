// WASAPI loopback capture + UDP sender.
//
// Wire format (v1):
//   bytes [0..3]  magic "ARCV"
//   bytes [4..7]  sequence number, uint32 little-endian
//   byte  [8]     version = 1
//   byte  [9]     channels (2)
//   bytes [10..11]  sample_rate_hz / 1000, uint16 little-endian (e.g. 48)
//   bytes [12..]  payload = 256 stereo frames of 16-bit LE PCM = 1024 bytes
// Total packet size: 1036 bytes, ~5.33 ms of audio at 48 kHz.

#include "audio_sender.h"

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>   // must precede <windows.h>
#include <ws2tcpip.h>
#include <windows.h>

// initguid.h must precede the audio/KS headers in the single TU that defines
// the KSDATAFORMAT_SUBTYPE_* GUIDs. Do not include <initguid.h> from other
// translation units in this project.
#include <initguid.h>
#include <audioclient.h>
#include <avrt.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <vector>

#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "mmdevapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "ws2_32.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kTargetSampleRate = 48000;
constexpr int kTargetChannels = 2;
constexpr int kFramesPerPacket = 256;  // ~5.33 ms at 48 kHz
constexpr size_t kPayloadSize =
    static_cast<size_t>(kFramesPerPacket) * kTargetChannels * sizeof(int16_t);
constexpr size_t kHeaderSize = 12;
constexpr size_t kPacketSize = kHeaderSize + kPayloadSize;
constexpr size_t kSamplesPerPacket = kFramesPerPacket * kTargetChannels;

struct WinsockBoot {
  WinsockBoot() {
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
  }
  ~WinsockBoot() { WSACleanup(); }
};

// Initialise Winsock once for the life of the process.
WinsockBoot& EnsureWinsock() {
  static WinsockBoot boot;
  return boot;
}

std::string HrToStr(HRESULT hr) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "HRESULT 0x%08lX", static_cast<unsigned long>(hr));
  return buf;
}

inline int16_t ClampFloatToPcm16(float f) {
  if (f >= 1.0f) return 32767;
  if (f <= -1.0f) return -32768;
  return static_cast<int16_t>(f * 32767.0f);
}

}  // namespace

AudioSender::AudioSender() { EnsureWinsock(); }

AudioSender::~AudioSender() { Stop(); }

AudioSender::Stats AudioSender::GetStats() const {
  return Stats{running_.load(),      packets_sent_.load(),
               bytes_sent_.load(),   capture_errors_.load(),
               send_errors_.load(),  sample_rate_.load(),
               channels_.load()};
}

std::string AudioSender::LastError() const {
  std::lock_guard<std::mutex> lock(err_mu_);
  return last_error_;
}

void AudioSender::SetError(const std::string& msg) {
  std::lock_guard<std::mutex> lock(err_mu_);
  last_error_ = msg;
}

std::string AudioSender::Start(const std::string& target_ip, int target_port) {
  if (running_.exchange(true)) return "already running";

  packets_sent_ = 0;
  bytes_sent_ = 0;
  capture_errors_ = 0;
  send_errors_ = 0;
  sample_rate_ = 0;
  channels_ = 0;
  SetError("");

  if (target_port < 1 || target_port > 65535) {
    running_ = false;
    return "invalid port";
  }

  sockaddr_in probe{};
  probe.sin_family = AF_INET;
  if (inet_pton(AF_INET, target_ip.c_str(), &probe.sin_addr) != 1) {
    running_ = false;
    return "invalid target IP";
  }

  thread_ = std::thread(
      [this, target_ip, target_port]() { RunLoop(target_ip, target_port); });
  return "";
}

void AudioSender::Stop() {
  running_ = false;
  if (thread_.joinable()) thread_.join();
}

void AudioSender::RunLoop(std::string target_ip, int target_port) {
  HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const bool co_owned = (hr == S_OK || hr == S_FALSE);

  auto fail = [&](const std::string& msg) {
    SetError(msg);
    running_ = false;
    if (co_owned) CoUninitialize();
  };

  // Bump thread priority for audio capture.
  DWORD mmcss_index = 0;
  HANDLE mmcss_handle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcss_index);

  // UDP socket
  SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock == INVALID_SOCKET) {
    if (mmcss_handle) AvRevertMmThreadCharacteristics(mmcss_handle);
    return fail("socket() failed");
  }
  int sndbuf = 512 * 1024;
  setsockopt(sock, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sndbuf),
             sizeof(sndbuf));

  sockaddr_in dest{};
  dest.sin_family = AF_INET;
  dest.sin_port = htons(static_cast<u_short>(target_port));
  inet_pton(AF_INET, target_ip.c_str(), &dest.sin_addr);

  auto close_all = [&]() {
    closesocket(sock);
    if (mmcss_handle) AvRevertMmThreadCharacteristics(mmcss_handle);
  };

  // WASAPI loopback on default render endpoint.
  ComPtr<IMMDeviceEnumerator> enumerator;
  hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                        IID_PPV_ARGS(&enumerator));
  if (FAILED(hr)) {
    close_all();
    return fail("CoCreateInstance(MMDeviceEnumerator) " + HrToStr(hr));
  }

  ComPtr<IMMDevice> device;
  hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
  if (FAILED(hr)) {
    close_all();
    return fail("GetDefaultAudioEndpoint " + HrToStr(hr));
  }

  ComPtr<IAudioClient> client;
  hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                        reinterpret_cast<void**>(client.GetAddressOf()));
  if (FAILED(hr)) {
    close_all();
    return fail("IMMDevice::Activate " + HrToStr(hr));
  }

  WAVEFORMATEX* mix_fmt = nullptr;
  hr = client->GetMixFormat(&mix_fmt);
  if (FAILED(hr) || mix_fmt == nullptr) {
    close_all();
    return fail("GetMixFormat " + HrToStr(hr));
  }

  const int input_sample_rate = static_cast<int>(mix_fmt->nSamplesPerSec);
  const int input_channels = static_cast<int>(mix_fmt->nChannels);
  const int bits_per_sample = static_cast<int>(mix_fmt->wBitsPerSample);

  bool is_float = false;
  if (mix_fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
    auto* ext = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix_fmt);
    if (ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) is_float = true;
  } else if (mix_fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
    is_float = true;
  }

  sample_rate_ = input_sample_rate;
  channels_ = input_channels;

  // v1: require 48 kHz (most common on modern Windows).
  if (input_sample_rate != kTargetSampleRate) {
    CoTaskMemFree(mix_fmt);
    close_all();
    return fail("Windows output must be 48000 Hz (currently " +
                std::to_string(input_sample_rate) +
                " Hz). Adjust in Sound settings → Device properties → "
                "Advanced → Default Format.");
  }
  if (!(is_float && bits_per_sample == 32) &&
      !(!is_float && bits_per_sample == 16)) {
    CoTaskMemFree(mix_fmt);
    close_all();
    return fail("Unsupported capture format: " + std::to_string(bits_per_sample) +
                "-bit " + (is_float ? "float" : "int"));
  }

  // 200 ms buffer — plenty of room so we never underrun the ring.
  const REFERENCE_TIME kBufferDuration = 2 * 1000 * 1000;
  hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                          kBufferDuration, 0, mix_fmt, nullptr);
  CoTaskMemFree(mix_fmt);
  if (FAILED(hr)) {
    close_all();
    return fail("IAudioClient::Initialize " + HrToStr(hr));
  }

  ComPtr<IAudioCaptureClient> capture;
  hr = client->GetService(IID_PPV_ARGS(&capture));
  if (FAILED(hr)) {
    close_all();
    return fail("GetService(IAudioCaptureClient) " + HrToStr(hr));
  }

  hr = client->Start();
  if (FAILED(hr)) {
    close_all();
    return fail("IAudioClient::Start " + HrToStr(hr));
  }

  std::vector<int16_t> pcm;
  pcm.reserve(kSamplesPerPacket * 4);

  uint8_t packet[kPacketSize];
  packet[0] = 'A';
  packet[1] = 'R';
  packet[2] = 'C';
  packet[3] = 'V';
  packet[8] = 1;                                             // version
  packet[9] = static_cast<uint8_t>(kTargetChannels);         // channels
  const uint16_t sr_k = static_cast<uint16_t>(kTargetSampleRate / 1000);
  packet[10] = static_cast<uint8_t>(sr_k & 0xFF);
  packet[11] = static_cast<uint8_t>((sr_k >> 8) & 0xFF);

  uint32_t seq = 0;

  while (running_.load()) {
    UINT32 next_frames = 0;
    hr = capture->GetNextPacketSize(&next_frames);
    if (FAILED(hr)) {
      ++capture_errors_;
      Sleep(2);
      continue;
    }
    if (next_frames == 0) {
      Sleep(2);
      continue;
    }

    BYTE* data = nullptr;
    UINT32 frames = 0;
    DWORD flags = 0;
    hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
    if (FAILED(hr)) {
      ++capture_errors_;
      Sleep(2);
      continue;
    }

    const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;

    for (UINT32 i = 0; i < frames; ++i) {
      int16_t l = 0, r = 0;
      if (!silent) {
        if (is_float) {
          const float* src = reinterpret_cast<const float*>(data) +
                             static_cast<size_t>(i) * input_channels;
          const float fl = src[0];
          const float fr = (input_channels >= 2) ? src[1] : src[0];
          l = ClampFloatToPcm16(fl);
          r = ClampFloatToPcm16(fr);
        } else {
          const int16_t* src = reinterpret_cast<const int16_t*>(data) +
                               static_cast<size_t>(i) * input_channels;
          l = src[0];
          r = (input_channels >= 2) ? src[1] : src[0];
        }
      }
      pcm.push_back(l);
      pcm.push_back(r);
    }

    capture->ReleaseBuffer(frames);

    while (pcm.size() >= kSamplesPerPacket) {
      packet[4] = static_cast<uint8_t>(seq & 0xFF);
      packet[5] = static_cast<uint8_t>((seq >> 8) & 0xFF);
      packet[6] = static_cast<uint8_t>((seq >> 16) & 0xFF);
      packet[7] = static_cast<uint8_t>((seq >> 24) & 0xFF);
      ++seq;

      std::memcpy(packet + kHeaderSize, pcm.data(), kPayloadSize);

      const int sent = sendto(sock,
                              reinterpret_cast<const char*>(packet),
                              static_cast<int>(kPacketSize), 0,
                              reinterpret_cast<const sockaddr*>(&dest),
                              sizeof(dest));
      if (sent == SOCKET_ERROR) {
        ++send_errors_;
      } else {
        ++packets_sent_;
        bytes_sent_ += static_cast<uint64_t>(kPacketSize);
      }

      const size_t remain = pcm.size() - kSamplesPerPacket;
      if (remain > 0) {
        std::memmove(pcm.data(), pcm.data() + kSamplesPerPacket,
                     remain * sizeof(int16_t));
      }
      pcm.resize(remain);
    }
  }

  client->Stop();
  close_all();
  if (co_owned) CoUninitialize();
}
