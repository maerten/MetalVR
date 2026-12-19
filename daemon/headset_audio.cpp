#include "headset_audio.h"

#include "common.h"

#include <AudioToolbox/AudioConverter.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace metalvr {
namespace {

using Clock = std::chrono::steady_clock;
constexpr uint32_t kTickFrames = kAudioRate / 100;
constexpr auto kTick = std::chrono::milliseconds(10);
constexpr size_t kMaxDatagram = 9216; // net.inet.udp.maxdgram
constexpr size_t kMaxStreams = 64;

// one stream of one game, at kAudioRate once it is in here
class Source {
public:
  explicit Source(uint32_t rate) : rate_(rate) {
    if (rate == kAudioRate) return;
    AudioStreamBasicDescription in{};
    in.mSampleRate = rate;
    in.mFormatID = kAudioFormatLinearPCM;
    in.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    in.mChannelsPerFrame = 2;
    in.mFramesPerPacket = 1;
    in.mBitsPerChannel = 32;
    in.mBytesPerFrame = in.mBytesPerPacket = 8;
    AudioStreamBasicDescription out = in;
    out.mSampleRate = kAudioRate;
    if (AudioConverterNew(&in, &out, &converter_) != noErr) converter_ = nullptr;
  }
  ~Source() {
    if (converter_) AudioConverterDispose(converter_);
  }
  Source(const Source &) = delete;
  Source &operator=(const Source &) = delete;

  uint32_t rate() const { return rate_; }
  Clock::time_point heard() const { return heard_; }

  void add(const int16_t *stereo, uint32_t frames) {
    heard_ = Clock::now();
    const size_t before = buffer_.size();
    if (rate_ == kAudioRate) {
      for (uint32_t i = 0; i < frames * 2; i++) buffer_.push_back(stereo[i] / 32768.0f);
    } else if (converter_) {
      input_.resize(frames * 2);
      for (uint32_t i = 0; i < frames * 2; i++) input_[i] = stereo[i] / 32768.0f;
      input_taken_ = false;
      const uint32_t room = static_cast<uint32_t>(uint64_t(frames) * kAudioRate / rate_) + 64;
      buffer_.resize(before + room * 2);
      UInt32 made = room;
      AudioBufferList list{};
      list.mNumberBuffers = 1;
      list.mBuffers[0] = {2, room * 8, buffer_.data() + before};
      // ends with kNoMoreYet when the input is used up; what it made until then counts
      AudioConverterFillComplexBuffer(converter_, &Source::feed, this, &made, &list, nullptr);
      buffer_.resize(before + made * 2);
    }
    // how much arrives at once is how much has to be waiting so that the next 10 ms are always there
    burst_ = std::max<size_t>(std::min<size_t>(buffer_.size() - before, kAudioRate / 5), burst_);
    const size_t wanted = burst_ + 2 * kTickFrames * 2;
    // the game's clock and this one drift apart, and a stalled network or Mac lets sound pile up
    if (buffer_.size() > wanted * 3) buffer_.erase(buffer_.begin(), buffer_.end() - static_cast<ptrdiff_t>(wanted));
    if (!playing_ && buffer_.size() >= burst_ + kTickFrames * 2) playing_ = true;
  }

  bool mix(float *out) {
    if (!playing_) return false;
    const size_t have = std::min<size_t>(buffer_.size(), kTickFrames * 2);
    for (size_t i = 0; i < have; i++) out[i] += buffer_[i];
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<ptrdiff_t>(have));
    if (have < kTickFrames * 2) playing_ = false;
    return have > 0;
  }

private:
  static constexpr OSStatus kNoMoreYet = 1;
  static OSStatus feed(AudioConverterRef, UInt32 *packets, AudioBufferList *list, AudioStreamPacketDescription **,
                       void *user) {
    auto *self = static_cast<Source *>(user);
    if (self->input_taken_) {
      *packets = 0;
      return kNoMoreYet;
    }
    self->input_taken_ = true;
    *packets = static_cast<UInt32>(self->input_.size() / 2);
    list->mBuffers[0] = {2, static_cast<UInt32>(self->input_.size() * 4), self->input_.data()};
    return noErr;
  }

  uint32_t rate_;
  AudioConverterRef converter_ = nullptr;
  std::vector<float> input_;
  bool input_taken_ = false;
  std::vector<float> buffer_; // interleaved stereo
  size_t burst_ = 0;          // samples
  bool playing_ = false;
  Clock::time_point heard_;
};

} // namespace

bool HeadsetAudio::start(uint16_t port, Sink sink) {
  if (thread_.joinable()) return true;
  socket_ = ::socket(AF_INET, SOCK_DGRAM, 0);
  if (socket_ < 0) return false;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // games are on this machine
  if (::bind(socket_, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
    logInfo("no sound for the headset: cannot bind 127.0.0.1:%u for it: %s", port, std::strerror(errno));
    ::close(socket_);
    socket_ = -1;
    return false;
  }
  ::fcntl(socket_, F_SETFL, O_NONBLOCK);
  const int room = 512 * 1024;
  ::setsockopt(socket_, SOL_SOCKET, SO_RCVBUF, &room, sizeof(room));
  sink_ = std::move(sink);
  stop_ = false;
  thread_ = std::thread([this] { run(); });
  return true;
}

void HeadsetAudio::stop() {
  if (!thread_.joinable()) return;
  stop_ = true;
  thread_.join();
  ::close(socket_);
  socket_ = -1;
}

void HeadsetAudio::run() {
  pthread_setname_np("headset audio");
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
  std::map<std::pair<uint32_t, uint32_t>, Source> sources;
  alignas(AudioPacket) uint8_t datagram[kMaxDatagram];
  auto next = Clock::now();
  bool said = false;

  while (!stop_) {
    // idle, it only has to notice stop(); with sound it wakes for every 10 ms
    const auto wait = sources.empty() ? std::chrono::milliseconds(200)
                                      : std::chrono::ceil<std::chrono::milliseconds>(next - Clock::now());
    pollfd waiting{socket_, POLLIN, 0};
    ::poll(&waiting, 1, static_cast<int>(std::max<int64_t>(wait.count(), 0)));

    for (;;) {
      sockaddr_in from{};
      socklen_t from_size = sizeof(from);
      const ssize_t size =
          ::recvfrom(socket_, datagram, sizeof(datagram), 0, reinterpret_cast<sockaddr *>(&from), &from_size);
      if (size < 0) break;
      if (size < static_cast<ssize_t>(sizeof(AudioPacket)) || !connected_) continue;
      AudioPacket packet;
      std::memcpy(&packet, datagram, sizeof(packet));
      if (packet.magic != kAudioMagic || packet.version != kAudioVersion) continue;
      if (packet.type == kAudioHello) {
        packet.type = kAudioTaken;
        packet.frames = 0;
        ::sendto(socket_, &packet, sizeof(packet), 0, reinterpret_cast<sockaddr *>(&from), from_size);
        continue;
      }
      if (packet.type != kAudioSound || packet.rate < 4000 || packet.rate > 768000 || packet.frames == 0 ||
          packet.frames > (static_cast<size_t>(size) - sizeof(packet)) / 4)
        continue;
      const std::pair key{packet.process, packet.stream};
      auto source = sources.find(key);
      if (source != sources.end() && source->second.rate() != packet.rate) {
        sources.erase(source);
        source = sources.end();
      }
      if (source == sources.end()) {
        if (sources.size() >= kMaxStreams) continue;
        if (sources.empty()) next = Clock::now() + kTick;
        source = sources.try_emplace(key, packet.rate).first;
        if (!said) logInfo("a game's sound goes to the headset (%u Hz)", packet.rate);
        said = true;
      }
      source->second.add(reinterpret_cast<const int16_t *>(datagram + sizeof(packet)), packet.frames);
    }

    const auto now = Clock::now();
    if (!connected_) {
      sources.clear();
      said = false;
    }
    // after a pause of the whole process, what was missed is not made up for
    if (now - next > std::chrono::milliseconds(200)) next = now;
    while (!sources.empty() && now >= next) {
      next += kTick;
      float mixed[kTickFrames * 2] = {};
      bool any = false;
      for (auto it = sources.begin(); it != sources.end();) {
        any |= it->second.mix(mixed);
        it = now - it->second.heard() > std::chrono::seconds(2) ? sources.erase(it) : std::next(it);
      }
      if (!any) continue;
      int16_t samples[kTickFrames * 2];
      for (size_t i = 0; i < kTickFrames * 2; i++)
        samples[i] = static_cast<int16_t>(std::lrintf(std::clamp(mixed[i], -1.0f, 1.0f) * 32767.0f));
      sink_(samples, kTickFrames);
    }
  }
}

bool headsetAudioCheck() {
  const uint16_t port = 37998;
  std::mutex mutex;
  std::vector<int16_t> heard;
  HeadsetAudio audio;
  if (!audio.start(port, [&](const int16_t *samples, uint32_t frames) {
        std::lock_guard lock(mutex);
        heard.insert(heard.end(), samples, samples + frames * 2);
        return true;
      }))
    return false;

  const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  ::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address));
  const auto answered = [&] {
    const AudioPacket hello{kAudioMagic, kAudioVersion, kAudioHello, 1, 1, 0, 0};
    ::send(fd, &hello, sizeof(hello), 0);
    pollfd waiting{fd, POLLIN, 0};
    AudioPacket answer{};
    return ::poll(&waiting, 1, 400) > 0 && ::recv(fd, &answer, sizeof(answer), 0) == sizeof(answer) &&
           answer.type == kAudioTaken;
  };

  bool good = true;
  const auto expect = [&](bool ok, const char *what) {
    logInfo("audio check: %s: %s", what, ok ? "yes" : "NO");
    good &= ok;
  };
  expect(!answered(), "nothing is taken without a headset");
  audio.setConnected(true);
  expect(answered(), "sound is taken with one");

  // two streams of one second, 1000 Hz on the left at 44100 and 500 Hz on the right at 48000, as they would play
  const auto start = Clock::now();
  for (int block = 0; block < 100; block++) {
    const struct { uint32_t stream, rate; double hz; int channel; } tones[] = {{1, 44100, 1000, 0}, {2, 48000, 500, 1}};
    for (const auto &tone : tones) {
      const uint32_t frames = tone.rate / 100;
      uint8_t datagram[sizeof(AudioPacket) + 480 * 4] = {};
      const AudioPacket packet{kAudioMagic, kAudioVersion, kAudioSound, 1, tone.stream, tone.rate, frames};
      std::memcpy(datagram, &packet, sizeof(packet));
      auto *samples = reinterpret_cast<int16_t *>(datagram + sizeof(packet));
      for (uint32_t i = 0; i < frames; i++)
        samples[i * 2 + tone.channel] = static_cast<int16_t>(
            16000 * std::sin(2 * M_PI * tone.hz * (block * double(frames) + i) / tone.rate));
      ::send(fd, datagram, sizeof(packet) + frames * 4, 0);
    }
    std::this_thread::sleep_until(start + (block + 1) * kTick);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  audio.setConnected(false);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  expect(!answered(), "nothing is taken once the headset is gone");
  audio.stop();
  ::close(fd);

  const size_t frames = heard.size() / 2;
  expect(frames > kAudioRate * 9 / 10 && frames < kAudioRate * 11 / 10, "a second of sound came out");
  // the level of one frequency over the middle half second
  const auto level = [&](int channel, double hz) {
    if (frames < kAudioRate * 3 / 4) return 0.0;
    double re = 0, im = 0;
    const size_t n = kAudioRate / 2;
    for (size_t i = 0; i < n; i++) {
      const double s = heard[(kAudioRate / 5 + i) * 2 + channel], a = 2 * M_PI * hz * double(i) / kAudioRate;
      re += s * std::cos(a);
      im += s * std::sin(a);
    }
    return 2 * std::hypot(re, im) / double(n);
  };
  logInfo("audio check: left 1000 Hz %.0f, 500 Hz %.0f; right 500 Hz %.0f, 1000 Hz %.0f", level(0, 1000),
          level(0, 500), level(1, 500), level(1, 1000));
  expect(std::abs(level(0, 1000) - 16000) < 400 && level(0, 500) < 100, "the left tone is right");
  expect(std::abs(level(1, 500) - 16000) < 400 && level(1, 1000) < 100, "the right tone is right");
  return good;
}

} // namespace metalvr
