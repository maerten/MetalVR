// The sound of the games for a streamed headset. Recording what a Mac plays needs the person's permission and takes
// every program's sound, so a game's sound is given to metalvrd by what plays it: MetalSharp Wine's sound driver
// (winecoreaudio) sends each stream's samples here over UDP on the loopback interface, on metalvrd's own port number,
// and keeps that stream off the Mac's speakers for as long as it is answered.
//
// A datagram is an AudioPacket, for kAudioSound followed by its frames as interleaved stereo 16-bit samples. Every
// kAudioHello is answered with a kAudioTaken while a headset that plays sound is connected, and with nothing
// otherwise; a sender sends one a few times a second and plays on the Mac once a second has passed without an answer.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

namespace metalvr {

constexpr uint32_t kAudioMagic = 0x4152564d; // "MVRA"
constexpr uint16_t kAudioVersion = 1;
constexpr uint32_t kAudioRate = 48000; // what the headset is sent, always stereo
enum : uint16_t { kAudioHello = 0, kAudioSound = 1, kAudioTaken = 2 };

struct AudioPacket {
  uint32_t magic;
  uint16_t version;
  uint16_t type;
  uint32_t process; // with `stream`: which stream this is
  uint32_t stream;
  uint32_t rate; // of the samples that follow
  uint32_t frames;
};
static_assert(sizeof(AudioPacket) == 24);

class HeadsetAudio {
public:
  // takes 10 ms at a time; false when the headset plays no sound
  using Sink = std::function<bool(const int16_t *stereo, uint32_t frames)>;

  ~HeadsetAudio() { stop(); }
  bool start(uint16_t port, Sink sink);
  void stop();
  void setConnected(bool connected) { connected_ = connected; }

private:
  void run();

  int socket_ = -1;
  Sink sink_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<bool> connected_{false};
};

// --audio-check: sends a tone as a game would and checks what comes out
bool headsetAudioCheck();

} // namespace metalvr
