// WASAPI loopback capture + UDP sender for the audio-reciver project.
// Drop this file into windows/runner/ when building the PC sender.

#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

class AudioSender {
 public:
  struct Stats {
    bool running;
    uint64_t packets_sent;
    uint64_t bytes_sent;
    uint64_t capture_errors;
    uint64_t send_errors;
    int sample_rate;
    int channels;
  };

  AudioSender();
  ~AudioSender();

  AudioSender(const AudioSender&) = delete;
  AudioSender& operator=(const AudioSender&) = delete;

  // Starts streaming to target_ip:target_port. Returns an empty string on
  // success or an error message on failure. The returned error may be set
  // either synchronously (e.g. bad arguments, winsock failure) or after a
  // short delay if COM/WASAPI setup fails on the capture thread.
  std::string Start(const std::string& target_ip, int target_port);

  // Stops the capture thread and closes the socket. Safe to call repeatedly.
  void Stop();

  bool IsRunning() const { return running_.load(); }
  Stats GetStats() const;
  std::string LastError() const;

 private:
  void RunLoop(std::string target_ip, int target_port);
  void SetError(const std::string& msg);

  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<uint64_t> packets_sent_{0};
  std::atomic<uint64_t> bytes_sent_{0};
  std::atomic<uint64_t> capture_errors_{0};
  std::atomic<uint64_t> send_errors_{0};
  std::atomic<int> sample_rate_{0};
  std::atomic<int> channels_{0};

  mutable std::mutex err_mu_;
  std::string last_error_;
};
